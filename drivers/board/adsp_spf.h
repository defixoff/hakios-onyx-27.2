/*
 * AudioReach SPF / GPR audio path for SM8735 (Onyx) and other AudioReach boards.
 * Included by drivers/board/adsp.c.
 *
 * Implements:
 *   - GPR (General Packet Router) over GLINK channel "adsp_apps" (CHANNEL_GPR)
 *   - step_gpr(): APM_CMD_GET_SPF_STATE (port 3 -> APM IID 1)
 *   - PRM (Proxy Resource Manager) LPASS core & Quinary MI2S IBIT (0x10B @ 3.072 MHz) clock voting
 *   - LPASS LPI TLMM pinmux (0x07760000, gpio6..9 func2) for Quinary MI2S / AW88261
 *   - Dynamic APPS SMMU stream mapping (audio-stream, under hakios_smmu_lock)
 *   - Mainline AudioReach SPF playback graph:
 *       WR_SH_MEM_EP (0x4001) -> PCM_DEC (0x4002) -> PCM_CNV (0x4003) -> I2S_SINK (0x4010)
 *   - sound=1/2/3 diagnostic & test-tone modes, and sound=4 live /dev/hakios-audio sink
 *     with dual AW88261 amplifiers (board/speaker.c) and speaker protection (board/guard.c).
 */
#ifndef HAKIOS_ADSP_SPF_H
#define HAKIOS_ADSP_SPF_H

#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>
#include "smmu.h"
#include "cache.h"

extern lck_mtx_t hakios_smmu_lock;
extern void flush_dcache64(addr64_t addr, unsigned count, int phys);

/* ---- GPR protocol ---------------------------------------------------------------------------------- */

#define GPR_DOMAIN_ADSP                         2u
#define GPR_DOMAIN_APPS                         3u
#define GPR_APM_IID                             1u
#define GPR_SPF_CORE_PORT                       3u      /* onyx-live.dts: spf_core reg = <0x03> */

#define APM_CMD_GRAPH_OPEN                      0x01001000u
#define APM_CMD_GRAPH_PREPARE                   0x01001001u
#define APM_CMD_GRAPH_START                     0x01001002u
#define APM_CMD_GRAPH_STOP                      0x01001003u
#define APM_CMD_GRAPH_CLOSE                     0x01001004u
#define APM_CMD_SET_CFG                         0x01001006u
#define APM_CMD_SHARED_MEM_MAP_REGIONS          0x0100100Cu
#define APM_CMD_SHARED_MEM_UNMAP_REGIONS        0x0100100Du
#define APM_CMD_GET_SPF_STATE                   0x01001021u

#define APM_CMD_RSP_SHARED_MEM_MAP_REGIONS      0x02001001u
#define GPR_BASIC_RSP_RESULT                    0x02001005u
#define APM_CMD_RSP_GET_SPF_STATE               0x02001007u

#define DATA_CMD_WR_SH_MEM_EP_DATA_BUFFER_V2    0x0400100Au
#define DATA_CMD_RD_SH_MEM_EP_DATA_BUFFER_V2    0x0400100Bu
#define DATA_CMD_RSP_WR_SH_MEM_EP_DATA_BUFFER_DONE    0x05001000u
#define DATA_CMD_RSP_WR_SH_MEM_EP_DATA_BUFFER_DONE_V2 0x05001004u
#define DATA_CMD_RSP_RD_SH_MEM_EP_DATA_BUFFER_V2      0x05001005u

/* PRM (Proxy Resource Manager) */
#define PRM_IID                                 2u
#define PRM_OUR_PORT                            7u      /* onyx-live.dts: q6prm reg = <0x07> */
#define PRM_CMD_REQUEST_HW_RSC                  0x0100100Fu
#define PRM_CMD_RELEASE_HW_RSC                  0x01001010u
#define PARAM_ID_RSC_AUDIO_HW_CLK               0x0800102Cu
#define PARAM_ID_RSC_HW_CORE                    0x08001032u
#define PRM_HW_CORE_LPASS                       1u
#define PRM_HW_CORE_LPASS_AUDIO                 2u      /* onyx.dts: vote_lpass_audio_hw (dcodec, required by lpi_pinctrl) */
#define Q6PRM_LPASS_CLK_ID_QUI_MI2S_IBIT        0x10Bu  /* Linux q6prm.h */
#define Q6PRM_CLK_ATTR_COUPLE_NO                1u      /* onyx-live.dts: qcom,mi2s-clk-attribute = <1> */

/* AudioReach module & parameter IDs (Linux audioreach.h / snd_ar_tokens.h) */
#define MODULE_ID_WR_SHARED_MEM_EP              0x07001000u
#define MODULE_ID_PCM_CNV                       0x07001003u
#define MODULE_ID_PCM_DEC                       0x07001005u
#define MODULE_ID_I2S_SINK                      0x0700100Au
#define MODULE_ID_AUDIO_IF_SINK                 0x0700117Cu
#define APM_CONTAINER_PROP_ID_HEAP_ID           0x08001174u
#define APM_CONT_HEAP_DEFAULT                   1u
#define APM_CONTAINER_TYPE_ID_SC                0x0B001000u
#define APM_CONTAINER_TYPE_ID_GC                0x0B001001u /* LPASS v11+ (SM8650/SM8735/SM8750) Generic Container */
#define SPF_CONT_STACK_SIZE                     8192u

#define APM_PARAM_ID_CONTAINER_CONFIG           0x08001000u
#define APM_PARAM_ID_SUB_GRAPH_CONFIG           0x08001001u
#define APM_PARAM_ID_MODULE_LIST                0x08001002u
#define APM_PARAM_ID_MODULE_PROP                0x08001003u
#define APM_PARAM_ID_MODULE_CONN                0x08001004u
#define APM_PARAM_ID_SUB_GRAPH_LIST             0x08001005u
#define PARAM_ID_PCM_OUTPUT_FORMAT_CFG          0x08001008u
#define PARAM_ID_MEDIA_FORMAT                   0x0800100Cu
#define APM_SUB_GRAPH_PROP_ID_PERF_MODE         0x0800100Eu
#define APM_SUB_GRAPH_PROP_ID_DIRECTION         0x0800100Fu
#define APM_SUB_GRAPH_PROP_ID_SCENARIO_ID       0x08001010u
#define APM_CONTAINER_PROP_ID_CAPABILITY_LIST   0x08001011u
#define APM_CONTAINER_PROP_ID_GRAPH_POS         0x08001012u
#define APM_CONTAINER_PROP_ID_STACK_SIZE        0x08001013u
#define APM_CONTAINER_PROP_ID_PROC_DOMAIN       0x08001014u
#define APM_MODULE_PROP_ID_PORT_INFO            0x08001015u
#define PARAM_ID_HW_EP_MF_CFG                   0x08001017u
#define PARAM_ID_HW_EP_FRAME_SIZE_FACTOR        0x08001018u
#define PARAM_ID_I2S_INTF_CFG                   0x08001019u

/* Fixed graph instance IDs for our playback graph (Linux audioreach.h ranges: SG 0x4000+, CONT 0x5000+, MOD 0x6000+) */
#define SPF_SG_FE                               0x00004001u
#define SPF_SG_BE                               0x00004002u
#define SPF_CONT_FE                             0x00005001u
#define SPF_CONT_BE                             0x00005002u
#define SPF_IID_WR_EP                           0x00006001u
#define SPF_IID_PCM_DEC                         0x00006002u
#define SPF_IID_PCM_CNV                         0x00006003u
#define SPF_IID_I2S_SINK                        0x00006010u

/* LPASS LPI TLMM on SM8735 */
#define SPF_LPI_TLMM_PHYS                       0x07760000UL
#define SPF_LPI_TLMM_SIZE                       0x00020000UL

/* Playback DMA buffer (outside audio_cnss_resv_region 0x0..0x18000000; last 4 KB page for out-of-band APM commands) */
#define SPF_PLAY_IOVA                           0x20000000u
#define SPF_PLAY_BYTES                          (64u << 10)
#define SPF_CMD_OFFSET                          (SPF_PLAY_BYTES - 4096u)
#define SPF_PERIOD_FRAMES                       960u            /* 20 ms @ 48 kHz */
#define SPF_PERIOD_BYTES                        (SPF_PERIOD_FRAMES * 4u)
#define SPF_PERIODS                             ((SPF_PLAY_BYTES / 4096u) - 1u)
#define SPF_IN_FLIGHT                           4u
#define SPF_RING_FRAMES                         32768u          /* power of two: indices wrap at UINT32_MAX */
#define SPF_SMMU_SCTLR_ON                       (1u << 0 | 1u << 1 | 1u << 2 | 1u << 5 | 1u << 8 | 1u << 12)
#define SPF_AUDIO_PTE                           (3ull | (1ull << 6) | (2ull << 8) | (1ull << 10) | (1ull << 11))

struct gpr_header {
	uint32_t meta;                          /* [3:0] version 0, [7:4] hdr_words (6), [31:8] pkt_size */
	uint8_t dst_domain, src_domain;
	uint16_t reserved;
	uint32_t src_port, dst_port, token, opcode;
} __attribute__((packed));


static LCK_MTX_DECLARE(gpr_lock, &adsp_lock_group);
static struct {
	volatile bool answered;
	uint32_t waited_token, next_token;
	uint32_t opcode, token, from_port, length, words[64];
	uint32_t in, out;
	volatile uint32_t written, written_bad, read;
	uint32_t written_status;
	volatile uint64_t written_us;
} gpr = { .next_token = 1 };

static bool spf_up;

static void
gpr_input(const uint8_t *data, uint32_t length)
{
	struct gpr_header h;
	uint32_t hdr_len, pay_len;

	if (length < sizeof(h)) {
		return;
	}
	memcpy(&h, data, sizeof(h));
	hdr_len = ((h.meta >> 4) & 0xfu) * 4u;
	if (hdr_len < sizeof(h) || hdr_len > length) {
		return;
	}
	pay_len = length - hdr_len;
	gpr.in++;
	if (h.opcode == DATA_CMD_RSP_WR_SH_MEM_EP_DATA_BUFFER_DONE_V2 ||
	    h.opcode == DATA_CMD_RSP_WR_SH_MEM_EP_DATA_BUFFER_DONE) {
		uint32_t status = 0;
		uint32_t off = (h.opcode == DATA_CMD_RSP_WR_SH_MEM_EP_DATA_BUFFER_DONE_V2) ? 12u : 8u;

		if (pay_len >= off + 4u) {
			memcpy(&status, data + hdr_len + off, sizeof(status));
		}
		if (status != 0) {
			gpr.written_status = status;
			gpr.written_bad++;
		}
		gpr.written_us = now_us();
		__atomic_fetch_add(&gpr.written, 1u, __ATOMIC_RELEASE);
		return;
	}
	if (h.opcode == DATA_CMD_RSP_RD_SH_MEM_EP_DATA_BUFFER_V2) {
		__atomic_fetch_add(&gpr.read, 1u, __ATOMIC_RELEASE);
		return;
	}
	if (gpr.in <= 32) {
		uint32_t w[4] = { 0, 0, 0, 0 };

		memcpy(w, data + hdr_len, pay_len < sizeof(w) ? pay_len : sizeof(w));
		printf("adsp: gpr: < from %#x (dom %u) to %#x (dom %u): opcode %#x token %u %u bytes: %#x %#x %#x %#x\n",
		    h.src_port, h.src_domain, h.dst_port, h.dst_domain, h.opcode, h.token, pay_len, w[0], w[1], w[2], w[3]);
	}
	if (h.token == 0 || h.token != __atomic_load_n(&gpr.waited_token, __ATOMIC_ACQUIRE)) {
		return;
	}
	if (__atomic_load_n(&gpr.answered, __ATOMIC_ACQUIRE)) {
		return;
	}
	bzero(gpr.words, sizeof(gpr.words));
	memcpy(gpr.words, data + hdr_len, pay_len < sizeof(gpr.words) ? pay_len : sizeof(gpr.words));
	gpr.opcode = h.opcode;
	gpr.token = h.token;
	gpr.from_port = h.src_port;
	gpr.length = pay_len;
	__atomic_store_n(&gpr.answered, true, __ATOMIC_RELEASE);
}

static bool
gpr_ask(uint32_t src_port, uint32_t dst_port, uint32_t opcode, const void *payload, uint32_t payload_size, uint32_t ms)
{
	uint32_t size = (uint32_t)sizeof(struct gpr_header) + payload_size;
	uint8_t *packet;
	struct gpr_header *h;
	uint32_t token = 0;
	bool ok = false;
	int error;

	if (size > 0x4000u || !glink.channel[CHANNEL_GPR].open) {
		return false;
	}
	packet = kalloc_data(size, Z_WAITOK | Z_ZERO);
	if (packet == NULL) {
		return false;
	}
	h = (struct gpr_header *)packet;
	h->meta = (6u << 4) | (size << 8);
	h->dst_domain = GPR_DOMAIN_ADSP;
	h->src_domain = GPR_DOMAIN_APPS;
	h->src_port = src_port;
	h->dst_port = dst_port;
	h->opcode = opcode;
	if (payload_size != 0) {
		memcpy(packet + sizeof(*h), payload, payload_size);
	}
	if (ms == 0) {
		h->token = 0;
		error = glink_send(&glink.channel[CHANNEL_GPR], packet, size);
		kfree_data(packet, size);
		if (error == 0) {
			gpr.out++;
			return true;
		}
		return false;
	}
	lck_mtx_lock(&gpr_lock);
	token = gpr.next_token++;
	if (gpr.next_token >= 0x01000000u) {
		gpr.next_token = 1;
	}
	h->token = token;
	__atomic_store_n(&gpr.answered, false, __ATOMIC_RELEASE);
	__atomic_store_n(&gpr.waited_token, token, __ATOMIC_RELEASE);
	error = glink_send(&glink.channel[CHANNEL_GPR], packet, size);
	kfree_data(packet, size);
	if (error != 0) {
		tell("adsp: gpr: > opcode %#x (%u bytes): NOT SENT (%d)\n", opcode, size, error);
	} else {
		gpr.out++;
		for (uint32_t waited = 0; waited < ms; waited++) {
			if (__atomic_load_n(&gpr.answered, __ATOMIC_ACQUIRE)) {
				ok = true;
				break;
			}
			sleep_ms(1);
		}
	}
	__atomic_store_n(&gpr.waited_token, 0, __ATOMIC_RELEASE);
	lck_mtx_unlock(&gpr_lock);
	return ok;
}

static bool
step_gpr(void)
{
	uint32_t wait_seconds = 10, asked = 0, state = 0;
	uint32_t hdr[4] = { 0, 0, 0, 0 };
	uint64_t began = now_us();

	PE_parse_boot_argn("adsp_apr_wait", &wait_seconds, sizeof(wait_seconds));
	while (now_us() - began < wait_seconds * 1000000ull) {
		asked++;
		if (gpr_ask(GPR_SPF_CORE_PORT, GPR_APM_IID, APM_CMD_GET_SPF_STATE, hdr, sizeof(hdr), 500) &&
		    gpr.opcode == APM_CMD_RSP_GET_SPF_STATE && gpr.length >= 4) {
			state = gpr.words[0];
			if (state == 1) {
				break;
			}
		}
		sleep_ms(200);
	}
	spf_up = (state == 1);
	audio_up = spf_up;
	tell("adsp: %u: SPF/GPR %s after %llu ms and %u questions (opcode %#x, state %#x)\n", step,
	    spf_up ? "IS READY" : "NOT READY", (now_us() - began) / 1000, asked, gpr.opcode, state);
	return spf_up;
}

/* ---- PRM & APM helpers ----------------------------------------------------------------------------- */

static bool
spf_prm_cmd(uint32_t opcode, uint32_t param_id, const uint32_t *words, uint32_t count, const char *what)
{
	uint32_t payload[4 + 4 + 8] = { 0 };
	uint32_t size = 16u + 16u + 4u * count;

	payload[3] = 16u + 4u * count;
	payload[4] = PRM_IID;
	payload[5] = param_id;
	payload[6] = 4u * count;
	memcpy(payload + 8, words, 4u * count);
	if (!gpr_ask(PRM_OUR_PORT, PRM_IID, opcode, payload, size, 2000)) {
		tell("adsp: spf: PRM %s: NO ANSWER\n", what);
		return false;
	}
	tell("adsp: spf: PRM %s: opcode %#x status %#x\n", what, gpr.opcode, gpr.length >= 8 ? gpr.words[1] : ~0u);
	return gpr.length >= 8 && gpr.words[1] == 0;
}

static struct {
	vm_offset_t smmu_base, cb_base, tables, buffer;
	uint64_t dsp_addr;
	uint32_t page, pages, match, match2, context;
	uint32_t old_smr, old_s2cr, old_smr2, old_s2cr2, old_sctlr;
	bool active, passed, has_match2;
} spf_smmu;

static struct {
	bool up, core_voted, audio_voted, clocked, mapped, opened, started, amps_ready, amps_on;
	bool lpi_pinned, tlmm_pinned;
	vm_offset_t lpi_base, tlmm_base;
	uint32_t old_lpi_cfg[4], old_tlmm_cfg[4];
	uint32_t clk_id;
	uint32_t handle, sent, written0, src_port;
	uint32_t sg_list[8];
	volatile bool feeder_wanted, feeder_runs;
} spf_play = {
	.clk_id = Q6PRM_LPASS_CLK_ID_QUI_MI2S_IBIT,
	.src_port = GPR_SPF_CORE_PORT,
	.sg_list = { GPR_APM_IID, APM_PARAM_ID_SUB_GRAPH_LIST, 12u, 0, 2u, SPF_SG_FE, SPF_SG_BE, 0u },
};

static bool
spf_apm_cmd_port(uint32_t src_port, uint32_t opcode, const char *what, const void *params, uint32_t size)
{
	bool answered;

	if (spf_play.mapped && size > 64u && size <= 4096u) {
		/* Out-of-band APM command via mapped shared memory (adsp_apps GLINK intents are small) */
		uint64_t addr = spf_smmu.dsp_addr + SPF_CMD_OFFSET;
		uint32_t hdr[4] = { (uint32_t)addr, (uint32_t)(addr >> 32), spf_play.handle, size };

		memcpy((void *)(spf_smmu.buffer + SPF_CMD_OFFSET), params, size);
		flush_dcache64((addr64_t)(spf_smmu.buffer + SPF_CMD_OFFSET), (size + 63u) & ~63u, FALSE);
		hakios_barrier();
		answered = gpr_ask(src_port, GPR_APM_IID, opcode, hdr, sizeof(hdr), 2000);
	} else {
		uint32_t *payload = kalloc_data(16u + size, Z_WAITOK | Z_ZERO);

		if (payload == NULL) {
			return false;
		}
		payload[3] = size;
		if (size != 0) {
			memcpy(payload + 4, params, size);
		}
		answered = gpr_ask(src_port, GPR_APM_IID, opcode, payload, 16u + size, 2000);
		kfree_data(payload, 16u + size);
	}
	if (!answered) {
		tell("adsp: spf: %s (%u bytes): NO ANSWER\n", what, size);
		return false;
	}
	if (gpr.opcode != GPR_BASIC_RSP_RESULT || gpr.length < 8 || gpr.words[0] != opcode) {
		tell("adsp: spf: %s: unexpected opcode %#x (%u bytes: %#x %#x)\n", what, gpr.opcode, gpr.length,
		    gpr.length >= 4 ? gpr.words[0] : 0, gpr.length >= 8 ? gpr.words[1] : 0);
		return false;
	}
	tell("adsp: spf: %s (%u bytes): %s (status %#x)\n", what, size, gpr.words[1] == 0 ? "OK" : "REFUSED", gpr.words[1]);
	return gpr.words[1] == 0;
}

static bool
spf_apm_cmd(uint32_t opcode, const char *what, const void *params, uint32_t size)
{
	return spf_apm_cmd_port(spf_play.src_port, opcode, what, params, size);
}

/* ---- Dynamic APPS SMMU mapping for audio-stream ---------------------------------------------------- */

static bool
spf_smmu_on(void)
{
	const struct hakios_board *b = hakios_board();
	uint32_t stream = b->smmu.audio_stream[0], mask = b->smmu.audio_stream[1];
	bool used[256] = { false };
	uint32_t scr0, idr0, idr1, matches, contexts;

	if (b->smmu.apps == 0 || stream == 0) {
		tell("adsp: spf: no apps SMMU or audio-stream in SoC DTS\n");
		return false;
	}
	lck_mtx_lock(&hakios_smmu_lock);
	if (spf_smmu.active) {
		lck_mtx_unlock(&hakios_smmu_lock);
		return true;
	}
	if (spf_smmu.buffer == 0 && kmem_alloc(kernel_map, &spf_smmu.buffer, SPF_PLAY_BYTES,
	    KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		spf_smmu.buffer = 0;
		lck_mtx_unlock(&hakios_smmu_lock);
		tell("adsp: spf: failed to allocate %u-byte DMA buffer\n", SPF_PLAY_BYTES);
		return false;
	}
	if (spf_smmu.smmu_base == 0) {
		spf_smmu.smmu_base = ml_io_map(b->smmu.apps, 0x100000);
	}
	scr0 = rd(spf_smmu.smmu_base + SMMU_SCR0);
	idr0 = rd(spf_smmu.smmu_base + SMMU_IDR0);
	idr1 = rd(spf_smmu.smmu_base + SMMU_IDR1);
	matches = idr0 & 0xffu;
	contexts = idr1 & 0xffu;
	spf_smmu.page = (idr1 >> 31) ? 0x10000u : 0x1000u;
	spf_smmu.pages = 2u << ((idr1 >> 28) & 7u);
	if ((scr0 & (1u << 3)) || 2u * spf_smmu.pages * spf_smmu.page != 0x100000u) {
		lck_mtx_unlock(&hakios_smmu_lock);
		tell("adsp: spf: unsupported SMMU geometry (scr0 %#x idr1 %#x)\n", scr0, idr1);
		return false;
	}
	spf_smmu.match = ~0u;
	spf_smmu.match2 = ~0u;
	spf_smmu.has_match2 = false;
	spf_smmu.passed = false;
	for (uint32_t n = 0; n < matches && SMMU_SMR(n) < 0xc00; n++) {
		uint32_t smr = rd(spf_smmu.smmu_base + SMMU_SMR(n));
		uint32_t s2cr = rd(spf_smmu.smmu_base + SMMU_S2CR(n));

		if (smr >> 31) {
			used[s2cr & 0xffu] = true;
			if (((smr & 0x7fffu) ^ stream) == 0 && ((smr >> 16) & 0x7fffu) == mask) {
				if (((s2cr >> 16) & 3u) == 1u) {
					spf_smmu.passed = true;
					break;
				}
			}
		} else if (spf_smmu.match == ~0u) {
			spf_smmu.match = n;
			spf_smmu.old_smr = smr;
			spf_smmu.old_s2cr = s2cr;
		} else if (spf_smmu.match2 == ~0u) {
			spf_smmu.match2 = n;
			spf_smmu.old_smr2 = smr;
			spf_smmu.old_s2cr2 = s2cr;
		}
	}
	if (spf_smmu.passed) {
		spf_smmu.dsp_addr = (uint64_t)kvtophys(spf_smmu.buffer) | ((uint64_t)(stream & 0xfu) << 32);
		spf_smmu.active = true;
		lck_mtx_unlock(&hakios_smmu_lock);
		tell("adsp: spf: audio-stream %#x is bypassed; using phys %#llx\n", stream, spf_smmu.dsp_addr);
		return true;
	}
	for (spf_smmu.context = 0; spf_smmu.context < contexts && used[spf_smmu.context]; spf_smmu.context++) {
	}
	if (spf_smmu.match == ~0u || spf_smmu.context >= contexts) {
		lck_mtx_unlock(&hakios_smmu_lock);
		tell("adsp: spf: no free SMMU match/context\n");
		return false;
	}
	if (spf_smmu.tables == 0 && kmem_alloc(kernel_map, &spf_smmu.tables, 3 * 4096,
	    KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		spf_smmu.tables = 0;
		lck_mtx_unlock(&hakios_smmu_lock);
		return false;
	}
	uint64_t *l1 = (uint64_t *)spf_smmu.tables;
	uint64_t *l2 = (uint64_t *)(spf_smmu.tables + 4096);
	uint64_t *l3 = (uint64_t *)(spf_smmu.tables + 8192);
	bzero(l1, 3 * 4096);
	l1[(SPF_PLAY_IOVA >> 30) & 0x1ffu] = (uint64_t)kvtophys((vm_offset_t)l2) | 3ull;
	l2[(SPF_PLAY_IOVA >> 21) & 0x1ffu] = (uint64_t)kvtophys((vm_offset_t)l3) | 3ull;
	for (uint32_t off = 0; off < SPF_PLAY_BYTES; off += 4096) {
		uint32_t iova = SPF_PLAY_IOVA + off;
		l3[(iova >> 12) & 0x1ffu] = (uint64_t)kvtophys(spf_smmu.buffer + off) | SPF_AUDIO_PTE;
	}
	flush_dcache64((addr64_t)spf_smmu.tables, 3 * 4096, FALSE);
	flush_dcache64((addr64_t)spf_smmu.buffer, SPF_PLAY_BYTES, FALSE);
	hakios_barrier();

	vm_offset_t gr1 = spf_smmu.smmu_base + spf_smmu.page;
	uint32_t cb_off = spf_smmu.pages * spf_smmu.page + spf_smmu.context * spf_smmu.page;
	uint64_t ttbr0 = (uint64_t)kvtophys((vm_offset_t)l1) | ((uint64_t)spf_smmu.context << 48);
	spf_smmu.cb_base = spf_smmu.smmu_base + cb_off;
	spf_smmu.old_sctlr = rd(spf_smmu.cb_base + SMMU_CB_SCTLR);
	wr(spf_smmu.cb_base + SMMU_CB_SCTLR, 0);
	wr(gr1 + SMMU_CBA2R(spf_smmu.context), SMMU_CBA2R_64_BIT);
	wr(gr1 + SMMU_CBAR(spf_smmu.context), SMMU_CBAR_STAGE_1);
	wr(spf_smmu.cb_base + SMMU_CB_TCR2, SMMU_TCR2);
	wr(spf_smmu.cb_base + SMMU_CB_TCR, SMMU_TCR_39_BITS);
	wr(spf_smmu.cb_base + SMMU_CB_TTBR0, (uint32_t)ttbr0);
	wr(spf_smmu.cb_base + SMMU_CB_TTBR0 + 4, (uint32_t)(ttbr0 >> 32));
	wr(spf_smmu.cb_base + SMMU_CB_TTBR1, 0);
	wr(spf_smmu.cb_base + SMMU_CB_TTBR1 + 4, 0);
	wr(spf_smmu.cb_base + SMMU_CB_MAIR0, SMMU_MAIR0);
	wr(spf_smmu.cb_base + SMMU_CB_FSR, SMMU_FSR_ALL);
	wr(spf_smmu.cb_base + SMMU_CB_TLBIASID, spf_smmu.context);
	wr(spf_smmu.cb_base + SMMU_CB_TLBSYNC, 0);
	hakios_barrier();
	wr(spf_smmu.cb_base + SMMU_CB_SCTLR, SPF_SMMU_SCTLR_ON);
	wr(spf_smmu.smmu_base + SMMU_S2CR(spf_smmu.match), spf_smmu.context);
	wr(spf_smmu.smmu_base + SMMU_SMR(spf_smmu.match), (1u << 31) | (mask << 16) | stream);
	/* SM8735 qcom,msm-audio-ion also uses companion stream (stream + 0x40, mask 0x20) */
	if (spf_smmu.match2 != ~0u && stream == 0x1001u) {
		wr(spf_smmu.smmu_base + SMMU_S2CR(spf_smmu.match2), spf_smmu.context);
		wr(spf_smmu.smmu_base + SMMU_SMR(spf_smmu.match2), (1u << 31) | (0x20u << 16) | (stream + 0x40u));
		spf_smmu.has_match2 = true;
	}
	hakios_barrier();

	spf_smmu.dsp_addr = (uint64_t)SPF_PLAY_IOVA | ((uint64_t)(stream & 0xfu) << 32);
	spf_smmu.active = true;
	lck_mtx_unlock(&hakios_smmu_lock);
	tell("adsp: spf: SMMU mapped stream %#x/%#x%s on match %u / cb %u -> dsp %#llx\n",
	    stream, mask, spf_smmu.has_match2 ? " + 0x1041/0x20" : "", spf_smmu.match, spf_smmu.context, spf_smmu.dsp_addr);
	return true;
}

static void
spf_smmu_faults(void)
{
	if (!spf_smmu.active || spf_smmu.passed) {
		return;
	}
	uint32_t fsr = rd(spf_smmu.cb_base + SMMU_CB_FSR);
	uint32_t sgfsr = rd(spf_smmu.smmu_base + SMMU_SGFSR);
	if ((fsr & SMMU_FSR_ALL) != 0 || sgfsr != 0) {
		uint64_t far = ((uint64_t)rd(spf_smmu.cb_base + SMMU_CB_FAR + 4) << 32) | rd(spf_smmu.cb_base + SMMU_CB_FAR);
		tell("adsp: spf: SMMU FAULT cb %u: fsr %#x far %#llx fsynr0 %#x; global sgfsr %#x stream %#x\n",
		    spf_smmu.context, fsr, far, rd(spf_smmu.cb_base + SMMU_CB_FSYNR0), sgfsr, rd(spf_smmu.smmu_base + SMMU_SGFSYNR1));
	}
}

static void
spf_smmu_off(void)
{
	lck_mtx_lock(&hakios_smmu_lock);
	if (spf_smmu.active && !spf_smmu.passed) {
		spf_smmu_faults();
		if (spf_smmu.has_match2) {
			wr(spf_smmu.smmu_base + SMMU_SMR(spf_smmu.match2), spf_smmu.old_smr2);
			wr(spf_smmu.smmu_base + SMMU_S2CR(spf_smmu.match2), spf_smmu.old_s2cr2);
			spf_smmu.has_match2 = false;
		}
		wr(spf_smmu.smmu_base + SMMU_SMR(spf_smmu.match), spf_smmu.old_smr);
		wr(spf_smmu.smmu_base + SMMU_S2CR(spf_smmu.match), spf_smmu.old_s2cr);
		wr(spf_smmu.cb_base + SMMU_CB_SCTLR, spf_smmu.old_sctlr);
		hakios_barrier();
	}
	spf_smmu.active = false;
	lck_mtx_unlock(&hakios_smmu_lock);
}

/* ---- Standard Mainline AudioReach Playback Graph --------------------------------------------------- */

static bool
spf_try_graph_open(const char *label, uint32_t fe_mode, bool with_be, bool with_heap, bool raw_param_sz,
    uint32_t perf_mode, uint32_t fe_cap, uint32_t be_cap, uint32_t stack_sz, uint32_t src_port,
    uint32_t be_dir, uint32_t be_pos)
{
	uint32_t w[224];
	uint32_t n = 0;
	bool with_fe = (fe_mode > 0);
	uint32_t n_sg = (with_fe ? 1u : 0u) + (with_be ? 1u : 0u);
	uint32_t n_cont = n_sg;
	uint32_t fe_mods = fe_mode; /* 0=none, 1=WR_EP, 2=WR_EP+PCM_CNV, 3=WR_EP+PCM_DEC+PCM_CNV */
	uint32_t be_mods = with_be ? 1u : 0u;
	uint32_t n_mods = fe_mods + be_mods;
	uint32_t n_conn = (fe_mods > 1u ? fe_mods - 1u : 0u) + (with_fe && with_be ? 1u : 0u);
	uint32_t cont_props = with_heap ? 5u : 4u;
	uint32_t cont_obj_bytes = 8u + 16u + (cont_props - 1u) * 12u;

	/* 1. APM_PARAM_ID_SUB_GRAPH_CONFIG */
	uint32_t sg_raw = 4u + n_sg * (8u + 3u * 12u);
	uint32_t sg_pad = (sg_raw + 7u) & ~7u;
	w[n++] = GPR_APM_IID; w[n++] = APM_PARAM_ID_SUB_GRAPH_CONFIG; w[n++] = raw_param_sz ? sg_raw : sg_pad; w[n++] = 0;
	w[n++] = n_sg;
	if (with_fe) {
		w[n++] = SPF_SG_FE; w[n++] = 3u;
		w[n++] = APM_SUB_GRAPH_PROP_ID_PERF_MODE;   w[n++] = 4u; w[n++] = perf_mode;
		w[n++] = APM_SUB_GRAPH_PROP_ID_DIRECTION;   w[n++] = 4u; w[n++] = 2u; /* RX */
		w[n++] = APM_SUB_GRAPH_PROP_ID_SCENARIO_ID; w[n++] = 4u; w[n++] = 1u; /* AUDIO_PLAYBACK */
	}
	if (with_be) {
		w[n++] = SPF_SG_BE; w[n++] = 3u;
		w[n++] = APM_SUB_GRAPH_PROP_ID_PERF_MODE;   w[n++] = 4u; w[n++] = perf_mode;
		w[n++] = APM_SUB_GRAPH_PROP_ID_DIRECTION;   w[n++] = 4u; w[n++] = be_dir;
		w[n++] = APM_SUB_GRAPH_PROP_ID_SCENARIO_ID; w[n++] = 4u; w[n++] = 1u; /* AUDIO_PLAYBACK */
	}
	if (sg_pad > sg_raw) {
		w[n++] = 0;
	}

	/* 2. APM_PARAM_ID_CONTAINER_CONFIG */
	uint32_t cont_raw = 4u + n_cont * cont_obj_bytes;
	uint32_t cont_pad = (cont_raw + 7u) & ~7u;
	w[n++] = GPR_APM_IID; w[n++] = APM_PARAM_ID_CONTAINER_CONFIG; w[n++] = raw_param_sz ? cont_raw : cont_pad; w[n++] = 0;
	w[n++] = n_cont;
	if (with_fe) {
		w[n++] = SPF_CONT_FE; w[n++] = cont_props;
		w[n++] = APM_CONTAINER_PROP_ID_CAPABILITY_LIST; w[n++] = 8u; w[n++] = 1u; w[n++] = fe_cap;
		w[n++] = APM_CONTAINER_PROP_ID_GRAPH_POS;       w[n++] = 4u; w[n++] = 1u; /* STREAM */
		w[n++] = APM_CONTAINER_PROP_ID_STACK_SIZE;      w[n++] = 4u; w[n++] = stack_sz;
		w[n++] = APM_CONTAINER_PROP_ID_PROC_DOMAIN;     w[n++] = 4u; w[n++] = 2u; /* ADSP */
		if (with_heap) {
			w[n++] = APM_CONTAINER_PROP_ID_HEAP_ID; w[n++] = 4u; w[n++] = APM_CONT_HEAP_DEFAULT;
		}
	}
	if (with_be) {
		w[n++] = SPF_CONT_BE; w[n++] = cont_props;
		w[n++] = APM_CONTAINER_PROP_ID_CAPABILITY_LIST; w[n++] = 8u; w[n++] = 1u; w[n++] = be_cap;
		w[n++] = APM_CONTAINER_PROP_ID_GRAPH_POS;       w[n++] = 4u; w[n++] = be_pos;
		w[n++] = APM_CONTAINER_PROP_ID_STACK_SIZE;      w[n++] = 4u; w[n++] = stack_sz;
		w[n++] = APM_CONTAINER_PROP_ID_PROC_DOMAIN;     w[n++] = 4u; w[n++] = 2u;
		if (with_heap) {
			w[n++] = APM_CONTAINER_PROP_ID_HEAP_ID; w[n++] = 4u; w[n++] = APM_CONT_HEAP_DEFAULT;
		}
	}
	if (cont_pad > cont_raw) {
		w[n++] = 0;
	}

	/* 3. APM_PARAM_ID_MODULE_LIST */
	uint32_t ml_raw = 4u + (with_fe ? 12u + fe_mods * 8u : 0u) + (with_be ? 12u + be_mods * 8u : 0u);
	uint32_t ml_pad = (ml_raw + 7u) & ~7u;
	w[n++] = GPR_APM_IID; w[n++] = APM_PARAM_ID_MODULE_LIST; w[n++] = raw_param_sz ? ml_raw : ml_pad; w[n++] = 0;
	w[n++] = n_cont;
	if (with_fe) {
		w[n++] = SPF_SG_FE; w[n++] = SPF_CONT_FE; w[n++] = fe_mods;
		w[n++] = MODULE_ID_WR_SHARED_MEM_EP; w[n++] = SPF_IID_WR_EP;
		if (fe_mode == 3u) {
			w[n++] = MODULE_ID_PCM_DEC;  w[n++] = SPF_IID_PCM_DEC;
		}
		if (fe_mode >= 2u) {
			w[n++] = MODULE_ID_PCM_CNV;  w[n++] = SPF_IID_PCM_CNV;
		}
	}
	if (with_be) {
		w[n++] = SPF_SG_BE; w[n++] = SPF_CONT_BE; w[n++] = 1u;
		w[n++] = MODULE_ID_I2S_SINK;         w[n++] = SPF_IID_I2S_SINK;
	}
	if (ml_pad > ml_raw) {
		w[n++] = 0;
	}

	/* 4. APM_PARAM_ID_MODULE_PROP */
	uint32_t mp_raw = 4u + n_mods * 24u;
	uint32_t mp_pad = (mp_raw + 7u) & ~7u;
	w[n++] = GPR_APM_IID; w[n++] = APM_PARAM_ID_MODULE_PROP; w[n++] = raw_param_sz ? mp_raw : mp_pad; w[n++] = 0;
	w[n++] = n_mods;
	if (with_fe) {
		w[n++] = SPF_IID_WR_EP;   w[n++] = 1u; w[n++] = APM_MODULE_PROP_ID_PORT_INFO; w[n++] = 8u; w[n++] = 0u; w[n++] = 1u;
		if (fe_mode == 3u) {
			w[n++] = SPF_IID_PCM_DEC; w[n++] = 1u; w[n++] = APM_MODULE_PROP_ID_PORT_INFO; w[n++] = 8u; w[n++] = 1u; w[n++] = 1u;
		}
		if (fe_mode >= 2u) {
			w[n++] = SPF_IID_PCM_CNV; w[n++] = 1u; w[n++] = APM_MODULE_PROP_ID_PORT_INFO; w[n++] = 8u; w[n++] = 1u; w[n++] = 1u;
		}
	}
	if (with_be) {
		w[n++] = SPF_IID_I2S_SINK; w[n++] = 1u; w[n++] = APM_MODULE_PROP_ID_PORT_INFO; w[n++] = 8u; w[n++] = 1u; w[n++] = 0u;
	}
	if (mp_pad > mp_raw) {
		w[n++] = 0;
	}

	/* 5. APM_PARAM_ID_MODULE_CONN (always emitted, matching Linux audioreach_alloc_graph_pkt) */
	{
		uint32_t mc_raw = 4u + n_conn * 16u;
		uint32_t mc_pad = (mc_raw + 7u) & ~7u;
		w[n++] = GPR_APM_IID; w[n++] = APM_PARAM_ID_MODULE_CONN; w[n++] = raw_param_sz ? mc_raw : mc_pad; w[n++] = 0;
		w[n++] = n_conn;
		if (fe_mode == 3u) {
			w[n++] = SPF_IID_WR_EP;   w[n++] = 1u; w[n++] = SPF_IID_PCM_DEC; w[n++] = 2u;
			w[n++] = SPF_IID_PCM_DEC; w[n++] = 1u; w[n++] = SPF_IID_PCM_CNV; w[n++] = 2u;
		} else if (fe_mode == 2u) {
			w[n++] = SPF_IID_WR_EP;   w[n++] = 1u; w[n++] = SPF_IID_PCM_CNV; w[n++] = 2u;
		}
		if (with_fe && with_be) {
			uint32_t src_iid = (fe_mode >= 2u) ? SPF_IID_PCM_CNV : SPF_IID_WR_EP;
			w[n++] = src_iid; w[n++] = 1u; w[n++] = SPF_IID_I2S_SINK; w[n++] = 2u;
		}
		if (mc_pad > mc_raw) {
			w[n++] = 0;
		}
	}

	if (spf_apm_cmd_port(src_port, APM_CMD_GRAPH_OPEN, label, w, n * 4u)) {
		spf_play.src_port = src_port;
		return true;
	}
	return false;
}

static bool
spf_open_playback_graph(void)
{
	/* LPASS v11+ (SM8650/SM8735/SM8750, audioreach-topology LPASS_VER_COMPAT=110000):
	 * Generic Container = APM_CONTAINER_TYPE_ID_GC (0x0B001001), stack = 8192 bytes!
	 * (0x0B001000 is SC = Specialized Container; 0x1/0x3 are legacy pre-v11 cap IDs.) */
	if (spf_try_graph_open("open (GC 0x0B001001 8K TX/STR)", 3u, true, false, false, 2u,
	    APM_CONTAINER_TYPE_ID_GC, APM_CONTAINER_TYPE_ID_GC, SPF_CONT_STACK_SIZE, GPR_SPF_CORE_PORT, 1u, 1u)) {
		return true;
	}
	spf_smmu_faults();
	if (spf_try_graph_open("open (GC 0x0B001001 8K RX/GDEV)", 3u, true, false, false, 2u,
	    APM_CONTAINER_TYPE_ID_GC, APM_CONTAINER_TYPE_ID_GC, SPF_CONT_STACK_SIZE, GPR_SPF_CORE_PORT, 2u, 4u)) {
		return true;
	}
	if (spf_try_graph_open("open (GC 0x0B001001 8K raw+p2000)", 3u, true, false, true, 2u,
	    APM_CONTAINER_TYPE_ID_GC, APM_CONTAINER_TYPE_ID_GC, SPF_CONT_STACK_SIZE, 0x2000u, 1u, 1u)) {
		return true;
	}
	if (spf_try_graph_open("open (GC 0x0B001001 8K +heap)", 3u, true, true, false, 2u,
	    APM_CONTAINER_TYPE_ID_GC, APM_CONTAINER_TYPE_ID_GC, SPF_CONT_STACK_SIZE, GPR_SPF_CORE_PORT, 1u, 1u)) {
		return true;
	}
	/* Minimal 1-module isolation probes with GC 0x0B001001 + 8K stack */
	if (spf_try_graph_open("diag: WR_EP only (GC 8K)", 1u, false, false, false, 2u,
	    APM_CONTAINER_TYPE_ID_GC, APM_CONTAINER_TYPE_ID_GC, SPF_CONT_STACK_SIZE, GPR_SPF_CORE_PORT, 2u, 1u)) {
		uint32_t cl[6] = { GPR_APM_IID, APM_PARAM_ID_SUB_GRAPH_LIST, 8u, 0, 1u, SPF_SG_FE };
		spf_apm_cmd(APM_CMD_GRAPH_CLOSE, "diag: close FE", cl, sizeof(cl));
	}
	if (spf_try_graph_open("diag: I2S only (GC 8K)", 0u, true, false, false, 2u,
	    APM_CONTAINER_TYPE_ID_GC, APM_CONTAINER_TYPE_ID_GC, SPF_CONT_STACK_SIZE, GPR_SPF_CORE_PORT, 1u, 1u)) {
		uint32_t cl[6] = { GPR_APM_IID, APM_PARAM_ID_SUB_GRAPH_LIST, 8u, 0, 1u, SPF_SG_BE };
		spf_apm_cmd(APM_CMD_GRAPH_CLOSE, "diag: close BE", cl, sizeof(cl));
	}
	return false;
}

static bool
spf_configure_fe_formats(void)
{
	/* 1. WR_SH_MEM_EP input media format: 48 kHz, 16-bit, 2 ch, LE, fixed-point PCM (matches sm8850_dsp.c) */
	{
		uint32_t mf[4 + 8] = {
			SPF_IID_WR_EP, PARAM_ID_MEDIA_FORMAT, 30u, 0,
			1u, 0x09001000u, 18u,           /* DATA_FORMAT_FIXED_POINT, MEDIA_FMT_ID_PCM, payload 18 B */
			48000u,                         /* sample_rate */
			16u | (1u << 16),               /* bit_width=16, alignment=LSB(1) */
			16u | (15u << 16),              /* bits_per_sample=16, q_factor=15 */
			1u | (2u << 16),                /* endianness=LE(1), num_channels=2 (uint16_t) */
			1u | (2u << 8),                 /* channel map: FL(1), FR(2) */
		};
		if (!spf_apm_cmd(APM_CMD_SET_CFG, "WR_EP media format", mf, sizeof(mf))) {
			return false;
		}
	}

	/* 2. PCM_DEC (16-bit deinterleaved) & PCM_CNV (32-bit deinterleaved for 32-bit I2S) output format */
	{
		uint32_t of[2 * (4 + 8)] = { 0 };

		/* PCM_DEC -> 16-bit deinterleaved unpacked */
		of[0] = SPF_IID_PCM_DEC; of[1] = PARAM_ID_PCM_OUTPUT_FORMAT_CFG; of[2] = 30u; of[3] = 0;
		of[4] = 1u; of[5] = 0x09001000u; of[6] = 18u;
		of[7] = 16u | (1u << 16); of[8] = 16u | (15u << 16); of[9] = 1u | (3u << 16);
		of[10] = 0u | (2u << 16); of[11] = 1u | (2u << 8);

		/* PCM_CNV -> 32-bit deinterleaved unpacked (matches AW88261 32-bit / 64 Fs I2S) */
		of[12] = SPF_IID_PCM_CNV; of[13] = PARAM_ID_PCM_OUTPUT_FORMAT_CFG; of[14] = 30u; of[15] = 0;
		of[16] = 1u; of[17] = 0x09001000u; of[18] = 18u;
		of[19] = 32u | (1u << 16); of[20] = 32u | (31u << 16); of[21] = 1u | (3u << 16);
		of[22] = 0u | (2u << 16); of[23] = 1u | (2u << 8);

		if (!spf_apm_cmd(APM_CMD_SET_CFG, "PCM_DEC + PCM_CNV output format", of, sizeof(of))) {
			return false;
		}
	}
	return true;
}

static bool
spf_configure_i2s_sink(uint32_t lpaif_type, uint32_t intf_idx, uint32_t sd_line, uint32_t ws_src, const char *label)
{
	{
		uint32_t cfg[4 + 4] = {
			SPF_IID_I2S_SINK, PARAM_ID_I2S_INTF_CFG, 12u, 0,
			lpaif_type, intf_idx, (sd_line & 0xffffu) | ((ws_src & 0xffffu) << 16), 0,
		};
		if (!spf_apm_cmd(APM_CMD_SET_CFG, label, cfg, sizeof(cfg))) {
			return false;
		}
	}
	/* I2S_SINK HW EP media format (48 kHz, 32-bit, 2 ch, fixed-point) */
	{
		uint32_t mf[4 + 4] = {
			SPF_IID_I2S_SINK, PARAM_ID_HW_EP_MF_CFG, 12u, 0,
			48000u,
			32u | (2u << 16),               /* bit_width=32, num_channels=2 */
			1u,                             /* DATA_FORMAT_FIXED_POINT */
			0,
		};
		if (!spf_apm_cmd(APM_CMD_SET_CFG, "I2S_SINK HW_EP_MF_CFG (48k 32b 2ch)", mf, sizeof(mf))) {
			return false;
		}
	}
	/* I2S_SINK frame size factor */
	{
		uint32_t fs[4 + 2] = {
			SPF_IID_I2S_SINK, PARAM_ID_HW_EP_FRAME_SIZE_FACTOR, 4u, 0,
			1u, 0,
		};
		if (!spf_apm_cmd(APM_CMD_SET_CFG, "I2S_SINK FRAME_SIZE_FACTOR (1)", fs, sizeof(fs))) {
			return false;
		}
	}
	return true;
}

static bool
spf_switch_prm_clk(uint32_t new_clk_id, uint32_t clk_attr)
{
	uint32_t clk_words[5] = { 1u, new_clk_id, 3072000u, clk_attr, 0u };
	char lbl[48];

	if (spf_play.clocked) {
		uint32_t rel[2] = { 1u, spf_play.clk_id };
		spf_prm_cmd(PRM_CMD_RELEASE_HW_RSC, PARAM_ID_RSC_AUDIO_HW_CLK, rel, 2, "PRM clk release");
		spf_play.clocked = false;
	}
	snprintf(lbl, sizeof(lbl), "PRM clk %#x 3.072M attr=%u", new_clk_id, clk_attr);
	if (spf_prm_cmd(PRM_CMD_REQUEST_HW_RSC, PARAM_ID_RSC_AUDIO_HW_CLK, clk_words, 5, lbl)) {
		spf_play.clk_id = new_clk_id;
		spf_play.clocked = true;
		return true;
	}
	return false;
}

/* ---- Playback session state & live Darwin sink ----------------------------------------------------- */

static const int16_t spf_tone_1khz[48] = {
	0, 428, 848, 1254, 1638, 1995, 2317, 2600, 2838, 3028, 3165, 3249, 3277, 3249, 3165, 3028, 2838, 2600, 2317, 1995,
	1638, 1254, 848, 428, 0, -428, -848, -1254, -1638, -1995, -2317, -2600, -2838, -3028, -3165, -3249, -3277, -3249,
	-3165, -3028, -2838, -2600, -2317, -1995, -1639, -1254, -848, -428,
};

static int16_t *spf_ring;
static volatile uint32_t spf_ring_head, spf_ring_tail;
static volatile uint64_t spf_last_sound_us;
static volatile uint64_t spf_ios_sound_us;
static volatile bool spf_voice_rings_here;
static volatile bool spf_voice_rings_there;

static uint32_t
spf_spk_sink(const int16_t *frames, uint32_t count)
{
	uint32_t head = __atomic_load_n(&spf_ring_head, __ATOMIC_RELAXED);
	uint32_t room = SPF_RING_FRAMES - (head - __atomic_load_n(&spf_ring_tail, __ATOMIC_ACQUIRE));
	uint32_t taken = count < room ? count : room;
	bool sound = false;

	if (spf_ring == NULL) {
		return 0;
	}
	for (uint32_t i = 0; i < taken; i++) {
		int16_t l = frames[2 * i], r = frames[2 * i + 1];
		spf_ring[2 * ((head + i) % SPF_RING_FRAMES)] = l;
		spf_ring[2 * ((head + i) % SPF_RING_FRAMES) + 1] = r;
		if (l > 4 || l < -4 || r > 4 || r < -4) {
			sound = true;
		}
	}
	if (sound) {
		uint64_t t = now_us();
		__atomic_store_n(&spf_last_sound_us, t, __ATOMIC_RELEASE);
		__atomic_store_n(&spf_ios_sound_us, t, __ATOMIC_RELEASE);
	}
	__atomic_store_n(&spf_ring_head, head + taken, __ATOMIC_RELEASE);
	return taken;
}

static bool
spf_play_send_period(void)
{
	uint32_t slot = spf_play.sent % SPF_PERIODS;
	uint64_t addr = spf_smmu.dsp_addr + 4096ull * slot;
	uint32_t buf[11] = { (uint32_t)addr, (uint32_t)(addr >> 32), spf_play.handle, SPF_PERIOD_BYTES, 0, 0, 0, 0, 0, 0, 0 };

	flush_dcache64((addr64_t)(spf_smmu.buffer + 4096u * slot), SPF_PERIOD_BYTES, FALSE);
	hakios_barrier();
	if (!gpr_ask(spf_play.src_port, SPF_IID_WR_EP, DATA_CMD_WR_SH_MEM_EP_DATA_BUFFER_V2, buf, sizeof(buf), 0)) {
		return false;
	}
	spf_play.sent++;
	return true;
}

static void
spf_play_down(void)
{
	uint32_t core = PRM_HW_CORE_LPASS;

	if (!spf_play.up) {
		return;
	}
	hakios_audio_set_sink(NULL, NULL);
	if (spf_play.amps_on || spf_play.amps_ready) {
		hakios_speaker_stop();
		spf_play.amps_on = false;
	}
	if (spf_play.started) {
		spf_apm_cmd(APM_CMD_GRAPH_STOP, "stop", spf_play.sg_list, sizeof(spf_play.sg_list));
		spf_play.started = false;
	}
	if (spf_play.opened) {
		spf_apm_cmd(APM_CMD_GRAPH_CLOSE, "close", spf_play.sg_list, sizeof(spf_play.sg_list));
		spf_play.opened = false;
	}
	if (spf_play.mapped) {
		gpr_ask(GPR_SPF_CORE_PORT, GPR_APM_IID, APM_CMD_SHARED_MEM_UNMAP_REGIONS, &spf_play.handle, sizeof(spf_play.handle), 2000);
		spf_play.mapped = false;
		spf_play.handle = 0;
	}
	spf_smmu_off();
	if (spf_play.lpi_pinned && spf_play.lpi_base != 0) {
		const struct hakios_board *b = hakios_board();
		for (unsigned i = 0; i < 4; i++) {
			wr(spf_play.lpi_base + 0x1000UL * b->speaker.sound_pin[i], spf_play.old_lpi_cfg[i]);
		}
		spf_play.lpi_pinned = false;
	}
	if (spf_play.tlmm_pinned && spf_play.tlmm_base != 0) {
		const struct hakios_board *b = hakios_board();
		for (unsigned i = 0; i < 4; i++) {
			unsigned tpin = 138u + b->speaker.sound_pin[i];
			wr(spf_play.tlmm_base + 0x1000UL * tpin, spf_play.old_tlmm_cfg[i]);
		}
		spf_play.tlmm_pinned = false;
	}
	if (spf_play.clocked) {
		uint32_t rel[2] = { 1u, spf_play.clk_id };
		spf_prm_cmd(PRM_CMD_RELEASE_HW_RSC, PARAM_ID_RSC_AUDIO_HW_CLK, rel, 2, "Quinary MI2S IBIT off");
		spf_play.clocked = false;
	}
	if (spf_play.audio_voted) {
		uint32_t dcodec = PRM_HW_CORE_LPASS_AUDIO;
		spf_prm_cmd(PRM_CMD_RELEASE_HW_RSC, PARAM_ID_RSC_HW_CORE, &dcodec, 1, "LPASS audio off");
		spf_play.audio_voted = false;
	}
	if (spf_play.core_voted) {
		spf_prm_cmd(PRM_CMD_RELEASE_HW_RSC, PARAM_ID_RSC_HW_CORE, &core, 1, "LPASS core off");
		spf_play.core_voted = false;
	}
	spf_play.up = false;
}

static bool
spf_play_up(bool with_amps)
{
	const struct hakios_board *b = hakios_board();
	uint32_t core = PRM_HW_CORE_LPASS;
	uint32_t clk_id = Q6PRM_LPASS_CLK_ID_QUI_MI2S_IBIT;
	uint32_t clk_attr = Q6PRM_CLK_ATTR_COUPLE_NO;

	PE_parse_boot_argn("adsp_clk_id", &clk_id, sizeof(clk_id));
	PE_parse_boot_argn("adsp_clk_attr", &clk_attr, sizeof(clk_attr));
	spf_play.clk_id = clk_id;
	uint32_t clk_words[5] = { 1u, clk_id, 3072000u, clk_attr, 0u };

	if (spf_play.up) {
		return true;
	}
	spf_play.up = true;
	spf_play.sent = 0;
	spf_play.written0 = __atomic_load_n(&gpr.written, __ATOMIC_ACQUIRE);

	/* 1. Vote LPASS core & audio (dcodec) ON via PRM (both required by lpi_pinctrl@07760000 in onyx.dts) */
	spf_play.core_voted = spf_prm_cmd(PRM_CMD_REQUEST_HW_RSC, PARAM_ID_RSC_HW_CORE, &core, 1, "LPASS core on");
	if (!spf_play.core_voted) {
		goto fail;
	}
	{
		uint32_t dcodec = PRM_HW_CORE_LPASS_AUDIO;
		spf_play.audio_voted = spf_prm_cmd(PRM_CMD_REQUEST_HW_RSC, PARAM_ID_RSC_HW_CORE, &dcodec, 1, "LPASS audio (dcodec) on");
	}

	/* 2a. Hand physical pins (onyx.dts quin_mi2s_pinctrl: qcom,tlmm-pins = <0x90 0x93> = GPIO 144..147)
	 *     from main APPS TLMM to LPASS LPI by clearing BIT(11) (EGPIO_ENABLE=0 -> LPI owns the pad). */
	if (b->speaker.lpi_pins && b->pins.tlmm != 0) {
		uint32_t rd_tcfg[4];
		if (spf_play.tlmm_base == 0) {
			spf_play.tlmm_base = ml_io_map(b->pins.tlmm, 0x100000UL);
		}
		for (unsigned i = 0; i < 4; i++) {
			unsigned tpin = 138u + b->speaker.sound_pin[i];
			uint32_t tcfg = rd(spf_play.tlmm_base + 0x1000UL * tpin);
			spf_play.old_tlmm_cfg[i] = tcfg;
			if (tcfg & (1u << 11)) {
				wr(spf_play.tlmm_base + 0x1000UL * tpin, tcfg & ~(1u << 11));
			}
			rd_tcfg[i] = rd(spf_play.tlmm_base + 0x1000UL * tpin);
		}
		spf_play.tlmm_pinned = true;
		tell("adsp: spf: main TLMM pins %u,%u,%u,%u (EGPIO->LPI): old=%#x,%#x,%#x,%#x -> now=%#x,%#x,%#x,%#x\n",
		    138u + b->speaker.sound_pin[0], 138u + b->speaker.sound_pin[1],
		    138u + b->speaker.sound_pin[2], 138u + b->speaker.sound_pin[3],
		    spf_play.old_tlmm_cfg[0], spf_play.old_tlmm_cfg[1], spf_play.old_tlmm_cfg[2], spf_play.old_tlmm_cfg[3],
		    rd_tcfg[0], rd_tcfg[1], rd_tcfg[2], rd_tcfg[3]);
	}

	/* 2b. Configure LPASS LPI TLMM pins (gpio6..9 func2) for Quinary MI2S, preserving upper bits (BIT(10)) */
	if (b->speaker.lpi_pins) {
		uint32_t rd_cfg[4];
		if (spf_play.lpi_base == 0) {
			spf_play.lpi_base = ml_io_map(SPF_LPI_TLMM_PHYS, SPF_LPI_TLMM_SIZE);
		}
		for (unsigned i = 0; i < 4; i++) {
			unsigned pin = b->speaker.sound_pin[i];
			uint32_t cfg = rd(spf_play.lpi_base + 0x1000UL * pin);
			uint32_t want = (cfg & ~0x3ffu) | ((uint32_t)b->speaker.sound_function << 2) | (3u << 6) | (1u << 9);
			spf_play.old_lpi_cfg[i] = cfg;
			wr(spf_play.lpi_base + 0x1000UL * pin + 4, 2u);
			wr(spf_play.lpi_base + 0x1000UL * pin, want);
			rd_cfg[i] = rd(spf_play.lpi_base + 0x1000UL * pin);
		}
		spf_play.lpi_pinned = true;
		tell("adsp: spf: LPI TLMM pins %u,%u,%u,%u set to func %u (8 mA): old=%#x,%#x,%#x,%#x -> now=%#x,%#x,%#x,%#x\n",
		    b->speaker.sound_pin[0], b->speaker.sound_pin[1], b->speaker.sound_pin[2], b->speaker.sound_pin[3],
		    b->speaker.sound_function,
		    spf_play.old_lpi_cfg[0], spf_play.old_lpi_cfg[1], spf_play.old_lpi_cfg[2], spf_play.old_lpi_cfg[3],
		    rd_cfg[0], rd_cfg[1], rd_cfg[2], rd_cfg[3]);
	}

	/* 3. Request Quinary MI2S IBIT clock (3.072 MHz = 48 kHz * 2 * 32-bit) */
	spf_play.clocked = spf_prm_cmd(PRM_CMD_REQUEST_HW_RSC, PARAM_ID_RSC_AUDIO_HW_CLK, clk_words, 5, "Quinary MI2S IBIT 3.072 MHz");
	if (!spf_play.clocked) {
		goto fail;
	}

	/* 4. Map 64 KB DMA buffer in APPS SMMU and APM shared memory */
	if (!spf_smmu_on()) {
		goto fail;
	}
	{
		/* mem_pool_id (u16) | num_regions (u16), property_flag (u32), shm_addr_lsw, shm_addr_msw, mem_size_bytes */
		uint32_t map[5] = {
			3u | (1u << 16),                /* APM_MEMORY_MAP_SHMEM8_4K_POOL (3), 1 region */
			0u,                             /* property_flag */
			(uint32_t)spf_smmu.dsp_addr,
			(uint32_t)(spf_smmu.dsp_addr >> 32),
			SPF_PLAY_BYTES,
		};
		if (!gpr_ask(GPR_SPF_CORE_PORT, GPR_APM_IID, APM_CMD_SHARED_MEM_MAP_REGIONS, map, sizeof(map), 2000) ||
		    gpr.opcode != APM_CMD_RSP_SHARED_MEM_MAP_REGIONS || gpr.length < 4 || gpr.words[0] == 0) {
			tell("adsp: spf: APM_CMD_SHARED_MEM_MAP_REGIONS failed (opcode %#x, w0 %#x, w1 %#x)\n",
			    gpr.opcode, gpr.words[0], gpr.words[1]);
			goto fail;
		}
		spf_play.handle = gpr.words[0];
		spf_play.mapped = true;
		tell("adsp: spf: APM shared memory mapped (handle %#x)\n", spf_play.handle);
	}

	/* 5. Prepare dual AW88261 amplifiers BEFORE probing I2S interfaces so hakios_speaker_check_pll() can detect BCLK */
	if (with_amps && hakios_board_has(HAKIOS_HAS_SPEAKER_AW88261)) {
		uint64_t acf_size = 0;
		const uint8_t *acf = hakios_adsp_fw_file("aw882xx_acf.bin", &acf_size);

		if (acf != NULL) {
			spf_play.amps_ready = hakios_speaker_prepare(acf, acf_size);
			hakios_adsp_fw_free(acf, acf_size);
			tell("adsp: spf: AW88261 amplifiers %s\n", spf_play.amps_ready ? "PREPARED" : "PREPARE FAILED (staying off)");
		} else {
			tell("adsp: spf: /fw/aw882xx_acf.bin not found (amplifiers staying off)\n");
		}
	}

	/* 6. Open, configure & start playback graph вЂ” with safe AW88261 PLL-guided auto-discovery of (lpaif_type, intf_idx, clk_id) */
	{
		uint32_t ov_lpaif = 0xffffffffu, ov_idx = 0xffffffffu, sd_line = 2u, ws_src = 1u;
		PE_parse_boot_argn("adsp_lpaif_type", &ov_lpaif, sizeof(ov_lpaif));
		PE_parse_boot_argn("adsp_intf_idx", &ov_idx, sizeof(ov_idx));
		PE_parse_boot_argn("adsp_sd_line", &sd_line, sizeof(sd_line));
		PE_parse_boot_argn("adsp_ws_src", &ws_src, sizeof(ws_src));

		static const struct {
			uint32_t lpaif, idx;
			const char *name;
		} cands[] = {
			{ 3u, 0u, "VA=3,idx=0" },
			{ 5u, 1u, "AUD=5,idx=1" },
			{ 5u, 2u, "AUD=5,idx=2" },
			{ 5u, 0u, "AUD=5,idx=0" },
			{ 5u, 3u, "AUD=5,idx=3" },
			{ 3u, 1u, "VA=3,idx=1" },
			{ 3u, 2u, "VA=3,idx=2" },
			{ 3u, 3u, "VA=3,idx=3" },
			{ 3u, 4u, "VA=3,idx=4" },
			{ 1u, 0u, "RXTX=1,idx=0" },
			{ 1u, 1u, "RXTX=1,idx=1" },
			{ 1u, 2u, "RXTX=1,idx=2" },
			{ 1u, 3u, "RXTX=1,idx=3" },
			{ 1u, 4u, "RXTX=1,idx=4" },
			{ 2u, 0u, "WSA=2,idx=0" },
			{ 2u, 1u, "WSA=2,idx=1" },
			{ 2u, 2u, "WSA=2,idx=2" },
			{ 0u, 0u, "LPAIF=0,idx=0" },
			{ 0u, 1u, "LPAIF=0,idx=1" },
			{ 0u, 2u, "LPAIF=0,idx=2" },
			{ 0u, 3u, "LPAIF=0,idx=3" },
			{ 4u, 0u, "AXI=4,idx=0" },
			{ 4u, 1u, "AXI=4,idx=1" },
			{ 4u, 2u, "AXI=4,idx=2" },
			{ 4u, 3u, "AXI=4,idx=3" },
			{ 6u, 0u, "SDR=6,idx=0" },
			{ 6u, 1u, "SDR=6,idx=1" },
			{ 6u, 2u, "SDR=6,idx=2" },
		};
		static const uint32_t alt_clks[] = { 0x10Bu, 0x108u, 0x10Du, 0x10Fu, 0x102u, 0x104u, 0x106u, 0x110u, 0x112u, 0x114u, 0x116u };

		if (ov_lpaif != 0xffffffffu || ov_idx != 0xffffffffu) {
			uint32_t lt = (ov_lpaif != 0xffffffffu) ? ov_lpaif : 5u;
			uint32_t ix = (ov_idx != 0xffffffffu) ? ov_idx : 1u;
			if (!(spf_play.opened = spf_open_playback_graph()) ||
			    !spf_configure_fe_formats() ||
			    !spf_configure_i2s_sink(lt, ix, sd_line, ws_src, "I2S_INTF_CFG (cmdline)") ||
			    !spf_apm_cmd(APM_CMD_GRAPH_PREPARE, "prepare", spf_play.sg_list, sizeof(spf_play.sg_list)) ||
			    !(spf_play.started = spf_apm_cmd(APM_CMD_GRAPH_START, "start", spf_play.sg_list, sizeof(spf_play.sg_list)))) {
				goto fail;
			}
		} else {
			bool pll_locked = false;
			bool have_fallback = false;
			uint32_t fb_lpaif = 5u, fb_idx = 1u;

			if (!(spf_play.opened = spf_open_playback_graph()) || !spf_configure_fe_formats()) {
				goto fail;
			}

			for (unsigned c = 0; c < sizeof(cands) / sizeof(cands[0]); c++) {
				if (!spf_play.opened) {
					if (!(spf_play.opened = spf_open_playback_graph()) || !spf_configure_fe_formats()) {
						goto fail;
					}
				}
				if (!spf_configure_i2s_sink(cands[c].lpaif, cands[c].idx, sd_line, ws_src, cands[c].name)) {
					continue;
				}
				if (!have_fallback) {
					have_fallback = true;
					fb_lpaif = cands[c].lpaif;
					fb_idx = cands[c].idx;
				}
				if (!spf_apm_cmd(APM_CMD_GRAPH_PREPARE, "prepare", spf_play.sg_list, sizeof(spf_play.sg_list)) ||
				    !(spf_play.started = spf_apm_cmd(APM_CMD_GRAPH_START, "start", spf_play.sg_list, sizeof(spf_play.sg_list)))) {
					spf_apm_cmd(APM_CMD_GRAPH_CLOSE, "close", spf_play.sg_list, sizeof(spf_play.sg_list));
					spf_play.opened = false;
					continue;
				}
				/* Reset period counters for this candidate and prime 2 silence periods so I2S clocks out BCLK */
				spf_play.sent = 0;
				spf_play.written0 = __atomic_load_n(&gpr.written, __ATOMIC_ACQUIRE);
				for (unsigned p = 0; p < 2; p++) {
					int16_t *dst = (int16_t *)(spf_smmu.buffer + 4096u * (spf_play.sent % SPF_PERIODS));
					bzero(dst, SPF_PERIOD_BYTES);
					if (!spf_play_send_period()) {
						goto fail;
					}
				}
				sleep_ms(5);

				if (!spf_play.amps_ready) {
					pll_locked = true;
					break;
				}

				uint16_t st = 0xffff;
				if (hakios_speaker_check_pll(&st)) {
					tell("adsp: spf: PLL LOCKED! winner=(%s, clk=%#x, SYSST=%#04x)\n", cands[c].name, spf_play.clk_id, st);
					pll_locked = true;
					break;
				}
				tell("adsp: spf: probe (%s, clk=%#x): AW88261 SYSST=%#04x (no lock)\n", cands[c].name, spf_play.clk_id, st);

				/* On AUD=5 idx=0/1/2/3, also test alternative PRM MI2S IBIT clock IDs while graph is active */
				if (cands[c].lpaif == 5u && cands[c].idx <= 3u) {
					for (unsigned k = 0; k < sizeof(alt_clks) / sizeof(alt_clks[0]); k++) {
						if (alt_clks[k] == spf_play.clk_id) {
							continue;
						}
						if (!spf_switch_prm_clk(alt_clks[k], clk_attr)) {
							continue;
						}
						sleep_ms(3);
						if (hakios_speaker_check_pll(&st)) {
							tell("adsp: spf: PLL LOCKED! winner=(%s, clk=%#x, SYSST=%#04x)\n",
							    cands[c].name, spf_play.clk_id, st);
							pll_locked = true;
							break;
						}
					}
					if (pll_locked) {
						break;
					}
					(void)spf_switch_prm_clk(clk_id, clk_attr);
				}

				spf_apm_cmd(APM_CMD_GRAPH_STOP, "stop", spf_play.sg_list, sizeof(spf_play.sg_list));
				spf_play.started = false;
				spf_apm_cmd(APM_CMD_GRAPH_CLOSE, "close", spf_play.sg_list, sizeof(spf_play.sg_list));
				spf_play.opened = false;
			}

			if (!pll_locked) {
				if (!have_fallback) {
					goto fail;
				}
				tell("adsp: spf: no (lpaif,idx,clk) locked AW88261 PLL; falling back to (%u,%u)\n", fb_lpaif, fb_idx);
				if (!(spf_play.opened = spf_open_playback_graph()) ||
				    !spf_configure_fe_formats() ||
				    !spf_configure_i2s_sink(fb_lpaif, fb_idx, sd_line, ws_src, "I2S_INTF_CFG (fallback)") ||
				    !spf_apm_cmd(APM_CMD_GRAPH_PREPARE, "prepare", spf_play.sg_list, sizeof(spf_play.sg_list)) ||
				    !(spf_play.started = spf_apm_cmd(APM_CMD_GRAPH_START, "start", spf_play.sg_list, sizeof(spf_play.sg_list)))) {
					goto fail;
				}
			}
		}
	}

	/* Quick BCLK activity check on LPI pin 6 (SCK) & main TLMM pin 144 */
	if (b->speaker.lpi_pins && spf_play.lpi_base != 0) {
		unsigned pin0 = b->speaker.sound_pin[0];
		uint32_t lpi_prev = rd(spf_play.lpi_base + 0x1000UL * pin0 + 4) & 1u;
		uint32_t lpi_edges = 0, tlmm_edges = 0;
		uint32_t tlmm_prev = (spf_play.tlmm_base != 0) ? (rd(spf_play.tlmm_base + 0x1000UL * (138u + pin0) + 4) & 1u) : 0u;

		for (unsigned k = 0; k < 64; k++) {
			uint32_t lv = rd(spf_play.lpi_base + 0x1000UL * pin0 + 4) & 1u;
			if (lv != lpi_prev) {
				lpi_edges++;
				lpi_prev = lv;
			}
			if (spf_play.tlmm_base != 0) {
				uint32_t tv = rd(spf_play.tlmm_base + 0x1000UL * (138u + pin0) + 4) & 1u;
				if (tv != tlmm_prev) {
					tlmm_edges++;
					tlmm_prev = tv;
				}
			}
		}
		tell("adsp: spf: BCLK probe (pin %u / tlmm %u): lpi_edges=%u (last=%u), tlmm_edges=%u (last=%u)\n",
		    pin0, 138u + pin0, lpi_edges, lpi_prev, tlmm_edges, tlmm_prev);
	}
	return true;
fail:
	spf_play_down();
	return false;
}

static void
spf_feeder_thread(__unused void *parameter, __unused wait_result_t result)
{
	uint32_t below = 120;                   /* default -15 dB below Android max (comfortable & safe; override via sound_below=N) */
	uint32_t gain = HAKIOS_GUARD_MAX_GAIN;
	uint32_t chime = 0;
	uint32_t vol_gen = 0, retries = 0, consecutive = 0;
	uint64_t pcm_frames = 0;
	bool pending = false;
	uint64_t last_mon_us = now_us();

	PE_parse_boot_argn("sound_below", &below, sizeof(below));
	PE_parse_boot_argn("sound_gain", &gain, sizeof(gain));
	PE_parse_boot_argn("sound_chime", &chime, sizeof(chime));
	if (below > 720) {
		below = 720;
	}
	/* PCM is queued before the amps start and can outlive a volume change.
	 * Protect every period for the loudest permitted output, even while muted. */
	hakios_guard_configure(true, gain);
	hakios_guard_attenuation(below);

	spf_ring = kalloc_data(SPF_RING_FRAMES * 4u, Z_WAITOK | Z_ZERO);
	if (spf_ring == NULL) {
		spf_play.feeder_runs = false;
		thread_terminate(current_thread());
	}
	spf_ring_head = spf_ring_tail = 0;
	spf_last_sound_us = 0;
	hakios_audio_set_sink("adsp-spf", spf_spk_sink);
	tell("adsp: spf: /dev/hakios-audio sink active (sound_below=%u, amps=%s)\n", below, spf_play.amps_ready ? "ready" : "off");

	/* Prime initial silence periods (respecting any already in flight from PLL probe) */
	{
		uint32_t done0 = __atomic_load_n(&gpr.written, __ATOMIC_ACQUIRE) - spf_play.written0;
		uint32_t flight0 = spf_play.sent - done0;
		while (flight0 < SPF_IN_FLIGHT) {
			int16_t *dst = (int16_t *)(spf_smmu.buffer + 4096u * (spf_play.sent % SPF_PERIODS));
			bzero(dst, SPF_PERIOD_BYTES);
			if (!spf_play_send_period()) {
				break;
			}
			flight0++;
		}
	}

	bool logged_drain = false;
	uint32_t chime_left = chime ? 25u : 0u; /* optional 0.5 s 1 kHz test chime when sound_chime=1 */
	uint32_t chime_phase = 0;
	uint32_t call_tone_pos = 0;
	bool was_call_tone = false;

	while (spf_play.feeder_wanted && glink.up && !glink.given_up) {
		uint32_t done = __atomic_load_n(&gpr.written, __ATOMIC_ACQUIRE) - spf_play.written0;
		uint32_t flight = spf_play.sent - done;

		if (!logged_drain && done > 0) {
			logged_drain = true;
			tell("adsp: spf: DSP actively draining PCM periods (done=%u, sent=%u, bad=%u, status=%#x)\n",
			    done, spf_play.sent, gpr.written_bad, gpr.written_status);
		}

		while (flight < SPF_IN_FLIGHT) {
			int16_t *dst = (int16_t *)(spf_smmu.buffer + 4096u * (spf_play.sent % SPF_PERIODS));
			/* A failed send owns this slot until retry. Do not consume more PCM
			 * or run the guard twice on the same samples. */
			if (pending) {
				if (!spf_play_send_period()) {
					retries++;
					consecutive++;
					break;
				}
				pending = false;
				consecutive = 0;
				flight++;
				continue;
			}
			uint32_t tail = __atomic_load_n(&spf_ring_tail, __ATOMIC_RELAXED);
			uint32_t avail = __atomic_load_n(&spf_ring_head, __ATOMIC_ACQUIRE) - tail;
			uint32_t take = avail < SPF_PERIOD_FRAMES ? avail : SPF_PERIOD_FRAMES;

			if (take > 0) {
				uint32_t index = tail % SPF_RING_FRAMES;
				uint32_t first = SPF_RING_FRAMES - index;
				if (first > take) {
					first = take;
				}
				memcpy(dst, spf_ring + 2 * index, first * 4u);
				if (first < take) {
					memcpy(dst + 2 * first, spf_ring, (take - first) * 4u);
				}
				pcm_frames += take;
				if (take < SPF_PERIOD_FRAMES) {
					bzero(dst + 2 * take, (SPF_PERIOD_FRAMES - take) * 4u);
				}
				chime_left = 0;
			} else if (logged_drain && chime_left > 0) {
				for (uint32_t i = 0; i < SPF_PERIOD_FRAMES; i++) {
					int16_t s = spf_tone_1khz[chime_phase++ % 48u];
					dst[2 * i] = s;
					dst[2 * i + 1] = s;
				}
				__atomic_store_n(&spf_last_sound_us, now_us(), __ATOMIC_RELEASE);
				if (spf_play.amps_on || !spf_play.amps_ready) {
					chime_left--;
				}
			} else {
				bzero(dst, SPF_PERIOD_BYTES);
			}
			__atomic_store_n(&spf_ring_tail, tail + take, __ATOMIC_RELEASE);

			/* Synthesize incoming ringtone or local outgoing ringback when iOS is silent */
			{
				bool rh = spf_voice_rings_here;
				bool rt = !rh && spf_voice_rings_there;
				uint64_t ios_t = __atomic_load_n(&spf_ios_sound_us, __ATOMIC_ACQUIRE);
				uint64_t now_t = now_us();
				bool ios_silent = (ios_t == 0 || now_t < ios_t || (now_t - ios_t) > 300000ull);

				if ((rh || rt) && ios_silent && logged_drain) {
					if (!was_call_tone) {
						call_tone_pos = 0;
						was_call_tone = true;
					}
					if (rh) {
						/* Wait 1.5 s (72000 frames) so iOS can play the user's selected ringtone first;
						 * only synthesize fallback chime (1.0 s ON / 2.0 s OFF) if iOS remains silent. */
						bool emitted = false;
						for (uint32_t i = 0; i < SPF_PERIOD_FRAMES; i++) {
							uint32_t t = call_tone_pos++;
							int16_t s = 0;
							if (t >= 72000u) {
								uint32_t pos = (t - 72000u) % 144000u;
								if (pos < 48000u) {
									uint32_t idx = ((pos / 2400u) & 1u) ? (pos % 48u) : ((pos * 4u / 5u) % 48u);
									s = (int16_t)(spf_tone_1khz[idx] * 2);
									emitted = true;
								}
							}
							dst[2 * i] = s;
							dst[2 * i + 1] = s;
						}
						if (emitted) {
							__atomic_store_n(&spf_last_sound_us, now_t, __ATOMIC_RELEASE);
						}
					} else {
						/* Outgoing local ringback: 425 Hz, 1.0 s ON / 3.5 s OFF */
						for (uint32_t i = 0; i < SPF_PERIOD_FRAMES; i++) {
							uint32_t pos = call_tone_pos++ % 216000u;
							int16_t s = 0;
							if (pos < 48000u) {
								s = spf_tone_1khz[(pos * 17u / 40u) % 48u];
							}
							dst[2 * i] = s;
							dst[2 * i + 1] = s;
						}
						__atomic_store_n(&spf_last_sound_us, now_t, __ATOMIC_RELEASE);
					}
				} else if (!rh && !rt) {
					was_call_tone = false;
				} else if (!ios_silent) {
					was_call_tone = false;
				}
			}
			hakios_guard_process(dst, SPF_PERIOD_FRAMES);
			if (!spf_play_send_period()) {
				pending = true;
				retries++;
				consecutive++;
				break;
			}
			flight++;
		}

		if (consecutive >= 25) {
			tell("adsp: spf: PCM transport stalled, stopping playback\n");
			break;
		}

		/* Manage AW88261 amplifiers on demand (start on non-silent audio, stop after 3 s of silence) */
		if (spf_play.amps_ready) {
			uint64_t sounded = __atomic_load_n(&spf_last_sound_us, __ATOMIC_ACQUIRE);
			uint64_t now = now_us();
			uint32_t d_below = 0, gen = 0;
			bool d_muted = false;
			bool has_vol = hakios_audio_volume(&d_below, &d_muted, &gen);
			uint32_t target = below + (has_vol ? d_below : 0u);
			bool want_on;

			if (sounded > now) {
				sounded = now;
			}
			want_on = !d_muted && sounded != 0 && (now - sounded) < 3000000ull;

			if (target > 720) {
				target = 720;
			}
			if (want_on && !spf_play.amps_on) {
				if (hakios_speaker_start() && hakios_speaker_volume(target, 1)) {
					spf_play.amps_on = true;
					vol_gen = gen;
				} else {
					hakios_speaker_stop();
					tell("adsp: spf: AW88261 start or fade failed (staying off)\n");
					spf_play.amps_ready = false;
				}
			} else if (!want_on && spf_play.amps_on) {
				hakios_speaker_stop();
				spf_play.amps_on = false;
				spf_play.amps_ready = hakios_speaker_healthy();
			} else if (spf_play.amps_on && has_vol && gen != vol_gen) {
				if (!hakios_speaker_volume(target, 0)) {
					hakios_speaker_stop();
					spf_play.amps_on = spf_play.amps_ready = false;
					tell("adsp: spf: AW88261 volume failed (staying off)\n");
				} else {
					vol_gen = gen;
				}
			}
			if (spf_play.amps_on && now - last_mon_us >= 1000000ull) {
				last_mon_us = now;
				if (!hakios_speaker_healthy()) {
					spf_play.amps_on = false;
					spf_play.amps_ready = false;
					hakios_speaker_stop();
				} else {
					hakios_guard_monitor(hakios_speaker_monitor(false));
				}
			}
		}
		sleep_ms(4);
	}

	hakios_audio_set_sink(NULL, NULL);
	spf_play_down();
	hakios_guard_attenuation(HAKIOS_GUARD_SILENT);
	tell("adsp: spf: PCM frames dequeued=%llu sent_periods=%u retries=%u pending=%u bad=%u\n",
	    pcm_frames, spf_play.sent, retries, (unsigned)pending, gpr.written_bad);
	kfree_data(spf_ring, SPF_RING_FRAMES * 4u);
	spf_ring = NULL;
	spf_play.feeder_runs = false;
	thread_terminate(current_thread());
}

#include "adsp_spf_mic.h"
#include "adsp_spf_voice.h"

static void
adsp_spf_start(void)
{
	uint32_t mode = 0;
	thread_t thread;

	if (!spf_up) {
		return;
	}
	PE_parse_boot_argn("sound", &mode, sizeof(mode));
	if (mode == 0) {
		return;
	}
	if (mode <= 3) {
		uint32_t secs = 3, below = 240;

		PE_parse_boot_argn("sound_secs", &secs, sizeof(secs));
		PE_parse_boot_argn("sound_below", &below, sizeof(below));
		if (secs > 10) {
			secs = 10;
		}
		if (!spf_play_up(mode >= 3)) {
			return;
		}
		if (mode >= 3 && spf_play.amps_ready) {
			if (hakios_speaker_start()) {
				hakios_speaker_volume(below, 1);
				spf_play.amps_on = true;
			}
		}
		uint64_t began = now_us();
		uint32_t phase = 0;
		while (now_us() - began < secs * 1000000ull && glink.up && !glink.given_up) {
			uint32_t done = __atomic_load_n(&gpr.written, __ATOMIC_ACQUIRE) - spf_play.written0;
			while (spf_play.sent - done < SPF_IN_FLIGHT) {
				int16_t *dst = (int16_t *)(spf_smmu.buffer + 4096u * (spf_play.sent % SPF_PERIODS));
				for (uint32_t i = 0; i < SPF_PERIOD_FRAMES; i++) {
					int16_t s = spf_tone_1khz[phase++ % 48u];
					dst[2 * i] = s;
					dst[2 * i + 1] = s;
				}
				if (!spf_play_send_period()) {
					break;
				}
			}
			sleep_ms(5);
		}
		tell("adsp: spf: test tone over: sent %u periods, DSP done %u (bad %u, status %#x)\n",
		    spf_play.sent, __atomic_load_n(&gpr.written, __ATOMIC_ACQUIRE) - spf_play.written0,
		    gpr.written_bad, gpr.written_status);
		spf_play_down();
		return;
	}
	/* mode >= 4: live /dev/hakios-audio sink */
	if (!spf_play_up(true)) {
		return;
	}
	spf_play.feeder_wanted = true;
	spf_play.feeder_runs = true;
	if (kernel_thread_start(spf_feeder_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
		adsp_spf_mic_start();
		adsp_spf_voice_start();
	} else {
		spf_play.feeder_wanted = spf_play.feeder_runs = false;
		spf_play_down();
	}
}

static void
adsp_spf_stop(void)
{
	adsp_spf_voice_stop();
	adsp_spf_mic_stop();
	if (spf_play.feeder_runs) {
		spf_play.feeder_wanted = false;
		for (unsigned ms = 0; ms < 2000 && spf_play.feeder_runs; ms++) {
			sleep_ms(1);
		}
	}
	spf_play_down();
}

#endif /* HAKIOS_ADSP_SPF_H */
