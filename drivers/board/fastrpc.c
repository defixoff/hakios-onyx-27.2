/*
 * FastRPC with the audio DSP's sensors domain: what Android's sscrpcd ("sscrpcd sensorspd") does, so that the sensor
 * hub (board/ssc.c) has its registry and finds its sensors.
 * Boot-arg sensors=1 (with adsp=1): the domain served, and with it the hub's registry and its chips' configuration.
 *
 * The hub runs in a protection domain of its own on the audio DSP ("sensorspd", static: the DSP starts it). What it
 * knows of the phone's sensors -- which chip on which bus, its axes, its calibration -- it reads (and writes) at start
 * from files of Android's: its registry (/mnt/vendor/persist/sensors/registry/registry/), the chips' configuration
 * (/odm/etc/sensors/config/*.json, /vendor/etc/sensors/config/*.json, sns_reg_config) and the board's
 * (/sys/devices/soc0/). It reaches them through the application processor: the DSP calls back into us over FastRPC,
 * and we answer as a file system from /hakios/share/sensors.pack (with in-memory writes under /persist/).
 *
 * FastRPC (Linux: drivers/misc/fastrpc.c; user side as hexagonrpcd / ios-hyper fastrpc_sm8850.h) on the GLINK channel
 * "fastrpcglink-apps-dsp", which the DSP opens: a call is a 40-byte message {process, thread, context, handle,
 * scalars, the address and size of its arguments}; the context's low bits say the domain (2: sensors); the answer is
 * 16 bytes {context, value, flags}. The arguments lie in memory of ours that the DSP reads and writes through the APPS
 * SMMU:
 *   - SM8735 (onyx): compute-cb@2 (pd-type 3, reg 4), streams 0x1004 (mask 0x80) and 0x1044 (mask 0x20), session 4 << 32
 *   - SM7325 (redwood): stream 0x1803 (mask 0), session 3 << 32
 *
 * One thread does all of it; one call is outstanding at a time.
 */
#include <kern/clock.h>
#include <kern/kalloc.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/vm_param.h>
#include <vm/memory_types.h>
#include <pexpert/pexpert.h>
#include <stdarg.h>
#include <stddef.h>
#include <sys/errno.h>
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <sys/vnode.h>
#include <sys/board/audio.h>
#include <sys/board/motion.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>

#include "board.h"

extern kern_return_t thread_terminate(thread_t thread);
extern vm_offset_t ml_io_map(vm_offset_t phys_addr, vm_size_t size);
extern vm_offset_t ml_io_map_unmappable(vm_offset_t phys_addr, vm_size_t size, unsigned int flags);
extern void ml_io_unmap(vm_offset_t addr, vm_size_t sz);
extern uint64_t kvtophys(vm_offset_t va);
extern lck_mtx_t hakios_smmu_lock;
extern void hakios_scm_serialize(bool enter);
extern void loader_log_putc(char c);

static LCK_GRP_DECLARE(frpc_lock_group, "hakios-fastrpc");
static LCK_MTX_DECLARE(tell_lock, &frpc_lock_group);
static LCK_MTX_DECLARE(frpc_fs_lock, &frpc_lock_group);
static LCK_MTX_DECLARE(frpc_send_lock, &frpc_lock_group);

static int tell(const char *format, ...) __printflike(1, 2);

static int
tell(const char *format, ...)
{
	char line[400];
	va_list list;
	int length;

	va_start(list, format);
	length = vsnprintf(line, sizeof(line), format, list);
	va_end(list);
	lck_mtx_lock(&tell_lock);
	for (const char *c = line; *c != 0; c++) {
		loader_log_putc(*c);
	}
	printf("%s", line);
	lck_mtx_unlock(&tell_lock);
	return length;
}

static void
sleep_ms(uint32_t ms)
{
	delay_for_interval(ms, NSEC_PER_MSEC);
}

/* ---- the DSP's view of our memory through the APPS SMMU ---------------------------------------------------- */

struct block {
	const char *name;
	uint32_t phys, size;
	vm_offset_t base;
};
static struct block apps_smmu = { "apps smmu", 0x15000000, 0x2000, 0 };
static struct block apps_smmu_second = { "apps smmu", 0, 0x1000, 0 };

static bool
need(struct block *b)
{
	if (b->base == 0 && b->phys != 0) {
		b->base = ml_io_map(b->phys, b->size);
	}
	return b->base != 0;
}

static uint32_t
get(struct block *b, uint32_t offset)
{
	if (!need(b)) {
		return 0;
	}
	return *(volatile uint32_t *)(b->base + offset);
}

static void
put(struct block *b, uint32_t offset, uint32_t value)
{
	if (!need(b)) {
		return;
	}
	*(volatile uint32_t *)(b->base + offset) = value;
	__asm__ volatile ("dsb sy");
}

#define SMMU_SCR0               0x000
#define SMMU_IDR0               0x020
#define SMMU_IDR1               0x024
#define SMMU_SGFSR              0x048
#define SMMU_SGFSYNR1           0x054
#define SMMU_SMR(n)             (0x800 + 4 * (n))
#define SMMU_S2CR(n)            (0xc00 + 4 * (n))
#define SMMU_CBAR(n)            (4 * (n))
#define SMMU_CBAR_STAGE_1       (1u << 16 | 3u << 8 | 0xfu << 12)
#define SMMU_CBA2R(n)           (0x800 + 4 * (n))
#define SMMU_CBA2R_64_BIT       1
#define SMMU_CB_SCTLR           0x00
#define SMMU_CB_TCR2            0x10
#define SMMU_CB_TTBR0           0x20
#define SMMU_CB_TTBR1           0x28
#define SMMU_CB_TCR             0x30
#define SMMU_CB_MAIR0           0x38
#define SMMU_CB_MAIR1           0x3c
#define SMMU_CB_FSR             0x58
#define SMMU_CB_FAR             0x60
#define SMMU_CB_FSYNR0          0x68
#define SMMU_CB_TLBIASID        0x610
#define SMMU_CB_TLBSYNC         0x7f0
#define SMMU_CB_TLBSTATUS       0x7f4
#define SMMU_SCTLR_ON           (1u << 0 | 1u << 1 | 1u << 2 | 1u << 5 | 1u << 8 | 1u << 12)
#define SMMU_TCR_39_BITS        (25u | 1u << 8 | 1u << 10 | 3u << 12 | 1u << 23)
#define SMMU_TCR2               (1u | 1u << 4 | 7u << 15)
#define SMMU_MAIR0              0xf404ff44
#define SMMU_FSR_ALL            0xc00001fe
#define PTE                     (3ull | 1ull << 6 | 2ull << 8 | 1ull << 10 | 1ull << 11)

#define FRPC_ADDRESSES          0x40000000ull   /* where our memory is in the stream's space */
#define POOL_PAGES              1024            /* 4 MB: the calls' arguments, and what the DSP asks for */
#define CALL_BYTES              (512 * 1024)    /* the first of it: one call's arguments at a time */

#define HANDLE_REMOTECTL        0u
#define HANDLE_PROCESS          1u
#define HANDLE_LISTENER         3u
#define AUDIO_PD                1u
#define SENSORS_PD              2u
#define MAX_ARGS                8u
#define FRPC_DOMAINS            2u

struct frpc_space {
	bool found, on, has_match2;
	uint32_t stream, mask, stream2, mask2;
	uint64_t stream_bits;
	uint32_t page, pages, match, match2, context;
	uint32_t old_smr, old_s2cr, old_smr2, old_s2cr2, old_sctlr;
	vm_offset_t tables;             /* the root, one of the second level, POOL_PAGES / 512 of the third */
	struct block smmu_ctx;
};

struct frpc_dom {
	const char *name;
	uint32_t pd;                    /* SENSORS_PD (2) or AUDIO_PD (1) */
	uint32_t process;               /* 1..255 (MAX_FRPC_TGID; modern DSPs reject >= 0x100 with AEE_EBADSID) */
	struct frpc_space space;
	vm_offset_t pool;               /* POOL_PAGES of ours */
	uint32_t pool_used;             /* what apps_mem has given the DSP, behind the calls' part */
	uint64_t rheap_pa;              /* contiguous physical remote heap assigned to ADSP via TrustZone */
	uint64_t rheap_size;            /* total size (AUDIO_INIT_HEAP_SIZE + dynamic apps_mem reserve) */
	uint64_t rheap_used;            /* bytes handed out from dynamic reserve via apps_mem(0x4 / 0x8) */
	volatile bool wanted, runs;
	volatile bool answered;
	volatile uint64_t answer_context;
	volatile int32_t answer;
	uint64_t context;               /* the call outstanding */
	uint32_t sequence;
	uint32_t calls, answers, strays;
	uint32_t opens, reads, writes, refusals, missing, prints;
};

static struct frpc_dom frpc_doms[FRPC_DOMAINS] = {
	{
		.name = "sensors",
		.pd = SENSORS_PD,
		.process = 1u,
		.pool_used = CALL_BYTES,
		.space = { .smmu_ctx = { "apps smmu, sensors context", 0, 0x1000, 0 } },
	},
	{
		.name = "audio",
		.pd = AUDIO_PD,
		.process = 2u,
		.pool_used = CALL_BYTES,
		.space = { .smmu_ctx = { "apps smmu, audio context", 0, 0x1000, 0 } },
	},
};

static void
space_configure_board(struct frpc_dom *d)
{
	const struct hakios_board *b = hakios_board();
	struct frpc_space *sp = &d->space;
	uint32_t shift = 32;

	if (b != NULL && b->smmu.apps != 0) {
		apps_smmu.phys = (uint32_t)b->smmu.apps;
	}
	if (hakios_board_has(HAKIOS_HAS_CAMERA_SM8735) || hakios_board_has(HAKIOS_HAS_GPU_A8XX)) {
		if (d->pd == AUDIO_PD) {
			/* SM8735 (onyx): qcom,fastrpc compute-cb@3 (pd-type=2, reg=5): 0x1005/0x80 + 0x1045/0x20 */
			sp->stream = 0x1005u;
			sp->mask = 0x80u;
			sp->stream2 = 0x1045u;
			sp->mask2 = 0x20u;
		} else {
			/* SM8735 (onyx): qcom,fastrpc compute-cb@2 (pd-type=3, reg=4): 0x1004/0x80 + 0x1044/0x20 */
			sp->stream = 0x1004u;
			sp->mask = 0x80u;
			sp->stream2 = 0x1044u;
			sp->mask2 = 0x20u;
		}
	} else {
		/* SM7325 (redwood): stream 0x1803, no companion stream */
		sp->stream = 0x1803u;
		sp->mask = 0u;
		sp->stream2 = 0u;
		sp->mask2 = 0u;
	}
	PE_parse_boot_argn("frpc_iova_shift", &shift, sizeof(shift));
	if (shift != 32 && shift != 56) {
		shift = 32;
	}
	sp->stream_bits = (uint64_t)(sp->stream & 0xfu) << shift;
}

static bool
space_find(struct frpc_dom *d)
{
	struct frpc_space *sp = &d->space;
	bool used[256] = { false };
	uint32_t scr0, idr0, idr1, matches, contexts;

	space_configure_board(d);
	scr0 = get(&apps_smmu, SMMU_SCR0);
	idr0 = get(&apps_smmu, SMMU_IDR0);
	idr1 = get(&apps_smmu, SMMU_IDR1);
	matches = idr0 & 0xffu;
	contexts = idr1 & 0xffu;

	if (scr0 & (1u << 3)) {
		tell("fastrpc[%s]: this SMMU numbers its streams with 16 bits, which nothing here is written for\n", d->name);
		return false;
	}
	sp->page = (idr1 >> 31) ? 0x10000u : 0x1000u;
	sp->pages = 2u << ((idr1 >> 28) & 7u);
	if (2u * sp->pages * sp->page != 0x100000u) {
		tell("fastrpc[%s]: the SMMU's layout is not a megabyte: its contexts are not looked for\n", d->name);
		return false;
	}
	sp->match = ~0u;
	sp->match2 = ~0u;
	sp->has_match2 = false;
	for (uint32_t n = 0; n < matches && SMMU_SMR(n) < 0xc00; n++) {
		uint32_t smr = get(&apps_smmu, SMMU_SMR(n)), s2cr = get(&apps_smmu, SMMU_S2CR(n));
		uint32_t stream = smr & 0x7fffu, mask = (smr >> 16) & 0x7fffu;

		if (smr >> 31) {
			used[s2cr & 0xffu] = true;
			if (((stream ^ sp->stream) & ~(mask | sp->mask)) == 0) {
				tell("fastrpc[%s]: match register %u covers stream %#x already (stream %#x mask %#x, s2cr %#x): left alone\n",
				    d->name, n, sp->stream, stream, mask, s2cr);
				return false;
			}
		} else if (sp->match == ~0u) {
			sp->match = n;
			sp->old_smr = smr;
			sp->old_s2cr = s2cr;
		} else if (sp->stream2 != 0 && sp->match2 == ~0u) {
			sp->match2 = n;
			sp->old_smr2 = smr;
			sp->old_s2cr2 = s2cr;
		}
	}
	for (sp->context = 0; sp->context < contexts && used[sp->context]; sp->context++) {
	}
	if (sp->match == ~0u || (sp->stream2 != 0 && sp->match2 == ~0u) || sp->context >= contexts) {
		tell("fastrpc[%s]: the SMMU has no match register or no context left\n", d->name);
		return false;
	}
	apps_smmu_second.phys = apps_smmu.phys + sp->page;
	sp->smmu_ctx.phys = apps_smmu.phys + (sp->pages + sp->context) * sp->page;
	sp->smmu_ctx.base = 0;
	sp->old_sctlr = get(&sp->smmu_ctx, SMMU_CB_SCTLR);
	if (sp->old_sctlr & 1u) {
		tell("fastrpc[%s]: context %u is switched on although no stream goes through it: left alone\n", d->name, sp->context);
		return false;
	}
	sp->found = true;
	return true;
}

static bool
space_on(struct frpc_dom *d)
{
	struct frpc_space *sp = &d->space;
	uint64_t *root, *second, table_root;
	uint32_t thirds = POOL_PAGES / 512, smr = SMMU_SMR(sp->match), s2cr = SMMU_S2CR(sp->match);
	uint32_t smr_val = (1u << 31) | (sp->mask << 16) | sp->stream;

	if (kmem_alloc(kernel_map, &sp->tables, (2 + thirds) * 4096, KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) !=
	    KERN_SUCCESS) {
		sp->tables = 0;
		return false;
	}
	root = (uint64_t *)sp->tables;
	second = (uint64_t *)(sp->tables + 4096);
	root[(FRPC_ADDRESSES >> 30) & 0x1ffu] = kvtophys((vm_offset_t)second) | 3ull;
	for (uint32_t t = 0; t < thirds; t++) {
		uint64_t *third = (uint64_t *)(sp->tables + (2 + t) * 4096);

		second[((FRPC_ADDRESSES >> 21) & 0x1ffu) + t] = kvtophys((vm_offset_t)third) | 3ull;
		for (unsigned page = 0; page < 512; page++) {
			third[page] = kvtophys(d->pool + 4096 * (512 * t + page)) | PTE;
		}
	}
	for (vm_offset_t line = sp->tables; line < sp->tables + (2 + thirds) * 4096; line += 64) {
		__asm__ volatile ("dc civac, %0" : : "r" (line));
	}
	__asm__ volatile ("dsb sy");
	table_root = kvtophys(sp->tables) | ((uint64_t)sp->context << 48);
	put(&sp->smmu_ctx, SMMU_CB_SCTLR, 0);
	put(&apps_smmu_second, SMMU_CBA2R(sp->context), SMMU_CBA2R_64_BIT);
	put(&apps_smmu_second, SMMU_CBAR(sp->context), SMMU_CBAR_STAGE_1);
	put(&sp->smmu_ctx, SMMU_CB_TCR2, SMMU_TCR2);
	put(&sp->smmu_ctx, SMMU_CB_TCR, SMMU_TCR_39_BITS);
	put(&sp->smmu_ctx, SMMU_CB_TTBR0, (uint32_t)table_root);
	put(&sp->smmu_ctx, SMMU_CB_TTBR0 + 4, (uint32_t)(table_root >> 32));
	put(&sp->smmu_ctx, SMMU_CB_TTBR1, 0);
	put(&sp->smmu_ctx, SMMU_CB_TTBR1 + 4, 0);
	put(&sp->smmu_ctx, SMMU_CB_MAIR0, SMMU_MAIR0);
	put(&sp->smmu_ctx, SMMU_CB_MAIR1, 0);
	put(&sp->smmu_ctx, SMMU_CB_FSR, SMMU_FSR_ALL);
	put(&sp->smmu_ctx, SMMU_CB_TLBIASID, sp->context);
	put(&sp->smmu_ctx, SMMU_CB_TLBSYNC, 1);
	for (unsigned ms = 0; get(&sp->smmu_ctx, SMMU_CB_TLBSTATUS) & 1; ms++) {
		if (ms == 100) {
			tell("fastrpc[%s]: the SMMU does not finish forgetting old translations\n", d->name);
			return false;
		}
		sleep_ms(1);
	}
	put(&sp->smmu_ctx, SMMU_CB_SCTLR, SMMU_SCTLR_ON);
	sp->on = true;
	put(&apps_smmu, s2cr, sp->context);
	put(&apps_smmu, smr, smr_val);
	if (sp->stream2 != 0 && sp->match2 != ~0u) {
		put(&apps_smmu, SMMU_S2CR(sp->match2), sp->context);
		put(&apps_smmu, SMMU_SMR(sp->match2), (1u << 31) | (sp->mask2 << 16) | sp->stream2);
		sp->has_match2 = true;
	}
	if (get(&apps_smmu, smr) != smr_val || (get(&apps_smmu, s2cr) & 0x300ffu) != sp->context ||
	    !(get(&sp->smmu_ctx, SMMU_CB_SCTLR) & 1u)) {
		tell("fastrpc[%s]: THE SMMU DID NOT TAKE WHAT WAS WRITTEN: stream %#x is not going through context %u\n",
		    d->name, sp->stream, sp->context);
		return false;
	}
	tell("fastrpc[%s]: stream %#x/%#x (companion %#x/%#x) goes through context %u (match %u): %u KB at %#llx (dsp %#llx)\n",
	    d->name, sp->stream, sp->mask, sp->stream2, sp->mask2, sp->context, sp->match,
	    POOL_PAGES * 4, FRPC_ADDRESSES, sp->stream_bits | FRPC_ADDRESSES);
	return true;
}

static void
space_faults(struct frpc_dom *d, const char *when)
{
	struct frpc_space *sp = &d->space;
	uint32_t status, global;

	if (!sp->on) {
		return;
	}
	status = get(&sp->smmu_ctx, SMMU_CB_FSR);
	global = get(&apps_smmu, SMMU_SGFSR);
	if ((status & SMMU_FSR_ALL) != 0 || global != 0) {
		tell("fastrpc[%s]: %s: THE SMMU REFUSED THE DSP: context %u fsr %#x, far %#x%08x, fsynr0 %#x; sgfsr %#x stream %#x\n",
		    d->name, when, sp->context, status, get(&sp->smmu_ctx, SMMU_CB_FAR + 4),
		    get(&sp->smmu_ctx, SMMU_CB_FAR), get(&sp->smmu_ctx, SMMU_CB_FSYNR0),
		    global, get(&apps_smmu, SMMU_SGFSYNR1));
		put(&sp->smmu_ctx, SMMU_CB_FSR, status);
	}
}

static void
space_off(struct frpc_dom *d)
{
	struct frpc_space *sp = &d->space;

	if (!sp->on) {
		return;
	}
	space_faults(d, "at the end");
	if (sp->has_match2) {
		put(&apps_smmu, SMMU_SMR(sp->match2), sp->old_smr2);
		put(&apps_smmu, SMMU_S2CR(sp->match2), sp->old_s2cr2);
		sp->has_match2 = false;
	}
	put(&apps_smmu, SMMU_SMR(sp->match), sp->old_smr);
	put(&apps_smmu, SMMU_S2CR(sp->match), sp->old_s2cr);
	put(&sp->smmu_ctx, SMMU_CB_SCTLR, sp->old_sctlr);
	sp->on = false;
}

/* Where an address of the pool is for the DSP. */
static uint64_t
dsp_address(struct frpc_dom *d, vm_offset_t at)
{
	return d->space.stream_bits | (FRPC_ADDRESSES + (at - d->pool));
}

static void
flush(vm_offset_t from, size_t length)
{
	for (vm_offset_t line = from & ~(vm_offset_t)63; line < from + length; line += 64) {
		__asm__ volatile ("dc civac, %0" : : "r" (line));
	}
	__asm__ volatile ("dsb sy");
}

/* ---- ADSP remote heap via TrustZone (qcom_scm_assign_mem) ----------------------------------------------- */

#define FRPC_SCM_MP_ASSIGN      (0x42000000ull | (0xcull << 8) | 0x16ull)   /* SCM_64 | SCM_SIP | MP_ASSIGN */
#define FRPC_SCM_ASSIGN_ARGS    0x1117ull
#define FRPC_SCM_INTERRUPTED    1u
#define FRPC_VMID_HLOS          3u
#define FRPC_VMID_LPASS         0x16u
#define FRPC_VMID_ADSP_HEAP     0x25u
#define FRPC_VM_PERM_RWX        7u
#define AUDIO_HEAP_AT           0x4000000ull    /* 64 MB into lowdma (well past mpss rmtfs 32..36M & memshare 36..48M) */
#define AUDIO_INIT_HEAP_SIZE    0x400000ull     /* 4 MB passed in FASTRPC_RMID_INIT_CREATE_STATIC */
#define AUDIO_DYN_HEAP_SIZE     0x400000ull     /* 4 MB reserve for apps_mem(ADSP_MMAP_REMOTE_HEAP_ADDR / HEAP_ADDR) */
#define AUDIO_HEAP_TOTAL        (AUDIO_INIT_HEAP_SIZE + AUDIO_DYN_HEAP_SIZE)

static int32_t
frpc_scm_call(uint64_t function, uint64_t arguments, uint64_t first, uint64_t second, uint64_t third, uint64_t fourth,
    uint64_t *answer)
{
	int32_t r = -1;

	hakios_scm_serialize(true);
#if defined(__arm64__) || defined(__aarch64__)
	{
		uint64_t session = 0;

		for (unsigned i = 0; i < 10000; i++) {
			register uint64_t x0 __asm__("x0") = i == 0 ? function : FRPC_SCM_INTERRUPTED;
			register uint64_t x1 __asm__("x1") = arguments;
			register uint64_t x2 __asm__("x2") = first;
			register uint64_t x3 __asm__("x3") = second;
			register uint64_t x4 __asm__("x4") = third;
			register uint64_t x5 __asm__("x5") = fourth;
			register uint64_t x6 __asm__("x6") = session;
			register uint64_t x7 __asm__("x7") = 0;

			__asm__ volatile ("smc #0" : "+r" (x0), "+r" (x1), "+r" (x2), "+r" (x3), "+r" (x4), "+r" (x5),
			    "+r" (x6), "+r" (x7) : : "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17",
			    "memory");
			session = x6;
			if (x0 != FRPC_SCM_INTERRUPTED) {
				*answer = x1;
				r = (int32_t)x0;
				break;
			}
		}
	}
#else
	(void)function, (void)arguments, (void)first, (void)second, (void)third, (void)fourth, (void)answer;
#endif
	hakios_scm_serialize(false);
	return r;
}

static bool
frpc_scm_assign_adsp(uint64_t phys, uint64_t size)
{
	struct {
		uint64_t address, size;
		uint64_t pad0[6];
		uint32_t sources[16];                   /* +64 */
		struct {                                /* +128 */
			uint32_t vmid, permission;
			uint64_t context;
			uint32_t context_size, unused;
		} destinations[2];
		uint8_t pad1[64];
		uint64_t more[7];                       /* +240 */
	} *page;
	static const struct {
		uint32_t src[2], nsrc;
		uint32_t dst[2], ndst;
		const char *desc;
	} attempts[] = {
		{ { FRPC_VMID_HLOS, 0 }, 1, { FRPC_VMID_LPASS, FRPC_VMID_ADSP_HEAP }, 2, "HLOS -> LPASS+ADSP_HEAP" },
		{ { FRPC_VMID_LPASS, FRPC_VMID_ADSP_HEAP }, 2, { FRPC_VMID_LPASS, FRPC_VMID_ADSP_HEAP }, 2, "LPASS+ADSP_HEAP -> LPASS+ADSP_HEAP" },
		{ { FRPC_VMID_HLOS, 0 }, 1, { FRPC_VMID_LPASS, 0 }, 1, "HLOS -> LPASS" },
		{ { FRPC_VMID_LPASS, 0 }, 1, { FRPC_VMID_LPASS, 0 }, 1, "LPASS -> LPASS" },
	};
	vm_offset_t memory = 0;
	uint64_t pa, answer = ~0ull;
	int32_t result = -1;

	_Static_assert(offsetof(__typeof__(*page), more) == 240, "SCM assign args at +240");
	if (kmem_alloc(kernel_map, &memory, PAGE_SIZE, KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		return false;
	}
	page = (void *)memory;
	pa = kvtophys(memory);
	for (unsigned a = 0; a < sizeof(attempts) / sizeof(attempts[0]); a++) {
		bzero(page, PAGE_SIZE);
		page->address = phys;
		page->size = size;
		for (unsigned i = 0; i < attempts[a].nsrc; i++) {
			page->sources[i] = attempts[a].src[i];
		}
		for (unsigned i = 0; i < attempts[a].ndst; i++) {
			page->destinations[i].vmid = attempts[a].dst[i];
			page->destinations[i].permission = FRPC_VM_PERM_RWX;
		}
		page->more[0] = attempts[a].nsrc * 4u;
		page->more[1] = pa + 128u;
		page->more[2] = attempts[a].ndst * sizeof(page->destinations[0]);
		flush(memory, PAGE_SIZE);
		answer = ~0ull;
		result = frpc_scm_call(FRPC_SCM_MP_ASSIGN, FRPC_SCM_ASSIGN_ARGS, pa, 16u, pa + 64u, pa + 240u, &answer);
		if (result == 0 && answer == 0) {
			tell("fastrpc[audio]: TrustZone assigned %llu KB at phys %#llx (%s)\n",
			    size / 1024u, phys, attempts[a].desc);
			kmem_free(kernel_map, memory, PAGE_SIZE);
			return true;
		}
		tell("fastrpc[audio]: TrustZone assign %s (%#llx +%#llx) failed: %d / %#llx\n",
		    attempts[a].desc, phys, size, result, answer);
	}
	kmem_free(kernel_map, memory, PAGE_SIZE);
	return false;
}

static bool
frpc_audio_heap_setup(struct frpc_dom *d)
{
	uint64_t low = 0, phys;
	uint32_t low_mb = 0;
	volatile uint64_t *win;

	if (d->rheap_pa != 0) {
		return true;
	}
	if (!PE_parse_boot_argn("lowdma", &low, sizeof(low)) || low == 0 ||
	    !PE_parse_boot_argn("lowdma_mb", &low_mb, sizeof(low_mb)) ||
	    (uint64_t)low_mb * 0x100000ull < AUDIO_HEAP_AT + AUDIO_HEAP_TOTAL) {
		tell("fastrpc[audio]: no lowdma room for ADSP remote heap (low=%#llx mb=%u)\n", low, low_mb);
		return false;
	}
	phys = ((low + 0xfffffull) & ~0xfffffull) + AUDIO_HEAP_AT;
	win = (volatile uint64_t *)ml_io_map_unmappable((vm_offset_t)phys, (vm_size_t)AUDIO_HEAP_TOTAL, VM_WIMG_WCOMB);
	if (win != NULL) {
		for (uint64_t i = 0; i < AUDIO_HEAP_TOTAL / 8u; i++) {
			win[i] = 0;
		}
		__asm__ volatile ("dsb sy");
		ml_io_unmap((vm_offset_t)win, (vm_size_t)AUDIO_HEAP_TOTAL);
	}
	if (!frpc_scm_assign_adsp(phys, AUDIO_HEAP_TOTAL)) {
		return false;
	}
	d->rheap_pa = phys;
	d->rheap_size = AUDIO_HEAP_TOTAL;
	d->rheap_used = 0;
	return true;
}

/* ---- calls into the DSP --------------------------------------------------------------------------------- */

#define SCALARS(method, in, out)        ((uint32_t)(method) << 24 | (uint32_t)(in) << 16 | (uint32_t)(out) << 8)
#define SCALARS_METHOD(sc)              ((sc) >> 24 & 0x1fu)
#define SCALARS_IN(sc)                  ((sc) >> 16 & 0xffu)
#define SCALARS_OUT(sc)                 ((sc) >> 8 & 0xffu)
#define SCALARS_HANDLES(sc)             ((sc) & 0xffu)

#define AEE_EFAILED             1u
#define AEE_ENOMEMORY           2u
#define AEE_EBADPARM            14u
#define AEE_EUNSUPPORTED        20u
#define AEE_ENOSUCH             39u
#define AEE_EOUTOFHANDLES       45u

struct frpc_message {
	int32_t process, thread;
	uint64_t context;
	uint32_t handle, scalars;
	uint64_t address, size;
};

struct frpc_arg {
	void *data;
	uint32_t length;
};

/* An answer from the DSP {context, value[, flags]}. From the DSP link's thread. */
void
hakios_fastrpc_input(const uint8_t *data, uint32_t length)
{
	uint64_t context = 0;
	int32_t value = 0;
	uint32_t flags = 0;
	struct frpc_dom *d = NULL;

	if (length < 12) {
		return;
	}
	memcpy(&context, data, 8);
	memcpy(&value, data + 8, 4);
	if (length >= 16) {
		memcpy(&flags, data + 12, 4);
	}
	if (flags == 1 || flags == 2 || flags == 4) {
		/* early response / early signal / status: not the final answer */
		return;
	}
	for (unsigned i = 0; i < FRPC_DOMAINS; i++) {
		if (frpc_doms[i].pd == (context & 0xffu)) {
			d = &frpc_doms[i];
			break;
		}
	}
	if (d == NULL) {
		return;
	}
	if ((context == d->context || (context & 0xff00ull) == (d->context & 0xff00ull)) && !d->answered) {
		d->answer = value;
		d->answer_context = context;
		d->answers++;
		__asm__ volatile ("dmb ish");
		d->answered = true;
	} else if (d->strays++ < 8) {
		tell("fastrpc[%s]: an answer for context %#llx (value %d, flags %#x) while %#llx is outstanding\n",
		    d->name, context, value, flags, d->context);
	}
}

static int
frpc_call(struct frpc_dom *d, uint32_t handle, uint32_t scalars, struct frpc_arg *args, bool kernel, int32_t *value)
{
	uint32_t n = SCALARS_IN(scalars) + SCALARS_OUT(scalars);
	size_t meta = (16 + 8 + 16) * (size_t)n + 8 * 16 + 4 * 64 + 4 + 60;
	size_t at = (meta + 127) & ~(size_t)127;
	uint8_t *base = (uint8_t *)d->pool;
	struct frpc_message message;
	int error;

	if (n > MAX_ARGS) {
		return EINVAL;
	}
	bzero(base, at);
	for (uint32_t i = 0; i < n; i++) {
		uint64_t *remote = (uint64_t *)(base + 16 * i);
		uint32_t *list = (uint32_t *)(base + 16 * n + 8 * i);
		uint64_t *page = (uint64_t *)(base + 24 * n + 16 * i);
		uint64_t address;

		list[1] = i;
		if (args[i].length == 0) {
			continue;
		}
		at = (at + 127) & ~(size_t)127;
		if (at + args[i].length > CALL_BYTES) {
			return EMSGSIZE;
		}
		address = dsp_address(d, (vm_offset_t)(base + at));
		remote[0] = FRPC_ADDRESSES + at;
		remote[1] = args[i].length;
		list[0] = 1;
		page[0] = address & ~0xfffull;
		page[1] = (((address + args[i].length - 1) & ~0xfffull) - page[0]) + 4096;
		if (i < SCALARS_IN(scalars)) {
			memcpy(base + at, args[i].data, args[i].length);
		} else {
			bzero(base + at, args[i].length);
		}
		at += args[i].length;
	}
	flush(d->pool, at);
	d->sequence = d->sequence >= 255 ? 1 : d->sequence + 1;
	d->context = ((uint64_t)d->sequence << 8) | d->pd;
	d->answered = false;
	message = (struct frpc_message){
		.process = kernel ? 0 : (int32_t)d->process,
		.thread = (int32_t)d->process,
		.context = d->context,
		.handle = handle,
		.scalars = scalars,
		.address = dsp_address(d, d->pool),
		.size = (at + 4095) & ~(size_t)4095,
	};
	d->calls++;
	lck_mtx_lock(&frpc_send_lock);
	error = hakios_adsp_fastrpc_send(&message, sizeof(message));
	lck_mtx_unlock(&frpc_send_lock);
	if (error != 0) {
		return error;
	}
	while (!d->answered) {
		if (!d->wanted || !hakios_adsp_fastrpc_open()) {
			return ECANCELED;
		}
		sleep_ms(1);
	}
	flush(d->pool, at);
	for (uint32_t i = SCALARS_IN(scalars); i < n; i++) {
		uint64_t *remote = (uint64_t *)(base + 16 * i);

		if (args[i].length != 0 && remote[0] != 0) {
			uint64_t off = (remote[0] & 0xffffffffull) - FRPC_ADDRESSES;
			uint32_t len = (uint32_t)MIN(remote[1], (uint64_t)args[i].length);

			if (off + len <= CALL_BYTES) {
				memcpy(args[i].data, base + off, len);
			}
		}
	}
	*value = d->answer;
	return 0;
}

/* ---- the files: /hakios/share/sensors.pack + in-memory writable /persist/ ---------------------------------- */

struct frpc_file {
	const char *path;
	const uint8_t *data;
	uint32_t size, cap;
	bool dir, ours, gone;
};

#define FRPC_FILES              1536u
#define FRPC_OPEN               64u
#define FRPC_DIRS               16u
#define FRPC_HANDLE             0x100u

static struct frpc_file frpc_files[FRPC_FILES];
static unsigned frpc_file_count;
static uint8_t *frpc_pack;
static uint64_t frpc_pack_size;
static uint32_t frpc_written_bytes;

static struct {
	struct frpc_file *file;
	uint32_t pos;
	bool used, eof;
} frpc_open[FRPC_OPEN];

static struct {
	const char **names;
	unsigned n, at;
	bool used;
} frpc_dirs[FRPC_DIRS];

static bool frpc_pack_loaded;

static bool
pack_load(struct frpc_dom *d)
{
	vfs_context_t context = vfs_context_kernel();
	vnode_t vnode = NULLVP;
	struct vnode_attr attributes;
	int left = 0, error;
	char *line, *end;
	const uint8_t *blob;

	lck_mtx_lock(&frpc_fs_lock);
	if (frpc_pack_loaded) {
		bool ok = frpc_file_count != 0;
		lck_mtx_unlock(&frpc_fs_lock);
		return ok;
	}
	lck_mtx_unlock(&frpc_fs_lock);

	for (unsigned waited = 0; d->wanted && vnode_lookup("/hakios/share/sensors.pack", 0, &vnode, context) != 0; waited++) {
		if (waited >= 60) {
			tell("fastrpc[%s]: no /hakios/share/sensors.pack after 60 s\n", d->name);
			return false;
		}
		sleep_ms(1000);
	}
	if (vnode == NULLVP) {
		return false;
	}
	lck_mtx_lock(&frpc_fs_lock);
	if (frpc_pack_loaded) {
		bool ok = frpc_file_count != 0;
		lck_mtx_unlock(&frpc_fs_lock);
		vnode_put(vnode);
		return ok;
	}
	VATTR_INIT(&attributes);
	VATTR_WANTED(&attributes, va_data_size);
	if (vnode_getattr(vnode, &attributes, context) != 0 || attributes.va_data_size < 32 || attributes.va_data_size > (16u << 20)) {
		lck_mtx_unlock(&frpc_fs_lock);
		vnode_put(vnode);
		tell("fastrpc[%s]: /hakios/share/sensors.pack has invalid size\n", d->name);
		return false;
	}
	frpc_pack_size = attributes.va_data_size;
	frpc_pack = kalloc_data(frpc_pack_size + 1, Z_WAITOK | Z_ZERO);
	if (frpc_pack == NULL) {
		lck_mtx_unlock(&frpc_fs_lock);
		vnode_put(vnode);
		return false;
	}
	error = vn_rdwr(UIO_READ, vnode, (caddr_t)frpc_pack, (int)frpc_pack_size, 0, UIO_SYSSPACE, 0, vfs_context_ucred(context),
	    &left, vfs_context_proc(context));
	vnode_put(vnode);
	if (error != 0 || left != 0 || strncmp((const char *)frpc_pack, "HAKIOS-SENSORS-PACK 1\n", 22) != 0) {
		lck_mtx_unlock(&frpc_fs_lock);
		tell("fastrpc[%s]: sensors.pack read failed (%d, %d left) or bad header\n", d->name, error, left);
		return false;
	}
	end = strnstr((char *)frpc_pack, "\n.\n", (size_t)frpc_pack_size);
	if (end == NULL) {
		lck_mtx_unlock(&frpc_fs_lock);
		tell("fastrpc[%s]: sensors.pack index has no end\n", d->name);
		return false;
	}
	blob = (const uint8_t *)end + 3;
	frpc_file_count = 0;
	for (line = (char *)frpc_pack + 22; line < end + 1 && frpc_file_count < FRPC_FILES;) {
		char *nl = strchr(line, '\n');
		struct frpc_file *f = &frpc_files[frpc_file_count];

		if (nl == NULL) {
			break;
		}
		*nl = 0;
		if (line[0] == 'd' && line[1] == ' ') {
			bzero(f, sizeof(*f));
			f->path = line + 2;
			f->dir = true;
			frpc_file_count++;
		} else if (line[0] == 'f' && line[1] == ' ') {
			char *p = line + 2, *q;
			unsigned long size = strtoul(p, &q, 10), offset = q ? strtoul(q + 1, &p, 10) : 0;

			if (p != NULL && *p == ' ' && blob + offset + size <= frpc_pack + frpc_pack_size) {
				bzero(f, sizeof(*f));
				f->path = p + 1;
				f->data = blob + offset;
				f->size = (uint32_t)size;
				frpc_file_count++;
			}
		}
		line = nl + 1;
	}
	frpc_pack_loaded = true;
	lck_mtx_unlock(&frpc_fs_lock);
	tell("fastrpc[%s]: sensors.pack loaded: %u directories and files, %llu bytes\n", d->name, frpc_file_count, frpc_pack_size);
	return frpc_file_count != 0;
}

static bool
norm_path(const char *in, char *out, size_t size)
{
	size_t len = 0;
	const char *p = in;

	if (in == NULL || *p != '/') {
		return false;
	}
	out[0] = 0;
	while (*p) {
		const char *seg;
		size_t sl;

		while (*p == '/') {
			p++;
		}
		if (*p == 0) {
			break;
		}
		seg = p;
		while (*p && *p != '/') {
			p++;
		}
		sl = (size_t)(p - seg);
		if (sl == 1 && seg[0] == '.') {
			continue;
		}
		if (sl == 2 && seg[0] == '.' && seg[1] == '.') {
			while (len > 0 && out[len - 1] != '/') {
				len--;
			}
			if (len > 0) {
				len--;
			}
			out[len] = 0;
			continue;
		}
		if (len + 1 + sl + 1 > size) {
			return false;
		}
		out[len++] = '/';
		memcpy(out + len, seg, sl);
		len += sl;
		out[len] = 0;
	}
	if (len == 0) {
		strlcpy(out, "/", size);
	}
	if (strncmp(out, "/mnt/vendor/persist", 19) == 0 && (out[19] == 0 || out[19] == '/')) {
		memmove(out, out + 11, strlen(out + 11) + 1);
	} else if (strncmp(out, "/system/vendor", 14) == 0 && (out[14] == 0 || out[14] == '/')) {
		memmove(out, out + 7, strlen(out + 7) + 1);
	}
	return true;
}

static struct frpc_file *
pack_find(const char *path)
{
	struct frpc_file *found = NULL;

	for (unsigned i = 0; i < frpc_file_count; i++) {
		if (!frpc_files[i].gone && strcmp(frpc_files[i].path, path) == 0) {
			found = &frpc_files[i];
		}
	}
	return found;
}

static bool
path_writable(const char *path)
{
	return strncmp(path, "/persist/", 9) == 0;
}

static struct frpc_file *
pack_make(const char *path, bool dir)
{
	struct frpc_file *old = pack_find(path), *f;
	char *name;

	if (frpc_file_count >= FRPC_FILES || frpc_written_bytes > (8u << 20)) {
		return NULL;
	}
	name = kalloc_data(strlen(path) + 1, Z_WAITOK);
	if (name == NULL) {
		return NULL;
	}
	strlcpy(name, path, strlen(path) + 1);
	f = &frpc_files[frpc_file_count++];
	bzero(f, sizeof(*f));
	f->path = name;
	f->dir = dir;
	f->ours = true;
	if (old != NULL) {
		old->gone = true;
	}
	return f;
}

static bool
pack_grow(struct frpc_file *f, uint32_t need_bytes)
{
	uint8_t *bigger;
	uint32_t cap;

	if (need_bytes <= f->cap) {
		return true;
	}
	cap = MAX(need_bytes, 2 * f->cap);
	cap = MAX(cap, 256u);
	bigger = kalloc_data(cap, Z_WAITOK | Z_ZERO);
	if (bigger == NULL) {
		return false;
	}
	if (f->size) {
		memcpy(bigger, f->data, f->size);
	}
	if (f->ours && f->cap) {
		uint8_t *old = __DECONST(uint8_t *, f->data);

		kfree_data(old, f->cap);
	}
	frpc_written_bytes += cap - f->cap;
	f->data = bigger;
	f->cap = cap;
	f->ours = true;
	return true;
}

static struct frpc_file *
handle_file(uint32_t h)
{
	return h >= FRPC_HANDLE && h < FRPC_HANDLE + FRPC_OPEN && frpc_open[h - FRPC_HANDLE].used ?
	    frpc_open[h - FRPC_HANDLE].file : NULL;
}

static uint32_t
do_fopen(struct frpc_dom *d, const char *name, const char *mode, uint32_t *h)
{
	char path[256], alt[256];
	struct frpc_file *f;
	bool write = mode != NULL && (mode[0] == 'w' || mode[0] == 'a' || strchr(mode, '+') != NULL);
	unsigned i;

	if (name == NULL || mode == NULL) {
		return AEE_EBADPARM;
	}
	if (name[0] != '/') {
		snprintf(alt, sizeof(alt), "/vendor/dsp/adsp/%s", name);
		if (!norm_path(alt, path, sizeof(path))) {
			return AEE_EBADPARM;
		}
	} else if (!norm_path(name, path, sizeof(path))) {
		return AEE_EBADPARM;
	}
	lck_mtx_lock(&frpc_fs_lock);
	f = pack_find(path);
	if (write && !path_writable(path)) {
		lck_mtx_unlock(&frpc_fs_lock);
		if (d->refusals++ < 24) {
			tell("fastrpc[%s]: fopen %s \"%s\": refused (writes only under /persist)\n", d->name, name, mode);
		}
		return 13; /* EACCES */
	}
	if (!write && (f == NULL || f->dir)) {
		lck_mtx_unlock(&frpc_fs_lock);
		if (d->pd == AUDIO_PD || d->missing++ < 32) {
			tell("fastrpc[%s]: fopen %s: not in pack\n", d->name, name);
		}
		return 2; /* ENOENT */
	}
	if (write && (mode[0] == 'w' || f == NULL || !f->ours)) {
		struct frpc_file *old = f;

		f = pack_make(path, false);
		if (f == NULL) {
			lck_mtx_unlock(&frpc_fs_lock);
			return AEE_ENOMEMORY;
		}
		if (old != NULL && mode[0] != 'w' && old->size) {
			if (!pack_grow(f, old->size)) {
				lck_mtx_unlock(&frpc_fs_lock);
				return AEE_ENOMEMORY;
			}
			memcpy(__DECONST(uint8_t *, f->data), old->data, old->size);
			f->size = old->size;
		}
	}
	for (i = 0; i < FRPC_OPEN && frpc_open[i].used; i++) {
	}
	if (i == FRPC_OPEN) {
		lck_mtx_unlock(&frpc_fs_lock);
		return AEE_EOUTOFHANDLES;
	}
	frpc_open[i].used = true;
	frpc_open[i].file = f;
	frpc_open[i].pos = mode[0] == 'a' ? f->size : 0;
	frpc_open[i].eof = false;
	*h = FRPC_HANDLE + i;
	d->opens++;
	uint32_t fsz = f->size;
	lck_mtx_unlock(&frpc_fs_lock);
	if (d->pd == AUDIO_PD) {
		tell("fastrpc[audio]: fopen %s \"%s\" -> handle %#x (%u bytes)\n", name, mode, *h, fsz);
	}
	return 0;
}

static int
entry_rank(const char *n)
{
	size_t l = strlen(n);

	if (strnstr(n, "tsl2522", l) || strnstr(n, "lsm6dsv", l)) {
		return 0;
	}
	if (strnstr(n, "qmc6308", l) || strnstr(n, "sip1328", l)) {
		return 1;
	}
	return strncmp(n, "sns_", 4) == 0 ? 2 : 3;
}

static uint32_t
do_opendir(struct frpc_dom *d, const char *name, uint64_t *h)
{
	char path[256];
	size_t pl;
	unsigned idx, n = 0;
	const char **names;
	struct frpc_file *self;

	if (name == NULL || !norm_path(name, path, sizeof(path))) {
		return AEE_EBADPARM;
	}
	lck_mtx_lock(&frpc_fs_lock);
	self = pack_find(path);
	if (strcmp(path, "/") != 0 && (self == NULL || !self->dir)) {
		lck_mtx_unlock(&frpc_fs_lock);
		if (d->missing++ < 32) {
			tell("fastrpc[%s]: opendir %s: not in pack\n", d->name, name);
		}
		return 2;
	}
	for (idx = 0; idx < FRPC_DIRS && frpc_dirs[idx].used; idx++) {
	}
	if (idx == FRPC_DIRS) {
		lck_mtx_unlock(&frpc_fs_lock);
		return AEE_EOUTOFHANDLES;
	}
	names = kalloc_data(sizeof(*names) * FRPC_FILES, Z_WAITOK | Z_ZERO);
	if (names == NULL) {
		lck_mtx_unlock(&frpc_fs_lock);
		return AEE_ENOMEMORY;
	}
	pl = strcmp(path, "/") == 0 ? 0 : strlen(path);
	for (unsigned i = 0; i < frpc_file_count; i++) {
		const char *p = frpc_files[i].path, *rest;

		if (frpc_files[i].gone || strncmp(p, path, pl) != 0 || p[pl] != '/' || p[pl + 1] == 0) {
			continue;
		}
		rest = p + pl + 1;
		if (strchr(rest, '/') != NULL) {
			continue;
		}
		unsigned k = n++;

		while (k > 0 && (entry_rank(names[k - 1]) > entry_rank(rest) ||
		    (entry_rank(names[k - 1]) == entry_rank(rest) && strcmp(names[k - 1], rest) > 0))) {
			names[k] = names[k - 1];
			k--;
		}
		names[k] = rest;
	}
	frpc_dirs[idx].used = true;
	frpc_dirs[idx].names = names;
	frpc_dirs[idx].n = n;
	frpc_dirs[idx].at = 0;
	*h = FRPC_HANDLE + idx;
	lck_mtx_unlock(&frpc_fs_lock);
	tell("fastrpc[%s]: opendir %s: %u entries\n", d->name, name, n);
	return 0;
}

static uint32_t
do_stat(struct frpc_dom *d, const char *name, uint8_t *out)
{
	char path[256], alt[256];
	struct frpc_file *f;
	uint64_t ino = 1469598103934665603ull, size;
	uint32_t mode, nlink = 1;
	int64_t when = 1230768000;

	if (name == NULL) {
		return AEE_EBADPARM;
	}
	if (name[0] != '/') {
		snprintf(alt, sizeof(alt), "/vendor/dsp/adsp/%s", name);
		if (!norm_path(alt, path, sizeof(path))) {
			return AEE_EBADPARM;
		}
	} else if (!norm_path(name, path, sizeof(path))) {
		return AEE_EBADPARM;
	}
	lck_mtx_lock(&frpc_fs_lock);
	f = strcmp(path, "/") == 0 ? NULL : pack_find(path);
	if (f == NULL && strcmp(path, "/") != 0) {
		lck_mtx_unlock(&frpc_fs_lock);
		if (d->pd == AUDIO_PD || d->missing++ < 32) {
			tell("fastrpc[%s]: stat %s: not in pack\n", d->name, name);
		}
		return 2;
	}
	mode = (f == NULL || f->dir) ? 040755u : 0100644u;
	size = (f == NULL || f->dir) ? 4096ull : f->size;
	lck_mtx_unlock(&frpc_fs_lock);
	if (d->pd == AUDIO_PD) {
		tell("fastrpc[audio]: stat %s -> %llu bytes\n", name, size);
	}
	for (const char *c = path; *c; c++) {
		ino = (ino ^ (uint8_t)*c) * 1099511628211ull;
	}
	bzero(out, 96);
	memcpy(out + 16, &ino, 8);
	memcpy(out + 24, &mode, 4);
	memcpy(out + 28, &nlink, 4);
	memcpy(out + 40, &size, 8);
	memcpy(out + 48, &when, 8);
	memcpy(out + 64, &when, 8);
	memcpy(out + 80, &when, 8);
	return 0;
}

/* ---- the DSP's calls into us -------------------------------------------------------------------------------- */

struct buffers {
	uint32_t n;
	struct {
		const uint8_t *data;
		uint32_t length;
	} b[MAX_ARGS];
};

static uint32_t
word(const struct buffers *in, uint32_t at)
{
	uint32_t w = 0;

	if (in->n > 0 && at + 4 <= in->b[0].length) {
		memcpy(&w, in->b[0].data + at, 4);
	}
	return w;
}

static bool
string_arg(const struct buffers *in, uint32_t n, char *to, size_t room)
{
	if (n >= in->n || in->b[n].length == 0 || in->b[n].length > room || in->b[n].data[in->b[n].length - 1] != 0) {
		return false;
	}
	memcpy(to, in->b[n].data, in->b[n].length);
	return true;
}

static uint32_t
remotectl(struct frpc_dom *d, uint32_t method, const struct buffers *in, uint8_t **out, const uint32_t *out_length)
{
	char name[64];
	uint32_t handle = 0;
	int32_t error = 0;

	if (method == 1) {
		if (out_length[0] >= 4) {
			bzero(out[0], 4);
		}
		return 0;
	}
	if (method != 0 || !string_arg(in, 1, name, sizeof(name)) || out_length[0] < 8) {
		return AEE_EBADPARM;
	}
	if (strcmp(name, "apps_std") == 0) {
		handle = 1;
	} else if (strcmp(name, "apps_mem") == 0) {
		handle = 2;
	} else if (strcmp(name, "remotectl") == 0) {
		handle = 0;
	} else {
		error = -5;
	}
	memcpy(out[0], &handle, 4);
	memcpy(out[0] + 4, &error, 4);
	tell("fastrpc[%s]: the DSP opens our \"%s\": %s\n", d->name, name, error == 0 ? "given" : "WE HAVE NO SUCH INTERFACE");
	return error == 0 ? 0 : (uint32_t)error;
}

static uint32_t
apps_std(struct frpc_dom *d, uint32_t method, const struct buffers *in, uint8_t **out, const uint32_t *out_length)
{
	char theirs[256], to_path[256], mode[16];
	uint32_t w0 = word(in, 0), w1 = word(in, 4), w2 = word(in, 8);
	uint64_t q0 = 0;

	if (in->n > 0 && in->b[0].length >= 8) {
		memcpy(&q0, in->b[0].data, 8);
	}
	switch (method) {
	case 0: {       /* fopen(name, mode) -> FILE */
		uint32_t h = 0, e;

		if (!string_arg(in, 1, theirs, sizeof(theirs)) || !string_arg(in, 2, mode, sizeof(mode)) || out_length[0] < 4) {
			return AEE_EBADPARM;
		}
		e = do_fopen(d, theirs, mode, &h);
		memcpy(out[0], &h, 4);
		return e;
	}
	case 1: {       /* freopen(FILE, name, mode) -> FILE */
		uint32_t h = 0, e;

		if (!string_arg(in, 1, theirs, sizeof(theirs)) || !string_arg(in, 2, mode, sizeof(mode)) || out_length[0] < 4) {
			return AEE_EBADPARM;
		}
		lck_mtx_lock(&frpc_fs_lock);
		if (handle_file(w0) != NULL) {
			frpc_open[w0 - FRPC_HANDLE].used = false;
		}
		lck_mtx_unlock(&frpc_fs_lock);
		e = do_fopen(d, theirs, mode, &h);
		memcpy(out[0], &h, 4);
		return e;
	}
	case 2:         /* fflush */
	case 23:        /* fsync */
		lck_mtx_lock(&frpc_fs_lock);
		uint32_t rc_fl = handle_file(w0) ? 0 : AEE_EBADPARM;
		lck_mtx_unlock(&frpc_fs_lock);
		return rc_fl;
	case 3:         /* fclose */
		lck_mtx_lock(&frpc_fs_lock);
		if (handle_file(w0) == NULL) {
			lck_mtx_unlock(&frpc_fs_lock);
			return AEE_EBADPARM;
		}
		frpc_open[w0 - FRPC_HANDLE].used = false;
		lck_mtx_unlock(&frpc_fs_lock);
		return 0;
	case 4: {       /* fread(FILE, size) -> {read, eof}, bytes */
		struct frpc_file *f;
		uint32_t pos, got, r[2];

		lck_mtx_lock(&frpc_fs_lock);
		f = handle_file(w0);
		if (f == NULL || out_length[0] < 8 || out_length[1] < w1) {
			lck_mtx_unlock(&frpc_fs_lock);
			return AEE_EBADPARM;
		}
		pos = frpc_open[w0 - FRPC_HANDLE].pos;
		got = pos < f->size ? MIN(w1, f->size - pos) : 0;
		memcpy(out[1], f->data + pos, got);
		frpc_open[w0 - FRPC_HANDLE].pos = pos + got;
		d->reads++;
		lck_mtx_unlock(&frpc_fs_lock);
		r[0] = got;
		r[1] = got < w1;
		memcpy(out[0], r, 8);
		return 0;
	}
	case 5: {       /* fwrite(FILE, buf) -> {written, eof} */
		struct frpc_file *f;
		uint32_t pos, len = in->n > 1 ? in->b[1].length : 0, r[2] = { 0, 0 };

		lck_mtx_lock(&frpc_fs_lock);
		f = handle_file(w0);
		if (f == NULL || !f->ours || out_length[0] < 8) {
			lck_mtx_unlock(&frpc_fs_lock);
			return AEE_EBADPARM;
		}
		pos = frpc_open[w0 - FRPC_HANDLE].pos;
		if (!pack_grow(f, pos + len)) {
			lck_mtx_unlock(&frpc_fs_lock);
			return AEE_ENOMEMORY;
		}
		if (len > 0) {
			memcpy(__DECONST(uint8_t *, f->data) + pos, in->b[1].data, len);
		}
		f->size = MAX(f->size, pos + len);
		frpc_open[w0 - FRPC_HANDLE].pos = pos + len;
		d->writes++;
		lck_mtx_unlock(&frpc_fs_lock);
		r[0] = len;
		memcpy(out[0], r, 8);
		return 0;
	}
	case 8: {       /* ftell(FILE) -> pos */
		lck_mtx_lock(&frpc_fs_lock);
		if (handle_file(w0) == NULL || out_length[0] < 4) {
			lck_mtx_unlock(&frpc_fs_lock);
			return AEE_EBADPARM;
		}
		memcpy(out[0], &frpc_open[w0 - FRPC_HANDLE].pos, 4);
		lck_mtx_unlock(&frpc_fs_lock);
		return 0;
	}
	case 9: {       /* fseek(FILE, offset, whence) */
		struct frpc_file *f;
		int64_t to = (int32_t)w1;

		lck_mtx_lock(&frpc_fs_lock);
		f = handle_file(w0);
		if (f == NULL || w2 > 2) {
			lck_mtx_unlock(&frpc_fs_lock);
			return AEE_EBADPARM;
		}
		to += w2 == 1 ? frpc_open[w0 - FRPC_HANDLE].pos : w2 == 2 ? f->size : 0;
		if (to < 0) {
			lck_mtx_unlock(&frpc_fs_lock);
			return 22;
		}
		frpc_open[w0 - FRPC_HANDLE].pos = (uint32_t)to;
		frpc_open[w0 - FRPC_HANDLE].eof = false;
		lck_mtx_unlock(&frpc_fs_lock);
		return 0;
	}
	case 10: {      /* flen(FILE) -> u64 */
		struct frpc_file *f;
		uint64_t size;

		lck_mtx_lock(&frpc_fs_lock);
		f = handle_file(w0);
		if (f == NULL || out_length[0] < 8) {
			lck_mtx_unlock(&frpc_fs_lock);
			return AEE_EBADPARM;
		}
		size = f->size;
		lck_mtx_unlock(&frpc_fs_lock);
		memcpy(out[0], &size, 8);
		return 0;
	}
	case 11:        /* rewind */
		lck_mtx_lock(&frpc_fs_lock);
		if (handle_file(w0) == NULL) {
			lck_mtx_unlock(&frpc_fs_lock);
			return AEE_EBADPARM;
		}
		frpc_open[w0 - FRPC_HANDLE].pos = 0;
		lck_mtx_unlock(&frpc_fs_lock);
		return 0;
	case 12: {      /* feof(FILE) -> u32 */
		struct frpc_file *f;
		uint32_t eof;

		lck_mtx_lock(&frpc_fs_lock);
		f = handle_file(w0);
		if (f == NULL || out_length[0] < 4) {
			lck_mtx_unlock(&frpc_fs_lock);
			return AEE_EBADPARM;
		}
		eof = frpc_open[w0 - FRPC_HANDLE].pos >= f->size;
		lck_mtx_unlock(&frpc_fs_lock);
		memcpy(out[0], &eof, 4);
		return 0;
	}
	case 15: {      /* print_string(text) */
		if (string_arg(in, 1, theirs, sizeof(theirs)) && d->prints++ < 40) {
			tell("fastrpc[%s]: DSP: %.180s\n", d->name, theirs);
		}
		return 0;
	}
	case 16: {      /* getenv(name) -> {len}, val */
		if (string_arg(in, 1, theirs, sizeof(theirs)) &&
		    (strcmp(theirs, "ADSP_LIBRARY_PATH") == 0 || strcmp(theirs, "DSP_LIBRARY_PATH") == 0) &&
		    out_length[0] >= 4) {
			static const char libpath[] = "/vendor/dsp/adsp";
			uint32_t need = (uint32_t)sizeof(libpath);
			memcpy(out[0], &need, 4);
			if (out_length[1] >= need) {
				memcpy(out[1], libpath, need);
			}
			if (d->pd == AUDIO_PD) {
				tell("fastrpc[audio]: getenv %s -> \"%s\"\n", theirs, libpath);
			}
			return 0;
		}
		return AEE_ENOSUCH;
	}
	case 19: {      /* fopen_with_env(env, delim, name, mode) -> FILE */
		char variable[32];
		uint32_t h = 0, e = 2;

		if (!string_arg(in, 1, variable, sizeof(variable)) || !string_arg(in, 3, theirs, sizeof(theirs)) ||
		    !string_arg(in, 4, mode, sizeof(mode)) || out_length[0] < 4) {
			return AEE_EBADPARM;
		}
		if (theirs[0] == '/') {
			e = do_fopen(d, theirs, mode, &h);
		} else {
			char joined[256];

			if (strcmp(variable, "ADSP_AVS_CFG_PATH") == 0) {
				snprintf(joined, sizeof(joined), "/vendor/etc/acdbdata/%s", theirs);
				e = do_fopen(d, joined, mode, &h);
			} else {
				snprintf(joined, sizeof(joined), "/vendor/dsp/adsp/%s", theirs);
				e = do_fopen(d, joined, mode, &h);
				if (e == 2) {
					snprintf(joined, sizeof(joined), "/usr/lib/qcom/adsp/%s", theirs);
					e = do_fopen(d, joined, mode, &h);
				}
			}
		}
		memcpy(out[0], &h, 4);
		return e;
	}
	case 22: {      /* fileExists(name) -> u8 */
		char path[256], alt[256];
		uint8_t yes = 0;

		if (out_length[0] < 1) {
			return AEE_EBADPARM;
		}
		if (string_arg(in, 1, theirs, sizeof(theirs))) {
			bool ok = false;
			if (theirs[0] != '/') {
				snprintf(alt, sizeof(alt), "/vendor/dsp/adsp/%s", theirs);
				ok = norm_path(alt, path, sizeof(path));
			} else {
				ok = norm_path(theirs, path, sizeof(path));
			}
			if (ok) {
				lck_mtx_lock(&frpc_fs_lock);
				yes = (strcmp(path, "/") == 0 || pack_find(path) != NULL) ? 1 : 0;
				lck_mtx_unlock(&frpc_fs_lock);
			}
			if (d->pd == AUDIO_PD) {
				tell("fastrpc[audio]: fileExists %s -> %u\n", theirs, yes);
			}
		}
		out[0][0] = yes;
		return 0;
	}
	case 24: {      /* fremove(name) */
		char path[256];
		struct frpc_file *f;

		if (!string_arg(in, 1, theirs, sizeof(theirs)) || !norm_path(theirs, path, sizeof(path)) || !path_writable(path)) {
			return 13;
		}
		lck_mtx_lock(&frpc_fs_lock);
		if ((f = pack_find(path)) == NULL) {
			lck_mtx_unlock(&frpc_fs_lock);
			return 2;
		}
		f->gone = true;
		lck_mtx_unlock(&frpc_fs_lock);
		return 0;
	}
	case 26: {      /* opendir(name) -> DIR (u64) */
		uint64_t dir = 0;
		uint32_t e;

		if (!string_arg(in, 1, theirs, sizeof(theirs)) || out_length[0] < 8) {
			return AEE_EBADPARM;
		}
		e = do_opendir(d, theirs, &dir);
		memcpy(out[0], &dir, 8);
		return e;
	}
	case 27: {      /* closedir(DIR) */
		uint64_t idx = q0 - FRPC_HANDLE;

		lck_mtx_lock(&frpc_fs_lock);
		if (q0 < FRPC_HANDLE || idx >= FRPC_DIRS || !frpc_dirs[idx].used) {
			lck_mtx_unlock(&frpc_fs_lock);
			return AEE_EBADPARM;
		}
		kfree_data(frpc_dirs[idx].names, sizeof(*frpc_dirs[idx].names) * FRPC_FILES);
		frpc_dirs[idx].used = false;
		lck_mtx_unlock(&frpc_fs_lock);
		return 0;
	}
	case 28: {      /* readdir(DIR) -> {ino, name[256], eof} */
		uint64_t idx = q0 - FRPC_HANDLE;

		lck_mtx_lock(&frpc_fs_lock);
		if (q0 < FRPC_HANDLE || idx >= FRPC_DIRS || !frpc_dirs[idx].used || out_length[0] < 264) {
			lck_mtx_unlock(&frpc_fs_lock);
			return AEE_EBADPARM;
		}
		bzero(out[0], 264);
		if (frpc_dirs[idx].at >= frpc_dirs[idx].n) {
			out[0][260] = 1;
		} else {
			const char *name = frpc_dirs[idx].names[frpc_dirs[idx].at++];
			uint32_t ino = frpc_dirs[idx].at + 2;

			memcpy(out[0], &ino, 4);
			strlcpy((char *)out[0] + 4, name, 255);
		}
		lck_mtx_unlock(&frpc_fs_lock);
		return 0;
	}
	case 29: {      /* mkdir(name, mode) */
		char path[256];
		struct frpc_file *f;
		uint32_t rc;

		if (!string_arg(in, 1, theirs, sizeof(theirs)) || !norm_path(theirs, path, sizeof(path)) || !path_writable(path)) {
			return 13;
		}
		lck_mtx_lock(&frpc_fs_lock);
		if ((f = pack_find(path)) != NULL) {
			rc = f->dir ? 0 : 17;
		} else {
			rc = pack_make(path, true) ? 0 : AEE_ENOMEMORY;
		}
		lck_mtx_unlock(&frpc_fs_lock);
		return rc;
	}
	case 31: {      /* stat(name) -> 96 bytes */
		if (!string_arg(in, 1, theirs, sizeof(theirs)) || out_length[0] < 96) {
			return AEE_EBADPARM;
		}
		return do_stat(d, theirs, out[0]);
	}
	case 32: {      /* ftrunc(FILE, length) */
		struct frpc_file *f;

		lck_mtx_lock(&frpc_fs_lock);
		f = handle_file(w0);
		if (f == NULL || !f->ours) {
			lck_mtx_unlock(&frpc_fs_lock);
			return AEE_EBADPARM;
		}
		if (w1 > f->size && !pack_grow(f, w1)) {
			lck_mtx_unlock(&frpc_fs_lock);
			return AEE_ENOMEMORY;
		}
		f->size = w1;
		lck_mtx_unlock(&frpc_fs_lock);
		return 0;
	}
	case 33: {      /* frename(from, to) */
		char from[256], to[256];
		struct frpc_file *f, *g;

		if (!string_arg(in, 1, theirs, sizeof(theirs)) || !string_arg(in, 2, to_path, sizeof(to_path)) ||
		    !norm_path(theirs, from, sizeof(from)) || !norm_path(to_path, to, sizeof(to)) ||
		    !path_writable(from) || !path_writable(to)) {
			return 13;
		}
		lck_mtx_lock(&frpc_fs_lock);
		if ((f = pack_find(from)) == NULL) {
			lck_mtx_unlock(&frpc_fs_lock);
			return 2;
		}
		g = pack_make(to, f->dir);
		if (g == NULL) {
			lck_mtx_unlock(&frpc_fs_lock);
			return AEE_ENOMEMORY;
		}
		g->data = f->data;
		g->size = f->size;
		g->cap = f->ours ? f->cap : 0;
		g->ours = true;
		f->gone = true;
		f->cap = 0;
		lck_mtx_unlock(&frpc_fs_lock);
		return 0;
	}
	default:
		if (d->refusals++ < 24) {
			tell("fastrpc[%s]: the DSP asks apps_std for method %u: not served\n", d->name, method);
		}
		return AEE_EUNSUPPORTED;
	}
}

/* apps_mem: request_map64 (2): {heap, local flags, remote flags, -, vin, length} -> {vapps, vadsp} */
static uint32_t
apps_mem(struct frpc_dom *d, uint32_t method, const struct buffers *in, uint8_t **out, const uint32_t *out_length)
{
	struct {
		int32_t process;
		uint32_t flags;
		uint64_t vaddr;
		int32_t num;
		int32_t pad;
	} request;
	struct {
		uint64_t address, size;
	} pages;
	uint64_t answer = 0, length = 0, zero = 0;
	uint32_t rflags = word(in, 8);
	struct frpc_arg args[3];
	int32_t value = -1;
	int error;

	if (method == 1 || method == 3) {
		/* apps_mem_request_unmap / apps_mem_request_unmap64 */
		if (d->pd == AUDIO_PD) {
			tell("fastrpc[audio]: apps_mem unmap (method %u): ok\n", method);
		}
		return 0;
	}
	if (method != 2 || out_length[0] < 16) {
		if (d->refusals++ < 24) {
			tell("fastrpc[%s]: the DSP asks apps_mem for method %u: not served\n", d->name, method);
		}
		return AEE_EUNSUPPORTED;
	}
	if (in->n > 0 && in->b[0].length >= 32) {
		memcpy(&length, in->b[0].data + 24, 8);
	}
	length = (length + 4095) & ~4095ull;
	if (rflags == 0x4u || rflags == 0x8u) {
		/*
		 * ADSP_MMAP_HEAP_ADDR (0x4) / ADSP_MMAP_REMOTE_HEAP_ADDR (0x8):
		 * Hexagon maps these directly as physical addresses assigned to ADSP via TrustZone
		 * (NOT through the APPS SMMU stream). Hand out contiguous ADSP-assigned physical memory.
		 */
		if (length == 0 || d->rheap_pa == 0 || d->rheap_used + length > AUDIO_DYN_HEAP_SIZE) {
			tell("fastrpc[%s]: the DSP asks for %llu bytes remote heap (flags %#x): no ADSP-assigned heap left\n",
			    d->name, length, rflags);
			return AEE_ENOMEMORY;
		}
		bzero(&request, sizeof(request));
		request.process = (int32_t)d->process;
		request.flags = rflags;
		request.num = sizeof(pages);
		pages.address = d->rheap_pa + AUDIO_INIT_HEAP_SIZE + d->rheap_used;
		pages.size = length;
		args[0] = (struct frpc_arg){ &request, sizeof(request) };
		args[1] = (struct frpc_arg){ &pages, sizeof(pages) };
		args[2] = (struct frpc_arg){ &answer, sizeof(answer) };
		error = frpc_call(d, HANDLE_PROCESS, SCALARS(4, 2, 1), args, true, &value);
		if (error != 0 || value != 0) {
			tell("fastrpc[%s]: %llu bytes remote heap (flags %#x, phys %#llx): mapping failed (%d, DSP %d / %#x)\n",
			    d->name, length, rflags, pages.address, error, value, (uint32_t)value);
			space_faults(d, "after apps_mem rheap");
			return AEE_EFAILED;
		}
		d->rheap_used += length;
		memcpy(out[0], &zero, 8);
		answer &= 0xffffffffull;
		memcpy(out[0] + 8, &answer, 8);
		tell("fastrpc[%s]: %llu KB remote heap (flags %#x, phys %#llx) given to the DSP, at its %#llx\n",
		    d->name, length / 1024, rflags, pages.address, answer);
		return 0;
	}
	if (!(rflags & 0x1000u) || length == 0 || d->pool_used + length > POOL_PAGES * 4096ull) {
		tell("fastrpc[%s]: the DSP asks for %llu bytes (flags %#x): %s\n", d->name, length, rflags,
		    !(rflags & 0x1000u) ? "not a request for pages, not served" : "more than there is");
		return AEE_ENOMEMORY;
	}
	bzero(&request, sizeof(request));
	request.process = (int32_t)d->process;
	request.flags = rflags;
	request.num = sizeof(pages);
	pages.address = dsp_address(d, d->pool + d->pool_used);
	pages.size = length;
	args[0] = (struct frpc_arg){ &request, sizeof(request) };
	args[1] = (struct frpc_arg){ &pages, sizeof(pages) };
	args[2] = (struct frpc_arg){ &answer, sizeof(answer) };
	error = frpc_call(d, HANDLE_PROCESS, SCALARS(4, 2, 1), args, true, &value);
	if (error != 0 || value != 0) {
		tell("fastrpc[%s]: %llu bytes (flags %#x) for the DSP: the mapping failed (%d, the DSP's %d / %#x)\n",
		    d->name, length, rflags, error, value, (uint32_t)value);
		space_faults(d, "after apps_mem");
		return AEE_EFAILED;
	}
	d->pool_used += (uint32_t)length;
	memcpy(out[0], &zero, 8);
	answer &= 0xffffffffull;
	memcpy(out[0] + 8, &answer, 8);
	tell("fastrpc[%s]: %llu KB (flags %#x) of ours given to the DSP, at its %#llx\n", d->name, length / 1024, rflags, answer);
	return 0;
}

static bool
unpack(const uint8_t *data, uint32_t length, uint32_t count, struct buffers *in)
{
	uint32_t at = 0;

	in->n = 0;
	for (uint32_t i = 0; i < count; i++) {
		uint32_t n;

		if (i >= MAX_ARGS || at + 4 > length) {
			return false;
		}
		memcpy(&n, data + at, 4);
		at += 4;
		if (n != 0) {
			at = (at + 7) & ~7u;
		}
		if (at + n > length) {
			return false;
		}
		in->b[i].data = data + at;
		in->b[i].length = n;
		at += n;
		in->n++;
	}
	return true;
}

static uint32_t
pack(uint8_t *to, uint32_t room, uint8_t **out, const uint32_t *out_length, uint32_t count)
{
	uint32_t at = 0;

	for (uint32_t i = 0; i < count; i++) {
		if (at + 4 + 8 + out_length[i] > room) {
			return 0;
		}
		memcpy(to + at, &out_length[i], 4);
		at += 4;
		if (out_length[i] != 0) {
			uint32_t aligned = (at + 7) & ~7u;

			bzero(to + at, aligned - at);
			at = aligned;
			memcpy(to + at, out[i], out_length[i]);
			at += out_length[i];
		}
	}
	return at;
}

static bool
out_sizes(uint32_t handle, uint32_t method, const struct buffers *in, uint32_t count, uint32_t *sizes)
{
	bzero(sizes, sizeof(uint32_t) * MAX_ARGS);
	if (count > MAX_ARGS) {
		return false;
	}
	if (handle == 0 && method == 0 && count == 2) {
		sizes[0] = 8;
		sizes[1] = word(in, 4);
	} else if (handle == 0 && method == 1 && count == 2) {
		sizes[0] = 4;
		sizes[1] = word(in, 4);
	} else if (handle == 1 && (method == 0 || method == 1 || method == 8 || method == 12 || method == 19) && count == 1) {
		sizes[0] = 4;
	} else if (handle == 1 && method == 4 && count == 2) {
		sizes[0] = 8;
		sizes[1] = word(in, 4);
	} else if (handle == 1 && (method == 5 || method == 10 || method == 26) && count == 1) {
		sizes[0] = 8;
	} else if (handle == 1 && method == 16 && count == 2) {
		sizes[0] = 4;
		sizes[1] = word(in, 4);
	} else if (handle == 1 && method == 22 && count == 1) {
		sizes[0] = 1;
	} else if (handle == 1 && method == 28 && count == 1) {
		sizes[0] = 264;
	} else if (handle == 1 && method == 31 && count == 1) {
		sizes[0] = 96;
	} else if (handle == 2 && method == 2 && count == 1) {
		sizes[0] = 16;
	} else {
		return count == 0;
	}
	return sizes[1] <= 256 * 1024;
}

#define NEXT_IN                 (68 * 1024)     /* supports fwrite up to 64 KB from the DSP */
#define NEXT_OUT                (260 * 1024)    /* supports fread up to 256 KB to the DSP (.so loading) */
#define OUT_BUF_SIZE            (256 * 1024 + 264)

static void
frpc_thread(void *parameter, __unused wait_result_t result)
{
	struct frpc_dom *d = (struct frpc_dom *)parameter;
	uint8_t *in_packed = NULL, *out_packed = NULL, *out[MAX_ARGS] = { NULL };
	uint32_t out_length[MAX_ARGS] = { 0 }, packed_length = 0, prev_context = 0, prev_result = 0xffffffffu, calls = 0;
	uint32_t listener = 0, handle_out = 0;
	char error_text[256];
	struct frpc_arg args[MAX_ARGS];
	int32_t value = 0;
	int error;
	unsigned waited;

	for (waited = 0; waited < 15000 && d->wanted && !hakios_adsp_fastrpc_open(); waited += 10) {
		sleep_ms(10);
	}
	if (!hakios_adsp_fastrpc_open()) {
		tell("fastrpc[%s]: the DSP's channel \"fastrpcglink-apps-dsp\" is not open: domain not served\n", d->name);
		goto out;
	}
	if (!pack_load(d)) {
		tell("fastrpc[%s]: no /hakios/share/sensors.pack loaded: domain has no files to read\n", d->name);
	}
	lck_mtx_lock(&hakios_smmu_lock);
	if (d->pool == 0 && kmem_alloc(kernel_map, &d->pool, POOL_PAGES * 4096, KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		d->pool = 0;
	}
	d->pool_used = CALL_BYTES;
	error = d->pool != 0 && space_find(d) && space_on(d) ? 0 : ENOMEM;
	lck_mtx_unlock(&hakios_smmu_lock);
	if (error != 0) {
		tell("fastrpc[%s]: no memory the DSP can see: domain not served\n", d->name);
		goto out;
	}
	in_packed = kalloc_data(NEXT_IN, Z_WAITOK | Z_ZERO);
	out_packed = kalloc_data(NEXT_OUT, Z_WAITOK | Z_ZERO);
	for (unsigned i = 0; i < MAX_ARGS; i++) {
		out[i] = kalloc_data(i == 1 ? OUT_BUF_SIZE : 4096, Z_WAITOK | Z_ZERO);
	}
	if (in_packed == NULL || out_packed == NULL || out[MAX_ARGS - 1] == NULL) {
		goto out;
	}

	/* attach to the static PD */
	if (d->pd == AUDIO_PD) {
		/*
		 * AudioPD is a static user PD attached via FASTRPC_RMID_INIT_CREATE_STATIC (method 8, 3 in, 0 out):
		 *   args[0]: { client_id, namelen, pageslen }
		 *   args[1]: "audiopd\0"
		 *   args[2]: { phys_addr, size } (TrustZone-assigned ADSP remote heap)
		 * Matches Linux drivers/misc/fastrpc.c fastrpc_init_create_static_process().
		 */
		static const char pd_name[] = "audiopd";
		struct {
			int32_t client_id;
			uint32_t namelen;
			uint32_t pageslen;
		} inbuf = { (int32_t)d->process, (uint32_t)sizeof(pd_name), 0u };
		struct {
			uint64_t addr;
			uint64_t size;
		} pages = { 0u, 0u };

		if (frpc_audio_heap_setup(d)) {
			inbuf.pageslen = 1u;
			pages.addr = d->rheap_pa;
			pages.size = AUDIO_INIT_HEAP_SIZE;
		}
		args[0] = (struct frpc_arg){ &inbuf, sizeof(inbuf) };
		args[1] = (struct frpc_arg){ (void *)(uintptr_t)pd_name, sizeof(pd_name) };
		args[2] = (struct frpc_arg){ &pages, sizeof(pages) };
		error = frpc_call(d, HANDLE_PROCESS, SCALARS(8, 3, 0), args, true, &value);
		tell("fastrpc[%s]: attach static PD \"%s\" (domain %u, heap %#llx/%llu KB): %s (the DSP says %d / %#x)\n",
		    d->name, pd_name, d->pd, pages.addr, pages.size / 1024u,
		    error ? "NOT ANSWERED" : value ? "REFUSED" : "done", value, (uint32_t)value);
		space_faults(d, "after the attach");
		if (error != 0 || value != 0) {
			goto out;
		}
	} else {
		int32_t process = (int32_t)d->process;

		args[0] = (struct frpc_arg){ &process, sizeof(process) };
		error = frpc_call(d, HANDLE_PROCESS, SCALARS(0, 1, 0), args, true, &value);
		tell("fastrpc[%s]: attach to domain %u: %s (the DSP says %d / %#x)\n",
		    d->name, d->pd, error ? "NOT ANSWERED" : value ? "REFUSED" : "done", value, (uint32_t)value);
		space_faults(d, "after the attach");
		if (error != 0 || value != 0) {
			goto out;
		}
	}
	/* remotectl open "adsp_default_listener" */
	{
		static const char name[] = "adsp_default_listener";
		uint32_t prim_in[2] = { sizeof(name), sizeof(error_text) }, prim_out[2] = { 0, 0 };

		bzero(error_text, sizeof(error_text));
		args[0] = (struct frpc_arg){ prim_in, sizeof(prim_in) };
		args[1] = (struct frpc_arg){ (void *)(uintptr_t)name, sizeof(name) };
		args[2] = (struct frpc_arg){ prim_out, sizeof(prim_out) };
		args[3] = (struct frpc_arg){ error_text, sizeof(error_text) };
		error = frpc_call(d, HANDLE_REMOTECTL, SCALARS(0, 2, 2), args, false, &value);
		error_text[sizeof(error_text) - 1] = 0;
		tell("fastrpc[%s]: open \"%s\": %s (the DSP says %d, handle %u, error %u \"%s\")\n", d->name, name,
		    error ? "NOT ANSWERED" : "answered", value, prim_out[0], prim_out[1], error_text);
		if (error != 0 || value != 0 || prim_out[1] != 0) {
			goto out;
		}
		listener = prim_out[0];
	}
	error = frpc_call(d, listener, SCALARS(0, 0, 0), args, false, &value);
	tell("fastrpc[%s]: our listener registered: %s (the DSP says %d)\n", d->name, error ? "NOT ANSWERED" : "answered", value);
	if (error != 0 || value != 0) {
		goto out;
	}
	error = frpc_call(d, HANDLE_LISTENER, SCALARS(3, 0, 0), args, false, &value);
	tell("fastrpc[%s]: the listener's init2: %s (the DSP says %d); now serving domain %u\n",
	    d->name, error ? "NOT ANSWERED" : "answered", value, d->pd);
	if (error != 0 || value != 0) {
		goto out;
	}

	while (d->wanted) {
		uint32_t prim_in[4] = { prev_context, prev_result, packed_length, NEXT_IN }, prim_out[4] = { 0, 0, 0, 0 };
		uint32_t sc, method, count_out, sizes[MAX_ARGS];
		struct buffers in;

		args[0] = (struct frpc_arg){ prim_in, sizeof(prim_in) };
		args[1] = (struct frpc_arg){ out_packed, packed_length };
		args[2] = (struct frpc_arg){ prim_out, sizeof(prim_out) };
		args[3] = (struct frpc_arg){ in_packed, NEXT_IN };
		error = frpc_call(d, HANDLE_LISTENER, SCALARS(4, 2, 2), args, false, &value);
		if (error != 0 || value != 0) {
			tell("fastrpc[%s]: next2: %s (the DSP says %d): domain %u is no longer served\n",
			    d->name, error ? "NOT ANSWERED" : "refused", value, d->pd);
			break;
		}
		prev_context = prim_out[0];
		handle_out = prim_out[1];
		sc = prim_out[2];
		method = SCALARS_METHOD(sc);
		count_out = SCALARS_OUT(sc);
		packed_length = 0;
		calls++;
		if (!unpack(in_packed, MIN(prim_out[3], NEXT_IN), SCALARS_IN(sc), &in) || SCALARS_HANDLES(sc) != 0) {
			prev_result = AEE_EBADPARM;
			continue;
		}
		if (method == 31 && in.n > 0 && in.b[0].length >= 4) {
			memcpy(&method, in.b[0].data, 4);
			in.b[0].data += 4;
			in.b[0].length -= 4;
		}
		if (!out_sizes(handle_out, method, &in, count_out, sizes)) {
			if (d->refusals++ < 24) {
				tell("fastrpc[%s]: the DSP calls our handle %u method %u (scalars %#x): not served\n",
				    d->name, handle_out, method, sc);
			}
			prev_result = AEE_EUNSUPPORTED;
			continue;
		}
		for (uint32_t i = 0; i < count_out; i++) {
			out_length[i] = sizes[i];
			bzero(out[i], sizes[i]);
		}
		prev_result = handle_out == 0 ? remotectl(d, method, &in, out, out_length) :
		    handle_out == 1 ? apps_std(d, method, &in, out, out_length) :
		    handle_out == 2 ? apps_mem(d, method, &in, out, out_length) : AEE_EUNSUPPORTED;
		packed_length = pack(out_packed, NEXT_OUT, out, out_length, count_out);
		if (calls == 1 || calls % 200 == 0) {
			tell("fastrpc[%s]: %u calls served: %u opens, %u reads, %u writes, %u missing, %u refused\n",
			    d->name, calls, d->opens, d->reads, d->writes, d->missing, d->refusals);
		}
	}
out:
	tell("fastrpc[%s]: domain %u served for %u calls: %u opens, %u reads, %u writes, %u missing, %u refused\n",
	    d->name, d->pd, calls, d->opens, d->reads, d->writes, d->missing, d->refusals);
	for (unsigned i = 0; i < MAX_ARGS; i++) {
		if (out[i] != NULL) {
			kfree_data(out[i], i == 1 ? OUT_BUF_SIZE : 4096);
		}
	}
	if (in_packed != NULL) {
		kfree_data(in_packed, NEXT_IN);
	}
	if (out_packed != NULL) {
		kfree_data(out_packed, NEXT_OUT);
	}
	d->runs = false;
	thread_terminate(current_thread());
}

static void
frpc_start_domain(struct frpc_dom *d)
{
	thread_t thread;

	if (d->runs) {
		return;
	}
	d->wanted = true;
	d->runs = true;
	if (kernel_thread_start(frpc_thread, d, &thread) != KERN_SUCCESS) {
		d->runs = false;
		return;
	}
	thread_deallocate(thread);
}

void
hakios_fastrpc_dsp_up(void)
{
	uint32_t on = 0, audiopd = 1;

	if (PE_parse_boot_argn("sensors", &on, sizeof(on)) && on != 0) {
		frpc_start_domain(&frpc_doms[0]);
	}
	if (hakios_board_has(HAKIOS_HAS_CAMERA_SM8735) || hakios_board_has(HAKIOS_HAS_GPU_A8XX)) {
		PE_parse_boot_argn("audiopd", &audiopd, sizeof(audiopd));
		if (audiopd != 0) {
			frpc_start_domain(&frpc_doms[1]);
		}
	}
}

void
hakios_fastrpc_dsp_down(void)
{
	for (unsigned i = 0; i < FRPC_DOMAINS; i++) {
		frpc_doms[i].wanted = false;
	}
	for (unsigned ms = 0; ms < 2000; ms += 10) {
		bool any = false;
		for (unsigned i = 0; i < FRPC_DOMAINS; i++) {
			if (frpc_doms[i].runs) {
				any = true;
			}
		}
		if (!any) {
			break;
		}
		sleep_ms(10);
	}
	lck_mtx_lock(&hakios_smmu_lock);
	for (unsigned i = 0; i < FRPC_DOMAINS; i++) {
		space_off(&frpc_doms[i]);
	}
	lck_mtx_unlock(&hakios_smmu_lock);
}
