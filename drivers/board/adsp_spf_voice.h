/*
 * AudioReach SPF / GPR cellular voice call audio path for SM8735 (Onyx).
 * Included by drivers/board/adsp_spf.h (after adsp_spf_mic.h).
 *
 * Uses the phone's own Fluence_acdb_cal.acdb RX/TX voice graphs (adsp_spf_voice_graphs.h),
 * routes RX to AW88261 over LPAIF_VA SD1 (48 kHz 32-bit 2ch) and TX from WCD9378 over
 * LPAIF_RXTX TX3 (48 kHz 16-bit 2ch, mask 0xc), and binds VCPM (IID 4) to VOICE_VSID.
 */
#ifndef HAKIOS_ADSP_SPF_VOICE_H
#define HAKIOS_ADSP_SPF_VOICE_H

#include "adsp_spf_voice_graphs.h"
#include "adsp_spf_voice_cal.h"

#define SPF_VOICE_RX_PORT       0x2012u
#define SPF_VOICE_TX_PORT       0x2013u
#define SPF_AMDB_IID            3u
#define SPF_VOICE_VCPM_IID      4u
#define SPF_VOICE_VSID          (spf_voice_sim == 1u ? 0x11dc5000u : 0x11c05000u)
#define SPF_PRM_CLK_RX_TX       0x312u
#define APM_CMD_REGISTER_CFG    0x01001008u
#define APM_CMD_DEREGISTER_CFG  0x01001009u
#define AMDB_CMD_REGISTER_MODS  0x0100101eu
#define AMDB_CMD_LOAD_MODS      0x01001020u
#define AMDB_CMD_RSP_LOAD_MODS  0x02001008u

static volatile bool spf_voice_wanted;
static volatile bool spf_voice_active;
static volatile bool spf_voice_speaker;
static volatile unsigned spf_voice_sim;
static volatile bool spf_voice_runs;
static volatile bool spf_voice_stopping;
static bool spf_smecns_registered;

void hakios_adsp_voice_calls(bool rings_here, bool rings_there, unsigned sim);
void
hakios_adsp_voice_calls(bool rings_here, bool rings_there, unsigned sim)
{
	spf_voice_sim = sim > 1u ? 1u : sim;
	spf_voice_rings_here = rings_here;
	spf_voice_rings_there = rings_there;
}

void hakios_adsp_voice(bool on);
void
hakios_adsp_voice(bool on)
{
	bool was = spf_voice_wanted;

	if (on != was) {
		tell("adsp: voice: mpss: a call %s audio\n", on ? "HAS" : "no longer has");
	}
	spf_voice_wanted = on;
	if (!on && was) {
		spf_voice_speaker = false;
	}
}

void hakios_adsp_voice_speaker(bool on);
void
hakios_adsp_voice_speaker(bool on)
{
	tell("adsp: voice: iOS wants the %s\n", on ? "LOUDSPEAKER" : "earpiece");
	spf_voice_speaker = on;
}

static bool
spf_voice_set(uint32_t src_port, uint32_t dest, const uint32_t *params, uint32_t size, const char *what)
{
	uint32_t payload[4 + 64];

	if (size > sizeof(payload) - 16u) {
		return false;
	}
	bzero(payload, sizeof(payload));
	payload[3] = size;
	memcpy(payload + 4, params, size);
	if (!gpr_ask(src_port, dest, APM_CMD_SET_CFG, payload, 16u + size, 2000)) {
		tell("adsp: voice: %s: NO ANSWER\n", what);
		return false;
	}
	if (gpr.opcode != GPR_BASIC_RSP_RESULT || gpr.length < 8) {
		tell("adsp: voice: %s: bad rsp opcode %#x\n", what, gpr.opcode);
		return false;
	}
	tell("adsp: voice: %s: %s (%#x)\n", what, gpr.words[1] == 0 ? "DONE" : "REFUSED", gpr.words[1]);
	return gpr.words[1] == 0;
}

static bool
spf_voice_graph_cmd(uint32_t src_port, uint32_t opcode, const char *what, const void *data, uint32_t size)
{
	return spf_apm_cmd_port(src_port, opcode, what, data, size);
}

static bool
spf_voice_open_parts(uint32_t src_port, const uint32_t *blob, const void *parts_ptr, unsigned count, const char *tag)
{
	const struct { uint32_t subgraph, to, at, words; } *parts = parts_ptr;
	unsigned ok = 0;

	for (unsigned i = 0; i < count; i++) {
		char label[48];
		snprintf(label, sizeof(label), "%s open[%u/%u]", tag, i + 1u, count);
		if (spf_apm_cmd_port(src_port, APM_CMD_GRAPH_OPEN, label, blob + parts[i].at, parts[i].words * 4u)) {
			ok++;
		}
	}
	tell("adsp: voice: %s open: %u/%u parts OK\n", tag, ok, count);
	return ok > 0;
}

static unsigned
spf_voice_send_cfg(uint32_t src_port, const uint32_t *w, uint32_t total, const char *what)
{
	uint32_t at = 0, bad = 0, pieces = 0;
	uint32_t *batch = kalloc_data(1600u, Z_WAITOK);

	if (batch == NULL) {
		return 1;
	}
	uint32_t bw = 0;
	while (at + 4u <= total) {
		uint32_t miid = w[at];
		uint32_t pid = w[at + 1u];
		uint32_t words = 4u + ((w[at + 2u] + 7u) / 8u) * 2u;
		if (at + words > total) {
			words = total - at;
		}
		/* Skip TDM-only params on 0x4023 (instantiated as I2S_SINK),
		 * 96 kHz MFC cfg on 0x432f (we set 48 kHz 32b 2ch), and
		 * removed modules Awinic SmartPA 0x4bb3 + 3ch mixer 0x4baa. */
		bool skip = (miid == 0x4023u && (pid == 0x0800101bu || pid == 0x0800106au || pid == 0x0800113cu)) ||
		    (miid == 0x432fu && pid == 0x08001024u) ||
		    (miid == 0x4bb3u) || (miid == 0x4baau);
		if (!skip) {
			if (bw > 0 && (bw + words) * 4u > 1500u) {
				bad += !spf_voice_graph_cmd(src_port, APM_CMD_SET_CFG, what, batch, bw * 4u);
				pieces++;
				bw = 0;
			}
			if (words * 4u <= 1600u) {
				memcpy(batch + bw, w + at, words * 4u);
				bw += words;
			}
		}
		at += words;
	}
	if (bw > 0) {
		bad += !spf_voice_graph_cmd(src_port, APM_CMD_SET_CFG, what, batch, bw * 4u);
		pieces++;
	}
	kfree_data(batch, 1600u);
	tell("adsp: voice: %s: %u pieces, %u refused\n", what, pieces, bad);
	return bad;
}

static void
spf_voice_session(uint32_t src_port, uint32_t state)
{
	const uint32_t p[] = {
		SPF_VOICE_VCPM_IID, 0x0800116bu, 0x28, 0,
		SPF_VOICE_VSID, 4, 0x08001166u, state, 0x080011b6u, 0,
		0x08001167u, 0, 0x0800116du, 1
	};

	(void)spf_voice_set(src_port, SPF_VOICE_VCPM_IID, p, sizeof(p),
	    state ? "VCPM session (4)" : "VCPM session (0)");
}

static uint32_t
spf_voice_build_sg_list(uint32_t *list, const void *parts_ptr, unsigned count)
{
	const struct { uint32_t subgraph, to, at, words; } *parts = parts_ptr;
	unsigned n = 0;

	bzero(list, 16u * sizeof(uint32_t));
	list[0] = GPR_APM_IID;
	list[1] = APM_PARAM_ID_SUB_GRAPH_LIST;
	for (unsigned i = 0; i < count; i++) {
		if (parts[i].to == 0 && n < 10u) {
			list[5u + n++] = parts[i].subgraph;
		}
	}
	list[4] = n;
	list[2] = 4u + 4u * n;
	return (16u + list[2] + 7u) & ~7u;
}

static unsigned
spf_voice_vcal_reg(uint32_t src_port, uint32_t vcal_handle, uint32_t graph, uint32_t opcode, bool *reg_flags)
{
	unsigned n = (unsigned)(sizeof(adsp_vcal_entries) / sizeof(adsp_vcal_entries[0]));
	unsigned done = 0;

	if (vcal_handle == 0 || sizeof(adsp_vcal_data) > SPF_CMD_OFFSET) {
		return 0;
	}
	for (unsigned i = 0; i < n; i++) {
		const struct spf_vcal_entry *e = &adsp_vcal_entries[i];
		uint32_t p[4];
		bool answered, ok;

		if (e->graph != graph) {
			continue;
		}
		if (opcode == APM_CMD_DEREGISTER_CFG && !reg_flags[i]) {
			continue;
		}
		p[0] = e->offset;
		p[1] = 0u;
		p[2] = vcal_handle;
		p[3] = e->size;
		answered = gpr_ask(src_port, GPR_APM_IID, opcode, p, sizeof(p), 5000) &&
		    gpr.opcode == GPR_BASIC_RSP_RESULT && gpr.length >= 8 && gpr.words[0] == opcode;
		ok = answered && gpr.words[1] == 0;
		tell("adsp: voice: cal: %s %s sg %#x (%#x B): %s (%#x)\n",
		    opcode == APM_CMD_REGISTER_CFG ? "REGISTER" : "deregister", graph ? "TX" : "RX",
		    e->sg, e->size, !answered ? "NO ANSWER" : ok ? "OK" : "REFUSED", answered ? gpr.words[1] : 0u);
		reg_flags[i] = (opcode == APM_CMD_REGISTER_CFG && ok);
		done += ok;
	}
	return done;
}

static void
spf_voice_amdb_reg_smecns(uint32_t src_port)
{
	if (spf_smecns_registered) {
		return;
	}
	static const char fname[] = "smecns_v2_module_fvxiii.so.1";
	static const char tag[] = "capi_smecns_v2";
	const uint16_t fn_len = (uint16_t)sizeof(fname); /* 29 incl NUL */
	const uint16_t tag_len = (uint16_t)sizeof(tag);  /* 15 incl NUL */
	const uint32_t reg_body = 12u + 4u + 16u + ((uint32_t)(fn_len + tag_len) + 3u) & ~3u;
	uint8_t pkt[16u + 128u];
	uint32_t hdr[4] = { 0u, 0u, 0u, 0u };
	uint32_t reg_hdr[3] = { 2u /* APM_PROC_DOMAIN_ID_ADSP */, 1u /* num_modules */, 1u /* V1 */ };
	uint16_t iface[2] = { 2u /* CAPI */, 3u /* CAPI_V3 */ };
	uint32_t capi_info[4] = {
		2u /* AMDB_MODULE_TYPE_GENERIC */,
		0x07001031u /* MODULE_ID_SMECNS_V2 */,
		(uint32_t)fn_len | ((uint32_t)tag_len << 16),
		0u /* error_code */
	};
	uint32_t body_len = 12u + 4u + 16u + (((uint32_t)fn_len + (uint32_t)tag_len + 3u) & ~3u);
	(void)reg_body;

	bzero(pkt, sizeof(pkt));
	hdr[3] = body_len;
	memcpy(pkt + 0, hdr, 16);
	memcpy(pkt + 16, reg_hdr, 12);
	memcpy(pkt + 28, iface, 4);
	memcpy(pkt + 32, capi_info, 16);
	memcpy(pkt + 48, fname, fn_len);
	memcpy(pkt + 48 + fn_len, tag, tag_len);

	if (gpr_ask(src_port, SPF_AMDB_IID, AMDB_CMD_REGISTER_MODS, pkt, 16u + body_len, 5000)) {
		uint32_t st = (gpr.opcode == GPR_BASIC_RSP_RESULT && gpr.length >= 8) ? gpr.words[1] : 0xffffffffu;
		tell("adsp: voice: AMDB register SMECNS (0x7001031): opcode %#x status %#x\n", gpr.opcode, st);
	} else {
		tell("adsp: voice: AMDB register SMECNS (0x7001031): NO ANSWER\n");
	}

	/* Eagerly load via AMDB_CMD_LOAD_MODULES so dlopen runs over FastRPC audio_pd and reports status */
	uint32_t load_pkt[10] = {
		0u, 0u, 0u, 24u,                      /* apm_cmd_header_t (in-band, 24 B) */
		2u /* ADSP */, 0u /* err */, 1u /* n */,
		0x07001031u, 0u, 0u                   /* amdb_load_unload_info_t */
	};
	if (gpr_ask(src_port, SPF_AMDB_IID, AMDB_CMD_LOAD_MODS, load_pkt, sizeof(load_pkt), 10000)) {
		tell("adsp: voice: AMDB load SMECNS: opcode %#x len %u w0=%#x w1=%#x w2=%#x w3=%#x w4=%#x w5=%#x\n",
		    gpr.opcode, gpr.length, gpr.words[0], gpr.words[1], gpr.words[2],
		    gpr.words[3], gpr.words[4], gpr.words[5]);
		if (gpr.opcode == AMDB_CMD_RSP_LOAD_MODS && gpr.words[1] == 0) {
			spf_smecns_registered = true;
		}
	} else {
		tell("adsp: voice: AMDB load SMECNS: NO ANSWER\n");
	}
}

static void
spf_voice_run_call(void)
{
	const uint32_t rx = SPF_VOICE_RX_PORT, tx = SPF_VOICE_TX_PORT;
	uint32_t rx_list[16], tx_list[16];
	uint32_t rx_size = spf_voice_build_sg_list(rx_list, adsp_vrx_graph_parts,
	    (unsigned)(sizeof(adsp_vrx_graph_parts) / sizeof(adsp_vrx_graph_parts[0])));
	uint32_t tx_size = spf_voice_build_sg_list(tx_list, adsp_vtx_graph_parts,
	    (unsigned)(sizeof(adsp_vtx_graph_parts) / sizeof(adsp_vtx_graph_parts[0])));
	bool rx_open = false, tx_open = false, rx_started = false, tx_started = false;
	bool core_voted = false, audio_voted = false;
	bool clk_ibit = false, clk_tx = false, clk_va = false, clk_rxtx = false;
	bool mic_on = false, amps_on = false, shm_mapped = false;
	uint32_t vcal_handle = 0;
	bool vcal_reg[sizeof(adsp_vcal_entries) / sizeof(adsp_vcal_entries[0])] = { false };
	bool on_speaker = spf_voice_speaker;
	uint32_t vol_ear = 0u, vol_spk = 32u;
	uint64_t began = now_us();

	gpr.voice_ev = 0;

	PE_parse_boot_argn("voice_vol", &vol_ear, sizeof(vol_ear));
	PE_parse_boot_argn("voice_spk_vol", &vol_spk, sizeof(vol_spk));
	tell("adsp: voice: CALL AUDIO UP (VSID=%#x, RX %u sg, TX %u sg)\n",
	    SPF_VOICE_VSID, rx_list[4], tx_list[4]);

	/* 1. Pause iOS playback graph so LPAIF_VA SD1 + AW88261 are free for voice RX */
	if (spf_play.feeder_runs) {
		spf_play.feeder_wanted = false;
		for (unsigned ms = 0; ms < 2000 && spf_play.feeder_runs; ms++) {
			sleep_ms(1);
		}
	}
	spf_play_down();

	/* 2. Request LPASS core + audio votes, I2S bit clock (3.072 MHz), LPI I2S pins, and WCD9378 mic */
	core_voted = spf_prm_cmd(PRM_CMD_REQUEST_HW_RSC, PARAM_ID_RSC_HW_CORE, (const uint32_t[1]){ 1 }, 1, "voice: LPASS core");
	audio_voted = spf_prm_cmd(PRM_CMD_REQUEST_HW_RSC, PARAM_ID_RSC_HW_CORE, (const uint32_t[1]){ 2 }, 1, "voice: LPASS audio");
	clk_ibit = spf_prm_cmd(PRM_CMD_REQUEST_HW_RSC, PARAM_ID_RSC_AUDIO_HW_CLK,
	    (const uint32_t[5]){ 1, Q6PRM_LPASS_CLK_ID_QUI_MI2S_IBIT, 3072000u, 4, 0 }, 5, "voice: QUI MI2S IBIT 3.072 MHz");
	{
		const struct hakios_board *b = hakios_board();
		if (b != NULL && b->speaker.lpi_pins) {
			if (spf_play.lpi_base == 0) {
				spf_play.lpi_base = ml_io_map(SPF_LPI_TLMM_PHYS, SPF_LPI_TLMM_SIZE);
			}
			for (unsigned i = 0; i < 4; i++) {
				unsigned pin = b->speaker.sound_pin[i];
				uint32_t cfg = rd(spf_play.lpi_base + 0x1000UL * pin);
				uint32_t want = (cfg & ~0x3ffu) | ((uint32_t)b->speaker.sound_function << 2) | (3u << 6) | (1u << 9);
				wr(spf_play.lpi_base + 0x1000UL * pin + 4, 2u);
				wr(spf_play.lpi_base + 0x1000UL * pin, want);
			}
		}
	}

	/* Map APM shared memory:
	 *  - spf_play.handle (physical addr mode 0): top 4 KB (SPF_CMD_OFFSET) for OOB APM commands
	 *  - vcal_handle (offset mode 4, as HyperOS gprcap3): low 40 KB for VCPM persistent cal */
	if (spf_smmu_on()) {
		uint64_t cmd_addr = spf_smmu.dsp_addr + SPF_CMD_OFFSET;
		uint32_t map_cmd[5] = {
			3u | (1u << 16),
			0u,
			(uint32_t)cmd_addr,
			(uint32_t)(cmd_addr >> 32),
			4096u,
		};
		if (gpr_ask(GPR_SPF_CORE_PORT, GPR_APM_IID, APM_CMD_SHARED_MEM_MAP_REGIONS, map_cmd, sizeof(map_cmd), 2000) &&
		    gpr.opcode == APM_CMD_RSP_SHARED_MEM_MAP_REGIONS && gpr.length >= 4 && gpr.words[0] != 0) {
			spf_play.handle = gpr.words[0];
			spf_play.mapped = true;
			shm_mapped = true;
		} else {
			tell("adsp: voice: APM cmd shared mem map failed (opcode %#x)\n", gpr.opcode);
		}
		if (shm_mapped && sizeof(adsp_vcal_data) <= 0xa000u) {
			uint32_t vcal_bytes = (uint32_t)((sizeof(adsp_vcal_data) + 0xfffu) & ~0xfffu);
			uint32_t map_vcal[5] = {
				3u | (1u << 16),
				4u, /* offset mode for APM_CMD_REGISTER_CFG */
				(uint32_t)spf_smmu.dsp_addr,
				(uint32_t)(spf_smmu.dsp_addr >> 32),
				vcal_bytes,
			};
			memcpy((void *)spf_smmu.buffer, adsp_vcal_data, sizeof(adsp_vcal_data));
			flush_dcache64((addr64_t)spf_smmu.buffer, vcal_bytes, FALSE);
			hakios_barrier();
			if (gpr_ask(rx, GPR_APM_IID, APM_CMD_SHARED_MEM_MAP_REGIONS, map_vcal, sizeof(map_vcal), 2000) &&
			    gpr.opcode == APM_CMD_RSP_SHARED_MEM_MAP_REGIONS && gpr.length >= 4 && gpr.words[0] != 0) {
				vcal_handle = gpr.words[0];
				tell("adsp: voice: cal: %u KB mapped (offset mode, handle %#x)\n", vcal_bytes >> 10, vcal_handle);
			} else {
				tell("adsp: voice: cal: APM offset-mode map failed (opcode %#x)\n", gpr.opcode);
			}
		}
	}

	/* Bring up WCD9378 SoundWire microphone codec (TX/VA MCLKs + supplies + SWR + AMIC1/AMIC4).
	 * Use rec_voice=true (0 dB decimator gain, matching Xiaomi's call path; 0xb000003e VCPM provides DSP call gain). */
	rec_voice = true;
	clk_tx = spf_mic_prm_clk(PRM_CLK_TX_CORE_MCLK, PRM_CODEC_MCLK_HZ, true);
	clk_va = spf_mic_prm_clk(PRM_CLK_VA_CORE_MCLK, PRM_CODEC_MCLK_HZ, true);
	if (clk_tx && clk_va) {
		onyx_mic_supplies();
		mic_hw(2);
		mic_on = onyx_mic_up();
		if (!mic_on) {
			tell("adsp: voice: WCD9378 mic did not come up (RX still continues)\n");
		}
	} else {
		tell("adsp: voice: mic MCLKs failed (tx=%d va=%d)\n", clk_tx, clk_va);
	}

	/* 3. AW88261 amps were already prepared at boot (spf_play.amps_ready) */
	bool amps_ready = spf_play.amps_ready;

	/* 4. Open Voice RX & TX graphs part-by-part via OOB shared memory + register VCPM persistent cal */
	rx_open = spf_voice_open_parts(rx, adsp_vrx_graph_open, adsp_vrx_graph_parts,
	    (unsigned)(sizeof(adsp_vrx_graph_parts) / sizeof(adsp_vrx_graph_parts[0])), "RX");
	if (rx_open) {
		(void)spf_voice_send_cfg(rx, adsp_vrx_graph_cfg, (uint32_t)(sizeof(adsp_vrx_graph_cfg) / 4u), "RX cfg");
		(void)spf_voice_vcal_reg(rx, vcal_handle, 0u, APM_CMD_REGISTER_CFG, vcal_reg);
	}
	spf_voice_amdb_reg_smecns(tx);
	tx_open = spf_voice_open_parts(tx, adsp_vtx_graph_open, adsp_vtx_graph_parts,
	    (unsigned)(sizeof(adsp_vtx_graph_parts) / sizeof(adsp_vtx_graph_parts[0])), "TX");
	if (tx_open) {
		(void)spf_voice_send_cfg(tx, adsp_vtx_graph_cfg, (uint32_t)(sizeof(adsp_vtx_graph_cfg) / 4u), "TX cfg");
		(void)spf_voice_vcal_reg(tx, vcal_handle, 1u, APM_CMD_REGISTER_CFG, vcal_reg);
	}
	if (!rx_open && !tx_open) {
		goto down;
	}

	/* 5. Bind VCPM (IID 4) to VOICE_VSID — directly AND through GPR_APM_IID (with RX MFC 0x432f) */
	{
		const uint32_t p[] = { SPF_VOICE_VCPM_IID, 0x080011bcu, 4, 0, SPF_VOICE_VSID, 0 };
		(void)spf_voice_set(rx, SPF_VOICE_VCPM_IID, p, sizeof(p), "VCPM VSID RX");
	}
	{
		const uint32_t p[] = { SPF_VOICE_VCPM_IID, 0x08001310u, 8, 0, SPF_VOICE_VSID, 3 };
		(void)spf_voice_set(tx, SPF_VOICE_VCPM_IID, p, sizeof(p), "VCPM VSID TX");
	}
	{
		const uint32_t p[] = {
			SPF_VOICE_VCPM_IID, 0x080011bcu, 4u, 0, SPF_VOICE_VSID, 0,
			0x432fu, 0x08001024u, 12u, 0, 48000u, (32u | (2u << 16)), (1u | (2u << 16)), 0
		};
		(void)spf_voice_set(rx, GPR_APM_IID, p, sizeof(p), "VCPM + RX MFC 0x432f (via APM)");
	}
	spf_voice_session(rx, 0);

	/* 6. Configure RX endpoint 0x4023 -> LPAIF_VA idx=0 SD1 (48 kHz 32-bit 2ch) and start RX */
	if (rx_open) {
		const uint32_t intf[] = { 0x4023u, PARAM_ID_I2S_INTF_CFG, 12u, 0, 3u /* LPAIF_VA */, 0u /* idx */, (2u | (1u << 16)) /* sd_line=2, ws_src=1 */, 0 };
		const uint32_t mf[] = { 0x4023u, PARAM_ID_HW_EP_MF_CFG, 12u, 0, 48000u, (32u | (2u << 16)), 1u, 0 };
		const uint32_t fs[] = { 0x4023u, PARAM_ID_HW_EP_FRAME_SIZE_FACTOR, 4u, 0, 1u, 0 };
		(void)spf_voice_set(rx, 0x4023u, intf, sizeof(intf), "RX ep VA=3 idx=0");
		(void)spf_voice_set(rx, 0x4023u, mf, sizeof(mf), "RX ep 48k 32b 2ch");
		(void)spf_voice_set(rx, 0x4023u, fs, sizeof(fs), "RX ep frame_size_factor");
		if (spf_voice_graph_cmd(rx, APM_CMD_GRAPH_PREPARE, "RX prepare", rx_list, rx_size)) {
			rx_started = spf_voice_graph_cmd(rx, APM_CMD_GRAPH_START, "RX start", rx_list, rx_size);
		}
	}

	/* 7. Override TX endpoint (0x43af) to Onyx LPAIF_RXTX TX3 48 kHz 16-bit 1ch (mask 0x8 = decimator 3 ONLY =
	 * bottom mic AMIC1, excluding top mic AMIC4 on decimator 2 which sits right next to the earpiece and caused echo). */
	if (tx_open) {
		const uint32_t mf[] = { 0x43afu, 0x08001017u, 12, 0, 48000u, 0x00010010u, 1, 0 };
		const uint32_t intf[] = { 0x43afu, PARAM_ID_HW_INTF_CFG_CODEC_DMA, 12, 0, 1u /* LPAIF_RXTX */, 4u /* TX3 */, 0x8u, 0 };
		(void)spf_voice_set(tx, 0x43afu, mf, sizeof(mf), "TX ep 48k 16b 1ch");
		(void)spf_voice_set(tx, 0x43afu, intf, sizeof(intf), "TX ep RXTX TX3 bottom mic (0x8)");
		if (spf_voice_graph_cmd(tx, APM_CMD_GRAPH_PREPARE, "TX prepare", tx_list, tx_size)) {
			tx_started = spf_voice_graph_cmd(tx, APM_CMD_GRAPH_START, "TX start", tx_list, tx_size);
		}
	}
	if (mic_on) {
		onyx_mic_unmute();
	}

	/* 8. Request rx_core_tx_clk (0x312) and activate VCPM session (0, 0, 4) */
	clk_rxtx = spf_prm_cmd(PRM_CMD_REQUEST_HW_RSC, PARAM_ID_RSC_AUDIO_HW_CLK,
	    (const uint32_t[5]){ 1, SPF_PRM_CLK_RX_TX, PRM_CODEC_MCLK_HZ, 1, 0 }, 5, "voice: rx_core_tx_clk");
	spf_voice_session(rx, 0);
	spf_voice_session(rx, 0);
	spf_voice_session(rx, 4);

	if (amps_ready && rx_started) {
		if (hakios_speaker_voice_route(on_speaker, on_speaker ? vol_spk : vol_ear)) {
			amps_on = true;
		}
	}
	tell("adsp: voice: CALL AUDIO %s after %llu ms (rx=%d tx=%d amp=%d mic=%d spk=%d)\n",
	    (rx_started || tx_started) ? "ACTIVE" : "FAILED",
	    (now_us() - began) / 1000ull, rx_started, tx_started, amps_on, mic_on, on_speaker);

	/* 9. Hold voice path until call ends */
	while (spf_voice_wanted && !spf_voice_stopping && glink.up && !glink.given_up) {
		if (spf_voice_speaker != on_speaker) {
			on_speaker = spf_voice_speaker;
			if (amps_on) {
				(void)hakios_speaker_voice_route(on_speaker, on_speaker ? vol_spk : vol_ear);
			}
			tell("adsp: voice: route -> %s\n", on_speaker ? "LOUDSPEAKER" : "earpiece");
		}
		sleep_ms(25);
	}

down:
	if (amps_on) {
		hakios_speaker_stop();
	}
	if (tx_started) {
		(void)spf_voice_graph_cmd(tx, APM_CMD_GRAPH_STOP, "TX stop", tx_list, tx_size);
	}
	(void)spf_voice_vcal_reg(tx, vcal_handle, 1u, APM_CMD_DEREGISTER_CFG, vcal_reg);
	if (tx_open) {
		(void)spf_voice_graph_cmd(tx, APM_CMD_GRAPH_CLOSE, "TX close", tx_list, tx_size);
	}
	if (rx_started) {
		(void)spf_voice_graph_cmd(rx, APM_CMD_GRAPH_STOP, "RX stop", rx_list, rx_size);
	}
	(void)spf_voice_vcal_reg(rx, vcal_handle, 0u, APM_CMD_DEREGISTER_CFG, vcal_reg);
	if (rx_open) {
		(void)spf_voice_graph_cmd(rx, APM_CMD_GRAPH_CLOSE, "RX close", rx_list, rx_size);
	}
	if (mic_on) {
		onyx_mic_down();
	}
	rec_voice = false;
	if (clk_va) {
		(void)spf_mic_prm_clk(PRM_CLK_VA_CORE_MCLK, 0, false);
	}
	if (clk_tx) {
		(void)spf_mic_prm_clk(PRM_CLK_TX_CORE_MCLK, 0, false);
	}
	if (vcal_handle != 0) {
		(void)gpr_ask(rx, GPR_APM_IID, APM_CMD_SHARED_MEM_UNMAP_REGIONS,
		    &vcal_handle, sizeof(vcal_handle), 2000);
		vcal_handle = 0;
	}
	if (shm_mapped) {
		(void)gpr_ask(GPR_SPF_CORE_PORT, GPR_APM_IID, APM_CMD_SHARED_MEM_UNMAP_REGIONS,
		    &spf_play.handle, sizeof(spf_play.handle), 2000);
		spf_play.mapped = false;
		spf_play.handle = 0;
		spf_smmu_off();
	}
	if (clk_rxtx) {
		(void)spf_prm_cmd(PRM_CMD_RELEASE_HW_RSC, PARAM_ID_RSC_AUDIO_HW_CLK,
		    (const uint32_t[2]){ 1, SPF_PRM_CLK_RX_TX }, 2, "voice: release rx_core_tx_clk");
	}
	if (clk_ibit) {
		(void)spf_prm_cmd(PRM_CMD_RELEASE_HW_RSC, PARAM_ID_RSC_AUDIO_HW_CLK,
		    (const uint32_t[2]){ 1, Q6PRM_LPASS_CLK_ID_QUI_MI2S_IBIT }, 2, "voice: release IBIT");
	}
	if (audio_voted) {
		(void)spf_prm_cmd(PRM_CMD_RELEASE_HW_RSC, PARAM_ID_RSC_HW_CORE, (const uint32_t[1]){ 2 }, 1, "voice: release LPASS audio");
	}
	if (core_voted) {
		(void)spf_prm_cmd(PRM_CMD_RELEASE_HW_RSC, PARAM_ID_RSC_HW_CORE, (const uint32_t[1]){ 1 }, 1, "voice: release LPASS core");
	}
	tell("adsp: voice: call audio down (%llu ms)\n", (now_us() - began) / 1000ull);

	/* 10. Restore normal iOS speaker playback path */
	if (!spf_voice_stopping && glink.up && !glink.given_up) {
		thread_t thread;
		if (spf_play_up(true)) {
			spf_play.feeder_wanted = true;
			spf_play.feeder_runs = true;
			if (kernel_thread_start(spf_feeder_thread, NULL, &thread) == KERN_SUCCESS) {
				thread_deallocate(thread);
			} else {
				spf_play.feeder_wanted = spf_play.feeder_runs = false;
				spf_play_down();
			}
		}
	}
}

static void
spf_voice_thread(__unused void *parameter, __unused wait_result_t result)
{
	tell("adsp: voice: READY (Onyx Fluence VRX/VTX + VCPM + WCD9378 + AW88261)\n");
	while (!spf_voice_stopping && glink.up && !glink.given_up) {
		if (!spf_voice_wanted) {
			sleep_ms(25);
			continue;
		}
		spf_voice_active = true;
		spf_voice_run_call();
		spf_voice_active = false;
		while (spf_voice_wanted && !spf_voice_stopping) {
			sleep_ms(50);
		}
	}
	spf_voice_runs = false;
	thread_terminate(current_thread());
}

static void
adsp_spf_voice_start(void)
{
	thread_t thread;
	uint32_t on = 1;

	PE_parse_boot_argn("voice_audio", &on, sizeof(on));
	if (on == 0) {
		return;
	}
	spf_voice_stopping = false;
	spf_voice_runs = true;
	if (kernel_thread_start(spf_voice_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	} else {
		spf_voice_runs = false;
	}
}

static void
adsp_spf_voice_stop(void)
{
	if (spf_voice_runs) {
		spf_voice_stopping = true;
		for (unsigned ms = 0; ms < 3000 && spf_voice_runs; ms++) {
			sleep_ms(1);
		}
	}
}

#endif /* HAKIOS_ADSP_SPF_VOICE_H */
