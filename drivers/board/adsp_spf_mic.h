/*
 * AudioReach SPF / GPR microphone capture path for SM8735 (Onyx) with WCD9378 SoundWire codec.
 * Included by drivers/board/adsp_spf.h.
 *
 * Brings up the two analog microphones (AMIC1 bottom + AMIC4 top) on the WCD9378 SDCA codec
 * over the VA macro SoundWire master (0x07630000), opens a mainline AudioReach capture graph
 * (CODEC_DMA_SOURCE LPAIF_RXTX TX3 mask 0xc -> PCM_CNV -> RD_SH_MEM_EP), and serves 16-bit
 * 48 kHz mono audio on /dev/hakios-mic for HakiosAudio.driver ("Codec" input).
 *
 * Boot-arg: adsp_mic_ios=2 (on-demand open/close) or adsp_mic_ios=1 (stays running after first open).
 */
#ifndef HAKIOS_ADSP_SPF_MIC_H
#define HAKIOS_ADSP_SPF_MIC_H

#include <sys/conf.h>
#include <sys/uio.h>
#include <miscfs/devfs/devfs.h>

#define MIC_TX_MACRO_PHYS                       0x06ae0000UL
#define MIC_VA_MACRO_PHYS                       0x07660000UL
#define MIC_SWR_PHYS                            0x07630000UL
#define MIC_LPI_PHYS                            0x07760000UL
#define MIC_TLMM_PHYS                           0x0f100000UL
#define PLAY_TLMM_PHYS                          MIC_TLMM_PHYS
#define MIC_RST_GPIO                            150u

#define PRM_CLK_TX_CORE_MCLK                    0x30cu
#define PRM_CLK_VA_CORE_MCLK                    0x307u
#define PRM_CODEC_MCLK_HZ                       19200000u
#define PRM_PARAM_LPASS_CORE_ALT                0x08001a6eu

#define MODULE_ID_RD_SHARED_MEM_EP              0x07001001u
#define MODULE_ID_CODEC_DMA_SOURCE              0x07001024u
#define PARAM_ID_HW_INTF_CFG_CODEC_DMA          0x08001063u

#define SPF_MIC_SRC_PORT                        5u
#define SPF_MIC_SG_BE                           0x00004101u
#define SPF_MIC_SG_FE                           0x00004102u
#define SPF_MIC_CONT_BE                         0x00005101u
#define SPF_MIC_CONT_FE                         0x00005102u
#define SPF_MIC_IID_CODEC_DMA                   0x00006101u
#define SPF_MIC_IID_PCM_CNV                     0x00006102u
#define SPF_MIC_IID_RD_EP                       0x00006103u

#define SPF_MIC_IOVA_OFF                        0x10000u
#define SPF_MIC_PERIOD_FRAMES                   960u
#define SPF_MIC_PERIOD_BYTES                    (SPF_MIC_PERIOD_FRAMES * 4u)    /* 20 ms stereo 16-bit */
#define SPF_MIC_PERIODS                         15u

#define REC_RING_FRAMES                         16384u          /* 341 ms; power of two */
#define REC_RING_KEEP                           1920u           /* 40 ms */
#define REC_RING_MOST                           4800u           /* 100 ms */
#define REC_DEAD_SWING                          2

#define MIC_SWR_ENUM_CFG                        0x500
#define MIC_SWR_FRAME_CTRL0                     0x101c
#define MIC_SWR_MCP_CFG                         0x1048
#define MIC_SWR_SLV_STATUS                      0x1090
#define MIC_SWR_LINK_EE                         0x018
#define MIC_SWR_CMD_FIFO_CFG                    0x314
#define MIC_SWR_V2_IRQ_STATUS                   0x5000
#define MIC_SWR_V2_IRQ_CLEAR                    0x5008
#define MIC_SWR_V2_CMD_STATUS                   0x5050
#define MIC_SWR_V2_CLK_CTRL                     0x5060
#define MIC_SWR_V2_LINK_STATUS                  0x5064

/* Compat helpers expected by sm8735_mic.inc */
static inline void
settle(void)
{
	hakios_barrier();
}

static bool rec_voice;
static uint32_t mic_reset_cfg, mic_reset_io;
static vm_offset_t mic_swr_base, mic_tx_base, mic_va_base;
static uint32_t mic_swr_wid, mic_swr_rid, mic_swr_depth = 8;

static void
mic_upd(vm_offset_t address, uint32_t mask, uint32_t value)
{
	wr(address, (rd(address) & ~mask) | (value & mask));
}

static uint32_t
mic_swr_next(uint32_t *id)
{
	*id = *id < 14 ? *id + 1 : 0;
	return *id;
}

static bool
mic_swr_wait_wr(void)
{
	for (unsigned i = 0; i < 40; i++) {
		if (((rd(mic_swr_base + MIC_SWR_V2_CMD_STATUS) >> 8) & 0x1f) < mic_swr_depth) {
			return true;
		}
		sleep_us(500);
	}
	return false;
}

static bool
mic_swr_drain(void)
{
	for (unsigned i = 0; i < 100; i++) {
		if (((rd(mic_swr_base + MIC_SWR_V2_CMD_STATUS) >> 8) & 0x1f) == 0) {
			return true;
		}
		sleep_us(100);
	}
	return false;
}

static bool
mic_swr_write(uint32_t dev, uint32_t reg, uint32_t value)
{
	if (!mic_swr_wait_wr()) {
		return false;
	}
	wr(mic_swr_base + 0x5020, (reg & 0xffff) | mic_swr_next(&mic_swr_wid) << 16 | dev << 20 | (value & 0xff) << 24);
	sleep_us(150);
	return true;
}

static bool
mic_swr_read(uint32_t dev, uint32_t reg, uint32_t *value)
{
	uint32_t id = mic_swr_next(&mic_swr_rid), word = 0;

	for (unsigned attempt = 0; attempt < 3; attempt++) {
		(void)mic_swr_wait_wr();
		(void)mic_swr_drain();
		sleep_us(250);
		sleep_us(100);
		wr(mic_swr_base + 0x5024, (reg & 0xffff) | id << 16 | dev << 20 | 1u << 24);
		sleep_us(250);
		for (unsigned i = 0; i < 31 && ((rd(mic_swr_base + MIC_SWR_V2_CMD_STATUS) >> 16) & 0x1f) == 0; i++) {
			sleep_us(500);
		}
		if (((rd(mic_swr_base + MIC_SWR_V2_CMD_STATUS) >> 16) & 0x1f) != 0) {
			word = rd(mic_swr_base + 0x5040);
			if (((word >> 8) & 0xf) == id) {
				*value = word & 0xff;
				return true;
			}
		}
		wr(mic_swr_base + 0x308, 1);
		sleep_us(500);
	}
	*value = word & 0xff;
	return false;
}

static void
mic_hw(uint32_t level)
{
	static vm_offset_t va, tx, lpi, tlmm, swr;
	static const unsigned lpi_pins[] = { 0, 1, 2, 14 };
	static bool swr_before;

	if (level == 0) {
		return;
	}
	if (va == 0) {
		va = ml_io_map(MIC_VA_MACRO_PHYS, 0x1000);
		tx = ml_io_map(MIC_TX_MACRO_PHYS, 0x1000);
		mic_va_base = va;
		mic_tx_base = tx;
	}
	/* stage 1: VA + TX macro clocks and SoundWire clock gate */
	mic_upd(va + 0xd0, 0xee, 0xcc);
	mic_upd(va + 0xd4, 0xee, 0xcc);
	mic_upd(va + 0xd8, 0xee, 0xcc);
	mic_upd(va + 0x000, 1, 1);
	mic_upd(va + 0x004, 3, 3);
	mic_upd(va + 0x004, 3, 1);
	mic_upd(va + 0x080, 2, 2);
	mic_upd(va + 0x008, 2, 2);
	mic_upd(va + 0x008, 1, 1);
	sleep_ms(1);
	mic_upd(va + 0x008, 2, 0);
	mic_upd(tx + 0x090, 1, 0);
	mic_upd(tx + 0x000, 1, 1);
	mic_upd(tx + 0x004, 1, 1);
	settle();
	if (level < 2) {
		return;
	}
	/* stage 2: WCD9378 reset (GPIO 150 with SM8735 EGPIO bit 12) + LPI pins + SWR master */
	if (lpi == 0) {
		lpi = ml_io_map(MIC_LPI_PHYS, 0x10000);
		tlmm = ml_io_map(MIC_TLMM_PHYS + 0x1000UL * MIC_RST_GPIO, 0x1000);
		swr = ml_io_map(MIC_SWR_PHYS, 0x8000);
		mic_swr_base = swr;
	}
	wr(tlmm + 4, 0);
	wr(tlmm, (1u << 9) | (3u << 6) | ((rd(tlmm) & (1u << 11)) ? (1u << 12) : 0u));
	sleep_ms(5);
	for (unsigned i = 0; i < 4; i++) {
		wr(lpi + 0x1000UL * lpi_pins[i], (1u << 2) | (1u << 6) | (1u << 11) | (i ? 2u : 0u));
	}
	wr(tlmm + 4, 2);
	sleep_ms(20);
	mic_reset_cfg = rd(tlmm);
	mic_reset_io = rd(tlmm + 4);
	if (swr_before) {
		wr(swr + 0x008, 1);
		sleep_us(200);
		mic_swr_rid = mic_swr_wid = 0;
	}
	swr_before = true;
	mic_upd(swr + MIC_SWR_FRAME_CTRL0, 0xff, (1u << 3) | 7u);
	wr(swr + MIC_SWR_ENUM_CFG, 1);
	mic_upd(swr + MIC_SWR_MCP_CFG, 0x1fu << 17, 0x1fu << 17);
	wr(swr + MIC_SWR_LINK_EE, 1);
	wr(swr + MIC_SWR_V2_CLK_CTRL, 1);
	wr(swr + MIC_SWR_CMD_FIFO_CFG, 7u | (1u << 31));
	wr(swr + 0x004, 1);                     /* COMP_CFG: enable */
	wr(swr + 0x004, 2);
	wr(swr + MIC_SWR_V2_IRQ_CLEAR, 0xffffffffu);
	wr(swr + 0x004, 3);
	for (unsigned i = 0; i < 100 && !(rd(swr + MIC_SWR_V2_LINK_STATUS) & 1); i++) {
		sleep_us(500);
	}
	sleep_ms(50);
	mic_swr_depth = MAX((rd(swr + 0x100) >> 10) & 0x1fu, 1u);
	tell("adsp: mic_hw 2: SWR link %#x slave %#x irq %#x depth %u\n",
	    rd(swr + MIC_SWR_V2_LINK_STATUS), rd(swr + MIC_SWR_SLV_STATUS),
	    rd(swr + MIC_SWR_V2_IRQ_STATUS), mic_swr_depth);
	settle();
}

#include "sm8735_mic.inc"

/* ---- /dev/hakios-mic ring buffer & cdevsw --------------------------------------------------------- */

static uint32_t rec_ios_mode;
static volatile bool rec_ios_stopping, rec_ios_runs;
static volatile uint32_t rec_ios_wants;
static int16_t *rec_ring;
static volatile uint64_t rec_ring_written;
static uint64_t rec_ring_read, rec_ring_skipped, rec_ring_dry;
static bool rec_ring_primed;
static uint32_t rec_ios_opened;
static uint64_t rec_ios_reads, rec_ios_given;
static bool rec_dev_made;

static struct { int32_t low[2], high[2]; uint32_t frames, looks; } rec_level;
static uint32_t rec_channel = 1;        /* 1 = bottom mic (main), 0 = top mic */

static void
rec_level_clear(void)
{
	rec_level.low[0] = rec_level.low[1] = INT16_MAX;
	rec_level.high[0] = rec_level.high[1] = INT16_MIN;
	rec_level.frames = 0;
}

static void
rec_level_look(const int16_t *stereo)
{
	int32_t swing[2];

	for (uint32_t i = 0; i < 2u * SPF_MIC_PERIOD_FRAMES; i++) {
		rec_level.low[i & 1] = MIN(rec_level.low[i & 1], stereo[i]);
		rec_level.high[i & 1] = MAX(rec_level.high[i & 1], stereo[i]);
	}
	rec_level.frames += SPF_MIC_PERIOD_FRAMES;
	if (rec_level.frames < 48000u) {
		return;
	}
	for (unsigned c = 0; c < 2; c++) {
		swing[c] = rec_level.high[c] - rec_level.low[c];
	}
	if (rec_level.looks < 3 || rec_level.looks % 10 == 0) {
		tell("adsp: mic: after %u s: bottom %d..%d%s, top %d..%d%s; iOS gets %s\n",
		    rec_level.looks + 1, rec_level.low[1], rec_level.high[1], swing[1] <= REC_DEAD_SWING ? " (DEAD)" : "",
		    rec_level.low[0], rec_level.high[0], swing[0] <= REC_DEAD_SWING ? " (DEAD)" : "",
		    rec_channel ? "bottom" : "top");
	}
	rec_level.looks++;
	if (swing[rec_channel] <= REC_DEAD_SWING && swing[!rec_channel] > REC_DEAD_SWING) {
		rec_channel = !rec_channel;
		tell("adsp: mic: switching iOS feed to %s mic\n", rec_channel ? "bottom" : "top");
	}
	rec_level_clear();
}

static void
rec_ring_put(const int16_t *stereo)
{
	uint64_t at = rec_ring_written;

	if (rec_ring == NULL) {
		return;
	}
	for (uint32_t i = 0; i < SPF_MIC_PERIOD_FRAMES; i++) {
		rec_ring[(at + i) % REC_RING_FRAMES] = stereo[2u * i + rec_channel];
	}
	__atomic_store_n(&rec_ring_written, at + SPF_MIC_PERIOD_FRAMES, __ATOMIC_RELEASE);
}

static int
rec_dev_read(__unused dev_t dev, struct uio *uio, __unused int ioflag)
{
	uint64_t written = __atomic_load_n(&rec_ring_written, __ATOMIC_ACQUIRE), avail, want;
	int error = 0;

	if (rec_ring == NULL || uio_resid(uio) < 2) {
		return 0;
	}
	rec_ios_reads++;
	want = (uint64_t)uio_resid(uio) / 2;
	avail = written - rec_ring_read;
	if (avail > REC_RING_MOST) {
		rec_ring_skipped += avail - REC_RING_KEEP;
		rec_ring_read = written - REC_RING_KEEP;
		avail = REC_RING_KEEP;
	}
	if (!rec_ring_primed) {
		if (avail < REC_RING_KEEP) {
			return 0;
		}
		rec_ring_primed = true;
	}
	if (avail < want) {
		rec_ring_dry++;
		rec_ring_primed = false;
	}
	while (want > 0 && avail > 0 && error == 0) {
		uint64_t at = rec_ring_read % REC_RING_FRAMES;
		uint64_t n = want < avail ? want : avail;

		if (n > REC_RING_FRAMES - at) {
			n = REC_RING_FRAMES - at;
		}
		error = uiomove((caddr_t)&rec_ring[at], (int)(n * 2), uio);
		rec_ring_read += n;
		rec_ios_given += n;
		want -= n;
		avail -= n;
	}
	return error;
}

static int
rec_dev_open(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *p)
{
	rec_ring_primed = false;
	rec_ring_read = __atomic_load_n(&rec_ring_written, __ATOMIC_ACQUIRE);
	rec_ios_opened++;
	rec_ios_wants = 1;
	return 0;
}

static int
rec_dev_close(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *p)
{
	rec_ios_wants = 0;
	return 0;
}

static const struct cdevsw rec_cdevsw = {
	.d_open = rec_dev_open, .d_close = rec_dev_close, .d_read = rec_dev_read, .d_write = eno_rdwrt,
	.d_ioctl = eno_ioctl, .d_stop = eno_stop, .d_reset = eno_reset, .d_select = eno_select,
	.d_mmap = eno_mmap, .d_strategy = eno_strat, .d_type = 0
};

/* ---- AudioReach SPF capture graph (CODEC_DMA_SOURCE -> PCM_CNV -> RD_SH_MEM_EP) ------------------- */

static bool
spf_mic_prm_clk(uint32_t clk_id, uint32_t rate, bool on)
{
	if (on) {
		uint32_t w[5] = { 1u, clk_id, rate, 1u, 0u };
		return spf_prm_cmd(PRM_CMD_REQUEST_HW_RSC, PARAM_ID_RSC_AUDIO_HW_CLK, w, 5, "mic PRM clk on");
	} else {
		uint32_t w[2] = { 1u, clk_id };
		return spf_prm_cmd(PRM_CMD_RELEASE_HW_RSC, PARAM_ID_RSC_AUDIO_HW_CLK, w, 2, "mic PRM clk off");
	}
}

static bool
spf_mic_smmu_add(vm_offset_t buf)
{
	lck_mtx_lock(&hakios_smmu_lock);
	if (!spf_smmu.active || spf_smmu.passed || spf_smmu.tables == 0) {
		lck_mtx_unlock(&hakios_smmu_lock);
		return false;
	}
	uint64_t *l3 = (uint64_t *)(spf_smmu.tables + 8192);
	for (uint32_t off = 0; off < SPF_PLAY_BYTES; off += 4096u) {
		uint32_t iova = SPF_PLAY_IOVA + SPF_MIC_IOVA_OFF + off;
		l3[(iova >> 12) & 0x1ffu] = (uint64_t)kvtophys(buf + off) | SPF_AUDIO_PTE;
	}
	flush_dcache64((addr64_t)(vm_offset_t)l3, 4096u, FALSE);
	flush_dcache64((addr64_t)buf, SPF_PLAY_BYTES, FALSE);
	hakios_barrier();
	wr(spf_smmu.cb_base + SMMU_CB_TLBIASID, spf_smmu.context);
	wr(spf_smmu.cb_base + SMMU_CB_TLBSYNC, 0);
	hakios_barrier();
	lck_mtx_unlock(&hakios_smmu_lock);
	return true;
}

static bool
spf_mic_graph_open(void)
{
	uint32_t w[224];
	uint32_t n = 0;
	const uint32_t cap = APM_CONTAINER_TYPE_ID_GC;

	/* 1. SUB_GRAPH_CONFIG: BE (TX, AUDIO_RECORD=2) + FE (TX, AUDIO_RECORD=2) */
	uint32_t sg_raw = 4u + 2u * (8u + 3u * 12u);
	uint32_t sg_pad = (sg_raw + 7u) & ~7u;
	w[n++] = GPR_APM_IID; w[n++] = APM_PARAM_ID_SUB_GRAPH_CONFIG; w[n++] = sg_raw; w[n++] = 0;
	w[n++] = 2u;
	w[n++] = SPF_MIC_SG_BE; w[n++] = 3u;
	w[n++] = APM_SUB_GRAPH_PROP_ID_PERF_MODE;   w[n++] = 4u; w[n++] = 1u; /* LOW_LATENCY */
	w[n++] = APM_SUB_GRAPH_PROP_ID_DIRECTION;   w[n++] = 4u; w[n++] = 1u; /* TX */
	w[n++] = APM_SUB_GRAPH_PROP_ID_SCENARIO_ID; w[n++] = 4u; w[n++] = 2u; /* AUDIO_RECORD */
	w[n++] = SPF_MIC_SG_FE; w[n++] = 3u;
	w[n++] = APM_SUB_GRAPH_PROP_ID_PERF_MODE;   w[n++] = 4u; w[n++] = 1u;
	w[n++] = APM_SUB_GRAPH_PROP_ID_DIRECTION;   w[n++] = 4u; w[n++] = 1u; /* TX */
	w[n++] = APM_SUB_GRAPH_PROP_ID_SCENARIO_ID; w[n++] = 4u; w[n++] = 2u;
	if (sg_pad > sg_raw) {
		w[n++] = 0;
	}

	/* 2. CONTAINER_CONFIG: BE (PER_STREAM_PER_DEVICE=2) + FE (STREAM=1) */
	uint32_t cont_obj = 8u + 16u + 4u * 12u;
	uint32_t cont_raw = 4u + 2u * cont_obj;
	uint32_t cont_pad = (cont_raw + 7u) & ~7u;
	w[n++] = GPR_APM_IID; w[n++] = APM_PARAM_ID_CONTAINER_CONFIG; w[n++] = cont_raw; w[n++] = 0;
	w[n++] = 2u;
	w[n++] = SPF_MIC_CONT_BE; w[n++] = 5u;
	w[n++] = APM_CONTAINER_PROP_ID_CAPABILITY_LIST; w[n++] = 8u; w[n++] = 1u; w[n++] = cap;
	w[n++] = APM_CONTAINER_PROP_ID_GRAPH_POS;       w[n++] = 4u; w[n++] = 2u;
	w[n++] = APM_CONTAINER_PROP_ID_STACK_SIZE;      w[n++] = 4u; w[n++] = SPF_CONT_STACK_SIZE;
	w[n++] = APM_CONTAINER_PROP_ID_PROC_DOMAIN;     w[n++] = 4u; w[n++] = 2u;
	w[n++] = APM_CONTAINER_PROP_ID_HEAP_ID;         w[n++] = 4u; w[n++] = APM_CONT_HEAP_DEFAULT;
	w[n++] = SPF_MIC_CONT_FE; w[n++] = 5u;
	w[n++] = APM_CONTAINER_PROP_ID_CAPABILITY_LIST; w[n++] = 8u; w[n++] = 1u; w[n++] = cap;
	w[n++] = APM_CONTAINER_PROP_ID_GRAPH_POS;       w[n++] = 4u; w[n++] = 1u;
	w[n++] = APM_CONTAINER_PROP_ID_STACK_SIZE;      w[n++] = 4u; w[n++] = SPF_CONT_STACK_SIZE;
	w[n++] = APM_CONTAINER_PROP_ID_PROC_DOMAIN;     w[n++] = 4u; w[n++] = 2u;
	w[n++] = APM_CONTAINER_PROP_ID_HEAP_ID;         w[n++] = 4u; w[n++] = APM_CONT_HEAP_DEFAULT;
	if (cont_pad > cont_raw) {
		w[n++] = 0;
	}

	/* 3. MODULE_LIST: BE(CODEC_DMA_SOURCE) + FE(PCM_CNV, RD_SH_MEM_EP) */
	uint32_t ml_raw = 4u + (12u + 8u) + (12u + 16u);
	uint32_t ml_pad = (ml_raw + 7u) & ~7u;
	w[n++] = GPR_APM_IID; w[n++] = APM_PARAM_ID_MODULE_LIST; w[n++] = ml_raw; w[n++] = 0;
	w[n++] = 2u;
	w[n++] = SPF_MIC_SG_BE; w[n++] = SPF_MIC_CONT_BE; w[n++] = 1u;
	w[n++] = MODULE_ID_CODEC_DMA_SOURCE; w[n++] = SPF_MIC_IID_CODEC_DMA;
	w[n++] = SPF_MIC_SG_FE; w[n++] = SPF_MIC_CONT_FE; w[n++] = 2u;
	w[n++] = MODULE_ID_PCM_CNV;          w[n++] = SPF_MIC_IID_PCM_CNV;
	w[n++] = MODULE_ID_RD_SHARED_MEM_EP; w[n++] = SPF_MIC_IID_RD_EP;
	if (ml_pad > ml_raw) {
		w[n++] = 0;
	}

	/* 4. MODULE_PROP */
	uint32_t mp_raw = 4u + 3u * 24u;
	uint32_t mp_pad = (mp_raw + 7u) & ~7u;
	w[n++] = GPR_APM_IID; w[n++] = APM_PARAM_ID_MODULE_PROP; w[n++] = mp_raw; w[n++] = 0;
	w[n++] = 3u;
	w[n++] = SPF_MIC_IID_CODEC_DMA; w[n++] = 1u; w[n++] = APM_MODULE_PROP_ID_PORT_INFO; w[n++] = 8u; w[n++] = 0u; w[n++] = 1u;
	w[n++] = SPF_MIC_IID_PCM_CNV;   w[n++] = 1u; w[n++] = APM_MODULE_PROP_ID_PORT_INFO; w[n++] = 8u; w[n++] = 1u; w[n++] = 1u;
	w[n++] = SPF_MIC_IID_RD_EP;     w[n++] = 1u; w[n++] = APM_MODULE_PROP_ID_PORT_INFO; w[n++] = 8u; w[n++] = 1u; w[n++] = 0u;
	if (mp_pad > mp_raw) {
		w[n++] = 0;
	}

	/* 5. MODULE_CONN: CODEC_DMA(1) -> PCM_CNV(2), PCM_CNV(1) -> RD_EP(2) */
	uint32_t mc_raw = 4u + 2u * 16u;
	uint32_t mc_pad = (mc_raw + 7u) & ~7u;
	w[n++] = GPR_APM_IID; w[n++] = APM_PARAM_ID_MODULE_CONN; w[n++] = mc_raw; w[n++] = 0;
	w[n++] = 2u;
	w[n++] = SPF_MIC_IID_CODEC_DMA; w[n++] = 1u; w[n++] = SPF_MIC_IID_PCM_CNV; w[n++] = 2u;
	w[n++] = SPF_MIC_IID_PCM_CNV;   w[n++] = 1u; w[n++] = SPF_MIC_IID_RD_EP;   w[n++] = 2u;
	if (mc_pad > mc_raw) {
		w[n++] = 0;
	}

	return spf_apm_cmd_port(SPF_MIC_SRC_PORT, APM_CMD_GRAPH_OPEN, "mic: graph open", w, n * 4u);
}

static void
spf_mic_run_once(void)
{
	static vm_offset_t memory;
	uint32_t sg_list[8] = { GPR_APM_IID, APM_PARAM_ID_SUB_GRAPH_LIST, 12u, 0, 2u, SPF_MIC_SG_BE, SPF_MIC_SG_FE, 0 };
	uint32_t handle = 0;
	bool opened = false, started = false;
	bool clk_tx = false, clk_va = false;
	uint64_t dsp_addr = 0;

	/* Vote TX & VA core clocks (LPASS core + audio already voted while spf is up, vote again safely) */
	clk_tx = spf_mic_prm_clk(PRM_CLK_TX_CORE_MCLK, PRM_CODEC_MCLK_HZ, true);
	clk_va = spf_mic_prm_clk(PRM_CLK_VA_CORE_MCLK, PRM_CODEC_MCLK_HZ, true);
	if (!clk_tx || !clk_va) {
		tell("adsp: mic: PRM clocks failed (tx=%d va=%d)\n", clk_tx, clk_va);
		goto down;
	}
	onyx_mic_supplies();
	mic_hw(2);
	if (!onyx_mic_up()) {
		tell("adsp: mic: WCD9378 did not come up\n");
		goto down;
	}
	if (memory == 0 && kmem_alloc(kernel_map, &memory, SPF_PLAY_BYTES,
	    KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		memory = 0;
		goto down;
	}
	if (!spf_mic_smmu_add(memory)) {
		tell("adsp: mic: SMMU add failed\n");
		goto down;
	}
	dsp_addr = spf_smmu.dsp_addr + SPF_MIC_IOVA_OFF;
	{
		uint32_t map[5] = { 3u | (1u << 16), 0, (uint32_t)dsp_addr, (uint32_t)(dsp_addr >> 32), SPF_PLAY_BYTES };

		if (!gpr_ask(SPF_MIC_SRC_PORT, GPR_APM_IID, APM_CMD_SHARED_MEM_MAP_REGIONS, map, sizeof(map), 2000) ||
		    gpr.opcode != APM_CMD_RSP_SHARED_MEM_MAP_REGIONS || gpr.length < 4) {
			tell("adsp: mic: shared memory map failed (op %#x)\n", gpr.opcode);
			goto down;
		}
		handle = gpr.words[0];
	}
	if (!(opened = spf_mic_graph_open())) {
		goto down;
	}
	/* Configure CODEC_DMA_SOURCE (LPAIF_RXTX=1, TX3=4, decimators 2&3 = 0xc) + PCM_CNV (48k 16-bit 2ch) */
	{
		uint32_t cfg[] = {
			/* CODEC_DMA_SOURCE HW_EP_MF_CFG: 48 kHz, 16-bit, 2 ch, fixed point */
			SPF_MIC_IID_CODEC_DMA, PARAM_ID_HW_EP_MF_CFG, 12u, 0,
			48000u, 16u | (2u << 16), 1u, 0,
			/* CODEC_DMA_SOURCE HW_EP_FRAME_SIZE_FACTOR: 1 ms */
			SPF_MIC_IID_CODEC_DMA, PARAM_ID_HW_EP_FRAME_SIZE_FACTOR, 4u, 0,
			1u, 0,
			/* CODEC_DMA_SOURCE HW_INTF_CFG_CODEC_DMA: LPAIF_RXTX=1, TX3=4, mask=0xc */
			SPF_MIC_IID_CODEC_DMA, PARAM_ID_HW_INTF_CFG_CODEC_DMA, 12u, 0,
			1u, 4u, ONYX_MIC_DMA_CHANNELS, 0,
			/* PCM_CNV output format: 48 kHz, 16-bit LSB, Q15, LE, interleaved, 2 ch FL/FR */
			SPF_MIC_IID_PCM_CNV, PARAM_ID_PCM_OUTPUT_FORMAT_CFG, 30u, 0,
			1u, 0x09001000u, 18u, 16u | (1u << 16), 16u | (15u << 16), 1u | (1u << 16), 0u | (2u << 16), 1u | (2u << 8),
		};
		if (!spf_apm_cmd_port(SPF_MIC_SRC_PORT, APM_CMD_SET_CFG, "mic: set cfg", cfg, sizeof(cfg))) {
			goto down;
		}
	}
	if (!spf_apm_cmd_port(SPF_MIC_SRC_PORT, APM_CMD_GRAPH_PREPARE, "mic: prepare", sg_list, sizeof(sg_list)) ||
	    !(started = spf_apm_cmd_port(SPF_MIC_SRC_PORT, APM_CMD_GRAPH_START, "mic: start", sg_list, sizeof(sg_list)))) {
		goto down;
	}
	onyx_mic_unmute();
	tell("adsp: mic: recording live on /dev/hakios-mic (handle %#x)\n", handle);

	uint32_t read0 = __atomic_load_n(&gpr.read, __ATOMIC_ACQUIRE);
	uint32_t asked = 0, copied = 0;
	uint64_t began = now_us();
	rec_level_clear();
	rec_level.looks = 0;

	while (!rec_ios_stopping && glink.up && !glink.given_up && (rec_ios_mode != 2 || rec_ios_wants)) {
		uint32_t done = __atomic_load_n(&gpr.read, __ATOMIC_ACQUIRE) - read0;
		while (asked - done < 4u) {
			uint64_t addr = dsp_addr + 4096u * (asked % SPF_MIC_PERIODS);
			uint32_t buf[8] = { (uint32_t)addr, (uint32_t)(addr >> 32), handle, SPF_MIC_PERIOD_BYTES, 0, 0, 0, 0 };
			gpr_ask(SPF_MIC_SRC_PORT, SPF_MIC_IID_RD_EP, DATA_CMD_RD_SH_MEM_EP_DATA_BUFFER_V2, buf, sizeof(buf), 0);
			asked++;
		}
		sleep_ms(2);
		done = __atomic_load_n(&gpr.read, __ATOMIC_ACQUIRE) - read0;
		while (copied < done) {
			const int16_t *src = (const int16_t *)(memory + 4096u * (copied % SPF_MIC_PERIODS));
			flush_dcache64((addr64_t)(vm_offset_t)src, SPF_MIC_PERIOD_BYTES, FALSE);
			rec_level_look(src);
			rec_ring_put(src);
			copied++;
		}
		if (asked > 4u && done == 0 && now_us() - began > 1500000ull) {
			tell("adsp: mic: no capture buffers returned within 1.5 s\n");
			break;
		}
	}
	tell("adsp: mic: capture stopped (asked=%u done=%u reads=%llu given=%llu)\n",
	    asked, __atomic_load_n(&gpr.read, __ATOMIC_ACQUIRE) - read0, rec_ios_reads, rec_ios_given);

down:
	if (started) {
		(void)spf_apm_cmd_port(SPF_MIC_SRC_PORT, APM_CMD_GRAPH_STOP, "mic: stop", sg_list, sizeof(sg_list));
	}
	if (opened) {
		(void)spf_apm_cmd_port(SPF_MIC_SRC_PORT, APM_CMD_GRAPH_CLOSE, "mic: close", sg_list, sizeof(sg_list));
	}
	if (handle != 0) {
		uint32_t unmap[1] = { handle };
		(void)gpr_ask(SPF_MIC_SRC_PORT, GPR_APM_IID, APM_CMD_SHARED_MEM_UNMAP_REGIONS, unmap, sizeof(unmap), 1000);
	}
	onyx_mic_down();
	if (clk_va) {
		(void)spf_mic_prm_clk(PRM_CLK_VA_CORE_MCLK, 0, false);
	}
	if (clk_tx) {
		(void)spf_mic_prm_clk(PRM_CLK_TX_CORE_MCLK, 0, false);
	}
}

static void
spf_mic_thread(__unused void *parameter, __unused wait_result_t result)
{
	while (!rec_ios_stopping && glink.up && !glink.given_up) {
		if (rec_ios_wants) {
			spf_mic_run_once();
			if (rec_ios_mode == 1) {
				break;
			}
			sleep_ms(50);
		} else {
			sleep_ms(20);
		}
	}
	rec_ios_runs = false;
	thread_terminate(current_thread());
}

static void
adsp_spf_mic_start(void)
{
	thread_t thread;

	rec_ios_mode = 0;
	if (!PE_parse_boot_argn("adsp_mic_ios", &rec_ios_mode, sizeof(rec_ios_mode)) || rec_ios_mode == 0) {
		return;
	}
	if (rec_ring == NULL) {
		rec_ring = kalloc_data(REC_RING_FRAMES * sizeof(int16_t), Z_WAITOK | Z_ZERO);
		if (rec_ring == NULL) {
			return;
		}
	}
	if (!rec_dev_made) {
		int major = cdevsw_add(-1, &rec_cdevsw);
		if (major < 0 || devfs_make_node(makedev(major, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666, "hakios-mic") == NULL) {
			tell("adsp: mic: failed to create /dev/hakios-mic\n");
			return;
		}
		rec_dev_made = true;
		tell("adsp: mic: /dev/hakios-mic ready (adsp_mic_ios=%u, WCD9378 SoundWire)\n", rec_ios_mode);
	}
	rec_ios_stopping = false;
	rec_ios_runs = true;
	if (kernel_thread_start(spf_mic_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	} else {
		rec_ios_runs = false;
	}
}

static void
adsp_spf_mic_stop(void)
{
	if (rec_ios_runs) {
		rec_ios_stopping = true;
		for (unsigned ms = 0; ms < 2000 && rec_ios_runs; ms++) {
			sleep_ms(1);
		}
	}
}

#endif /* HAKIOS_ADSP_SPF_MIC_H */
