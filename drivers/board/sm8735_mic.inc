/*
 * POCO F7 (onyx, SM8735): the microphones, for a recording and for a call (included by sm8850_dsp.c).
 *
 * The two microphones are analog, on a WCD9378 codec, whose transmit side is a SoundWire device on the VA macro's master
 * (0x7630000):
 *   bottom (the main one): AMIC1 -> ADC1 -> codec port 1 -> master port 2, channel 1 -> SWR_MIC0 -> decimator 3
 *   top:                   AMIC4 -> ADC3 -> codec port 3 -> master port 4, channel 1 -> SWR_MIC8 -> decimator 2
 * and from the decimators out through CODEC_DMA-LPAIF_RXTX-TX-3, channels 2 and 3 (mask 0xc).
 *
 * The codec's sequence and register numbers: Linux's wcd9378 driver as posted (sound/soc/codecs/wcd9378.c) and the
 * phone's own tree; which microphone goes where: the phone's mixer_paths. It is an SDCA codec: its registers are 32 bits
 * wide, reached through two page registers, and each microphone is a function of its own with a power state, which the
 * codec's own sequencer brings up. It has to be freshly reset, and the bus's clock must run on once it is set up: so
 * every recording does all of this again, from the reset on.
 */
extern const char *hakios_rpmh_supply_on(const char *name, uint32_t millivolts);        /* ddr.c */
extern const char *hakios_rpmh_boost_on(const char *name, uint32_t millivolts);

#define ONYX_MIC_DMA_CHANNELS   0xcu            /* decimators 2 and 3 */

#define CDC_FUNCTION_MIC(n)     (0x41000000u + 0x400000u * (n))  /* SmartMIC 0 (ADC1), 1 (ADC2), 2 (ADC3) */
#define CDC_MIC_ACT             0x80008u        /* the function's reset and activation */
#define CDC_MIC_STATUS          0x80000u
#define CDC_MIC_BIAS            0x00098u
#define CDC_MIC_USAGE           0x000a0u
#define CDC_MIC_REQUESTED       0x00108u        /* the power state asked for: 0 on, 3 off */
#define CDC_MIC_ACTUAL          0x80100u        /* ... and the one it is in */
/*
 * The microphone's mode goes with the rate of its PORT: normal and high fidelity want 9.6 MHz, low power 4.8 MHz, and with
 * the wrong one the codec's sequencer does not power up. (12-22) That is not the bus's clock, as was thought here: the
 * phone's own settings have both microphones in low power (TX0 / TX2 MODE = ADC_LP), and its bus driver adds the ports'
 * rates up, so two of 4.8 MHz run on the 9.6 MHz bus, a sample every fourth slot -- the ports as they are set up below,
 * for which only normal and high fidelity had been asked. Those need a sample every second slot.
 */
#define CDC_USAGE_NORMAL        3u
#define CDC_USAGE_HIFI          1u
#define CDC_USAGE_LOW_POWER     5u
#define CDC_BIAS_2V75           5u
#define CDC_BIAS_1V8            3u
#define CDC_STATUS_STICKY       0x7fu           /* a function's status bits that a write clears: all but "busy" */

static uint32_t onyx_cdc_device;                /* the codec's number on the bus, once it has been found */
static uint32_t onyx_cdc_page[2];               /* what its page registers hold: ~0 not known */
static unsigned onyx_cdc_failed;
static unsigned onyx_cdc_lost;                  /* settings that did not read back as written, even the second time */
static uint32_t onyx_cdc_lost_at[4];            /* ... the first of them: register << 8 | what it read */
static bool onyx_mic_on;
static uint32_t onyx_mic_interval = 3;          /* the ports' sample interval less one: 3 is 4.8 MHz, 1 is 9.6 MHz */
static const char *onyx_rail_problem[2] = { "not asked", "not asked" };

static bool
onyx_cdc_at(uint32_t reg)
{
	const uint32_t page[2] = { (reg >> 23) & 0xff, (reg >> 15) & 0xff };

	for (unsigned i = 0; i < 2; i++) {
		if (onyx_cdc_page[i] != page[i]) {
			if (!mic_swr_write(onyx_cdc_device, 0x48 + i, page[i])) {
				onyx_cdc_page[i] = ~0u;
				return false;
			}
			onyx_cdc_page[i] = page[i];
		}
	}
	return true;
}

static void
onyx_cdc_write(uint32_t reg, uint32_t value)
{
	if (!onyx_cdc_at(reg) || !mic_swr_write(onyx_cdc_device, (reg & 0x7fff) | 0x8000, value)) {
		onyx_cdc_failed++;
	}
}

static uint32_t
onyx_cdc_read(uint32_t reg)
{
	uint32_t value = 0;

	if (!onyx_cdc_at(reg) || !mic_swr_read(onyx_cdc_device, (reg & 0x7fff) | 0x8000, &value)) {
		onyx_cdc_failed++;
		return 0;
	}
	return value & 0xff;
}

static void
onyx_cdc_upd(uint32_t reg, uint32_t mask, uint32_t value)
{
	uint32_t old = onyx_cdc_read(reg), now = old;

	for (unsigned tries = 0; tries < 2 && (now & mask) != (value & mask); tries++) {
		onyx_cdc_write(reg, (old & ~mask) | (value & mask));
		now = onyx_cdc_read(reg);
	}
	if ((now & mask) != (value & mask)) {
		if (onyx_cdc_lost < sizeof(onyx_cdc_lost_at) / sizeof(onyx_cdc_lost_at[0])) {
			onyx_cdc_lost_at[onyx_cdc_lost] = (reg & 0xffffff) << 8 | now;
		}
		onyx_cdc_lost++;
	}
}

/* the bus's interrupt bits since the last call, and cleared (bit 19: a command that no device took) */
static uint32_t
onyx_mic_irq(void)
{
	uint32_t irq;

	(void)mic_swr_drain();
	sleep_us(250);
	irq = rd(mic_swr_base + MIC_SWR_V2_IRQ_STATUS);
	wr(mic_swr_base + MIC_SWR_V2_IRQ_CLEAR, irq);
	return irq;
}

/* the codec's two supplies as the tree has them (cdc-vdd-io 1.2 V, cdc-vdd-rxtx and -buck 1.8 V); asked once, kept on */
static void
onyx_mic_supplies(void)
{
	static const struct { const char *name; uint32_t millivolts; } rails[2] = { { "ldob5", 1200 }, { "ldob7", 1800 } };
	static bool asked;

	if (asked) {
		return;
	}
	asked = true;
	for (unsigned i = 0; i < 2; i++) {
		const char *problem = hakios_rpmh_supply_on(rails[i].name, rails[i].millivolts);

		onyx_rail_problem[i] = problem ? problem : "on";
		tell("adsp: mic: supply %s %u mV: %s\n", rails[i].name, rails[i].millivolts, problem ? problem : "on");
	}
	sleep_ms(2);
}

/* the codec's number on the bus: the master's enumerator keeps each device's 48-bit ID (makers 0x0217, part 0x0110) */
static bool
onyx_cdc_find(void)
{
	char line[300];
	int at = 0;

	line[0] = 0;
	for (unsigned tries = 0; tries < 50; tries++) {
		uint32_t status = rd(mic_swr_base + MIC_SWR_SLV_STATUS);

		at = 0;
		for (uint32_t n = 1; n <= 11; n++) {
			uint32_t id1 = rd(mic_swr_base + 0x530 + 8 * n), id2 = rd(mic_swr_base + 0x534 + 8 * n);

			if (id1 == 0 && id2 == 0) {
				continue;
			}
			if (at < (int)sizeof(line) - 40) {
				at += snprintf(line + at, sizeof(line) - (size_t)at, " %u:%x/%x", n, id1, id2);
			}
			if (id1 >> 8 == 0x011702 && (id2 & 0xff) == 0x10 && ((status >> (2 * n)) & 3) != 0) {
				onyx_cdc_device = n;
				tell("adsp: mic: the WCD9378 is device %u on its bus (ID %x/%x, status %#x)\n", n, id1, id2, status);
				return true;
			}
		}
		sleep_ms(2);
	}
	tell("adsp: mic: NO WCD9378 ON ITS BUS (devices:%s; slave status %#x, link %#x, irq %#x)\n", at ? line : " none",
	    rd(mic_swr_base + MIC_SWR_SLV_STATUS), rd(mic_swr_base + MIC_SWR_V2_LINK_STATUS),
	    rd(mic_swr_base + MIC_SWR_V2_IRQ_STATUS));
	tell("adsp: mic: ... its reset pin %#x/%#x (%s, level %u); supplies: 1.2 V %s, 1.8 V %s\n", mic_reset_cfg, mic_reset_io,
	    mic_reset_cfg & 1u << 11 ? (mic_reset_cfg & 1u << 12 ? "ours" : "THE ISLAND'S") : "not shared", mic_reset_io & 1,
	    onyx_rail_problem[0], onyx_rail_problem[1]);
	return false;
}

/* one SDCA function reset and activated, its status bits cleared */
static void
onyx_cdc_activate(uint32_t act, uint32_t status, uint32_t ms)
{
	onyx_cdc_write(act, 0);
	onyx_cdc_write(act, 1);
	sleep_ms(ms);
	onyx_cdc_write(status, CDC_STATUS_STICKY);
}

/* the codec's analog block and its functions, from reset */
static void
onyx_cdc_init(void)
{
	static const struct { uint32_t reg; uint8_t mask, value; } first[] = {
		{ 0x40180029, 0xf0, 0xb0 },
	}, then[] = {
		{ 0x40180417, 0x01, 0x01 },
		{ 0x4018007b, 0x80, 0x80 },
		{ 0x40180465, 0x18, 0x10 }, { 0x40180466, 0x18, 0x10 },
		{ 0x4018006c, 0x07, 0x01 }, { 0x4018006f, 0x07, 0x01 }, { 0x40180072, 0x07, 0x01 },
		{ 0x40180133, 0x0f, 0x04 }, { 0x40180136, 0x0f, 0x04 }, { 0x40180132, 0xf0, 0x50 },
		{ 0x40180510, 0x07, 0x05 }, { 0x40180519, 0x07, 0x05 }, { 0x4018051b, 0x07, 0x06 },
		{ 0x40180165, 0x08, 0x08 },
		/* which bias feeds which microphone function: 1, 2, 3 */
		{ 0x401805b0, 0x03, 0x01 }, { 0x401805b1, 0x03, 0x02 }, { 0x401805b2, 0x03, 0x03 },
		{ 0x40180501, 0x0f, 0x00 },     /* the usage profile: the one with ADC1 from AMIC1 and ADC3 from AMIC4 */
	};

	onyx_cdc_upd(0x40180058, 0x03, onyx_cdc_read(0x401804c0) == 0 ? 3 : 1);
	onyx_cdc_upd(0x40180103, 0x0e, 0x0e);
	onyx_cdc_upd(0x40180103, 0x80, 0x80);
	sleep_ms(1);
	onyx_cdc_upd(0x40180103, 0x40, 0x40);
	sleep_ms(1);
	for (unsigned i = 0; i < sizeof(first) / sizeof(first[0]); i++) {
		onyx_cdc_upd(first[i].reg, first[i].mask, first[i].value);
	}
	onyx_cdc_upd(0x40180001, 0x80, 0x80);
	onyx_cdc_upd(0x40180001, 0x40, 0x40);
	sleep_ms(10);
	onyx_cdc_upd(0x40180001, 0x40, 0x00);
	for (unsigned i = 0; i < sizeof(then) / sizeof(then[0]); i++) {
		onyx_cdc_upd(then[i].reg, then[i].mask, then[i].value);
	}
	/* (the vendor's and Linux's class load brings all of them up, the ones unused here too) */
	onyx_cdc_activate(0x40880008, 0x40880000, 20);
	onyx_cdc_activate(0x40c80008, 0x40c80000, 30);
	onyx_cdc_write(0x40c00008, 2);
	for (uint32_t n = 0; n < 3; n++) {
		onyx_cdc_activate(CDC_FUNCTION_MIC(n) + CDC_MIC_ACT, CDC_FUNCTION_MIC(n) + CDC_MIC_STATUS, 5);
	}
}

/*
 * One bank's ports: 1-bit words, a sample every fourth (4.8 MHz on the 9.6 MHz bus) or second slot. Offsets and lanes from
 * the tree (qcom,swr-tx-port-params) at this bus rate: port 1 {1, lane 0}, port 3 {0, lane 1}.
 */
static void
onyx_mic_ports(uint32_t bank, bool on)
{
	static const struct { uint32_t slave, master, offset, lane; } ports[2] = { { 1, 2, 1, 0 }, { 3, 4, 0, 1 } };
	const uint32_t mb = 0x40 * bank, sb = 0x10 * bank;

	for (unsigned i = 0; i < 2; i++) {
		const uint32_t m = 0x1024 + 0x100 * ports[i].master, s = 0x100 * ports[i].slave;

		wr(mic_swr_base + m + 0x08, 0);                         /* word length 1 bit (not banked) */
		wr(mic_swr_base + m + mb + 0x18, 0);
		wr(mic_swr_base + m + mb + 0x04, ports[i].lane);
		wr(mic_swr_base + m + mb + 0x10, 0xf0);
		wr(mic_swr_base + m + mb, onyx_mic_interval | ports[i].offset << 8 | (on ? 1u << 24 : 0));
		onyx_cdc_failed += !mic_swr_write(onyx_cdc_device, s + 0x22 + sb, onyx_mic_interval);
		onyx_cdc_failed += !mic_swr_write(onyx_cdc_device, s + 0x23 + sb, 0);
		onyx_cdc_failed += !mic_swr_write(onyx_cdc_device, s + 0x24 + sb, ports[i].offset);
		onyx_cdc_failed += !mic_swr_write(onyx_cdc_device, s + 0x25 + sb, 0);
		onyx_cdc_failed += !mic_swr_write(onyx_cdc_device, s + 0x28 + sb, ports[i].lane);
		onyx_cdc_failed += !mic_swr_write(onyx_cdc_device, s + 0x20 + sb, on ? 1 : 0);
	}
	settle();
}

/* the ports on (or off) in the bank not in use, the bus switched to it, then the other bank the same */
static bool
onyx_mic_stream(bool on)
{
	uint32_t bank = rd(mic_swr_base + 0x104c) & 1, now = bank;

	onyx_mic_ports(!bank, on);
	(void)mic_swr_drain();
	sleep_us(250);
	/* a broadcast to every device's frame control of the next bank: 50 rows, 16 columns */
	wr(mic_swr_base + 0x5020, (0x60u + 0x10 * !bank) | 0xfu << 16 | 15u << 20 | 0x0fu << 24);
	for (unsigned i = 0; i < 100 && (now = rd(mic_swr_base + 0x104c) & 1) == bank; i++) {
		sleep_ms(1);
	}
	sleep_ms(2);
	if (now == bank) {
		tell("adsp: mic: the bus DID NOT SWITCH its bank (%u; irq %#x)\n", bank, rd(mic_swr_base + MIC_SWR_V2_IRQ_STATUS));
		return false;
	}
	onyx_mic_ports(bank, on);
	return true;
}

/* decimator n from SoundWire microphone `mic', 48 kHz, `volume' in dB: set up and running, muted */
static void
onyx_mic_decimator(uint32_t n, uint32_t mic, uint32_t volume)
{
	const vm_offset_t dec = mic_tx_base + 0x400 + 0x80 * n;

	wr(mic_tx_base + 0x104 + 8 * n, 1);
	mic_upd(mic_tx_base + 0x100 + 8 * n, 0x0f, mic + 1);
	mic_upd(dec + 0x00, 0x1f, 0x14);                        /* muted, 48 kHz */
	mic_upd(dec + 0x04, 0x86, 0x00);
	mic_upd(dec + 0x00, 0x20, 0x20);                        /* its clock */
	mic_upd(dec + 0x18, 0x01, 0x00);
	sleep_ms(1);
	mic_upd(dec + 0x04, 0x60, 0x40);                        /* the high-pass settles fast first */
	mic_upd(dec + 0x18, 0x03, 0x02);
	mic_upd(dec + 0x18, 0x03, 0x01);
	sleep_ms(6);
	wr(dec + 0x0c, volume & 0xff);
	settle();
}

/* the two microphones off; the codec held in reset until the next recording */
static void
onyx_mic_down(void)
{
	static vm_offset_t reset;

	if (!onyx_mic_on) {
		return;
	}
	onyx_mic_on = false;
	for (uint32_t n = 2; n <= 3; n++) {
		const vm_offset_t dec = mic_tx_base + 0x400 + 0x80 * n;

		mic_upd(dec, 0x10, 0x10);
		mic_upd(dec, 0x20, 0x00);
		mic_upd(dec, 0x40, 0x40);
		mic_upd(dec, 0x40, 0x00);
	}
	for (uint32_t n = 0; n <= 2; n += 2) {
		onyx_cdc_write(CDC_FUNCTION_MIC(n) + CDC_MIC_USAGE, 0);
		onyx_cdc_write(CDC_FUNCTION_MIC(n) + CDC_MIC_REQUESTED, 3);
		onyx_cdc_write(CDC_FUNCTION_MIC(n) + CDC_MIC_BIAS, 0);
	}
	(void)onyx_mic_stream(false);
	if (reset == 0) {
		reset = ml_io_map(PLAY_TLMM_PHYS + 0x1000UL * 150, 0x1000);
	}
	wr(reset + 4, 0);
	settle();
	tell("adsp: mic: the microphones are off\n");
}

/* microphone functions 0 and 2 asked on, in one mode (their high-pass filters held while they start) */
static void
onyx_cdc_ask(uint32_t usage)
{
	onyx_cdc_upd(0x4018000f, 0x40, 0x40);
	onyx_cdc_upd(0x40180011, 0x40, 0x40);
	for (uint32_t n = 0; n <= 2; n += 2) {
		onyx_cdc_write(CDC_FUNCTION_MIC(n) + CDC_MIC_USAGE, usage);
		onyx_cdc_write(CDC_FUNCTION_MIC(n) + CDC_MIC_REQUESTED, 0);
	}
	sleep_ms(1);
}

/* ... and whether they are: true with both */
static bool
onyx_cdc_both_on(uint32_t state[2])
{
	onyx_cdc_upd(0x4018000f, 0x40, 0x00);
	onyx_cdc_upd(0x40180011, 0x40, 0x00);
	for (unsigned i = 0; i < 20; i++) {
		state[0] = onyx_cdc_read(CDC_FUNCTION_MIC(0) + CDC_MIC_ACTUAL);
		state[1] = onyx_cdc_read(CDC_FUNCTION_MIC(2) + CDC_MIC_ACTUAL);
		if (state[0] == 0 && state[1] == 0) {
			return true;
		}
		sleep_ms(1);
	}
	return false;
}

/*
 * One attempt, from the codec's reset (mic_hw(2) has done the macros, the pins, the reset and the bus's master) to the two
 * microphone functions asked on: in `usage', with the microphones' bias `bias'. Their states are left in `state' (0: on).
 * What the codec says at each stage goes to the report.
 */
static bool
onyx_mic_attempt(unsigned number, uint32_t usage, uint32_t bias, bool ports_first, uint32_t gain, uint32_t level,
    uint32_t state[2])
{
	state[0] = state[1] = 0xee;
	if (!onyx_cdc_find()) {
		return false;
	}
	onyx_cdc_page[0] = onyx_cdc_page[1] = ~0u;
	onyx_cdc_failed = onyx_cdc_lost = 0;
	onyx_mic_on = true;
	(void)onyx_mic_irq();

	/* the bus: both banks of 50 x 16; the device told its clock: 19.2 MHz halved */
	wr(mic_swr_base + 0x101c, 0x0005000f);
	wr(mic_swr_base + 0x105c, 0x0005000f);
	{
		/*
		 * (12-22) The last is the bus's "commit" (SDW_SCP_COMMIT, 0x4c). It was written to 0x44, SDW_SCP_CTRL, where 2 is
		 * "the clock stops now" (the vendor's bus driver writes it when it suspends): the codec's sequencers do not come
		 * back from a clock stop without a reset, and every microphone stayed in power state 3.
		 */
		static const struct { uint8_t reg, value; } clock[] = {
			{ 0x4d, 1 }, { 0x62, 2 }, { 0x72, 2 }, { 0xe0, 1 }, { 0xf0, 1 }, { 0x4c, 2 },
		};

		for (unsigned i = 0; i < sizeof(clock) / sizeof(clock[0]); i++) {
			onyx_cdc_failed += !mic_swr_write(onyx_cdc_device, clock[i].reg, clock[i].value);
		}
	}
	sleep_ms(1);
	{
		/* (registers whose values after a reset are known: do reads and the paging reach the codec, and the right register?) */
		uint32_t after[4] = { onyx_cdc_read(0x4018000e), onyx_cdc_read(0x40180103), onyx_cdc_read(0x40180029),
			onyx_cdc_read(CDC_FUNCTION_MIC(0) + CDC_MIC_REQUESTED) };

		tell("adsp: mic: try %u: after its reset the codec reads %x %x %x %x (it should: 20 16 55 3); %u failed, irq %#x\n", number,
		    after[0], after[1], after[2], after[3], onyx_cdc_failed, onyx_mic_irq());
		if (onyx_cdc_failed != 0) {
			return false;
		}
	}
	onyx_cdc_init();
	tell("adsp: mic: set up: bias %x sleep %x fuse %x, functions %x %x; %u settings lost (%x %x %x %x), irq %#x\n",
	    onyx_cdc_read(0x40180001), onyx_cdc_read(0x40180103), onyx_cdc_read(0x401804c0),
	    onyx_cdc_read(CDC_FUNCTION_MIC(0) + CDC_MIC_STATUS), onyx_cdc_read(CDC_FUNCTION_MIC(2) + CDC_MIC_STATUS), onyx_cdc_lost,
	    onyx_cdc_lost > 0 ? onyx_cdc_lost_at[0] : 0, onyx_cdc_lost > 1 ? onyx_cdc_lost_at[1] : 0,
	    onyx_cdc_lost > 2 ? onyx_cdc_lost_at[2] : 0, onyx_cdc_lost > 3 ? onyx_cdc_lost_at[3] : 0, onyx_mic_irq());

	/* (the VA macro's frame counter, which makes the 48 kHz both macros count by, runs since mic_hw(1)); the decimators */
	mic_upd(mic_tx_base + 0x42c, 0x3f, 0x0a);

	/* ADC1 from AMIC1, ADC3 from AMIC4, their gains and biases */
	onyx_cdc_upd(0x4018012e, 0x07, 1);
	onyx_cdc_upd(0x4018012f, 0x07, 3);
	onyx_cdc_upd(0x4018000e, 0x1f, gain);
	onyx_cdc_upd(0x40180010, 0x1f, gain);
	onyx_cdc_write(CDC_FUNCTION_MIC(0) + CDC_MIC_BIAS, bias);
	onyx_cdc_write(CDC_FUNCTION_MIC(2) + CDC_MIC_BIAS, bias);
	sleep_ms(1);
	/*
	 * The vendor's order: the microphones asked on, the bus's ports 0.8 ms later (the filters are let go in both_on());
	 * or Linux's: the ports first
	 */
	onyx_mic_interval = usage == CDC_USAGE_LOW_POWER ? 3 : 1;
	if (!ports_first) {
		onyx_cdc_ask(usage);
	}
	if (!onyx_mic_stream(true)) {
		return false;
	}
	if (ports_first) {
		onyx_cdc_ask(usage);
	}
	onyx_mic_decimator(2, 8, level);
	onyx_mic_decimator(3, 0, level);
	(void)onyx_cdc_both_on(state);
	if (state[0] != 0 || state[1] != 0) {
		tell("adsp: mic: NOT BOTH ON (%u %u): functions %x %x, sequencers %x %x, bias %x, micb %x %x, asked %x %x, irq %#x\n",
		    state[0], state[1], onyx_cdc_read(CDC_FUNCTION_MIC(0) + CDC_MIC_STATUS),
		    onyx_cdc_read(CDC_FUNCTION_MIC(2) + CDC_MIC_STATUS), onyx_cdc_read(0x40180592), onyx_cdc_read(0x40180594),
		    onyx_cdc_read(0x40180001), onyx_cdc_read(0x40180022), onyx_cdc_read(0x40180025),
		    onyx_cdc_read(CDC_FUNCTION_MIC(0) + CDC_MIC_USAGE), onyx_cdc_read(CDC_FUNCTION_MIC(0) + CDC_MIC_REQUESTED),
		    onyx_mic_irq());
		/* (the overlay's second line: function status, sequencers, bias block, biases, mode and state asked, settings lost) */
		tell("adsp: mic: more: %u s%x/%x q%x/%x b%x m%x/%x a%x/%x L%u\n", number,
		    onyx_cdc_read(CDC_FUNCTION_MIC(0) + CDC_MIC_STATUS), onyx_cdc_read(CDC_FUNCTION_MIC(2) + CDC_MIC_STATUS),
		    onyx_cdc_read(0x40180592), onyx_cdc_read(0x40180594), onyx_cdc_read(0x40180001), onyx_cdc_read(0x40180022),
		    onyx_cdc_read(0x40180025), onyx_cdc_read(CDC_FUNCTION_MIC(0) + CDC_MIC_USAGE),
		    onyx_cdc_read(CDC_FUNCTION_MIC(0) + CDC_MIC_REQUESTED), onyx_cdc_lost);
	}
	return state[0] == 0 || state[1] == 0;
}

/*
 * Everything from the codec's reset to samples in the decimators' outputs. The votes and clocks (rec_try) are given, and
 * mic_hw(2) has been done once. A function that has faulted does not start again until the codec is reset: so each further
 * attempt begins with that.
 */
static bool
onyx_mic_up(void)
{
	/* (the first is the phone's own; the others in case) */
	static const struct { uint32_t usage, bias; bool ports_first; } ways[] = {
		{ CDC_USAGE_LOW_POWER, CDC_BIAS_2V75, false }, { CDC_USAGE_LOW_POWER, CDC_BIAS_2V75, true },
		{ CDC_USAGE_NORMAL, CDC_BIAS_2V75, false }, { CDC_USAGE_LOW_POWER, CDC_BIAS_1V8, false },
	};
	static unsigned best;                   /* the way that worked last time is the first tried */
	uint32_t gain = 8, state[2] = { 0xee, 0xee }, level, old = 0;
	const char *boost;
	bool up = false;

	if (mic_swr_base == 0 || mic_tx_base == 0) {
		return false;
	}
	if (PE_parse_boot_argn("mic_old", &old, sizeof(old)) && old != 0 && best == 0) {
		best = 2;               /* mic_old=1: the way of before 12-22 first */
	}
	PE_parse_boot_argn("mic_gain", &gain, sizeof(gain));    /* 1.5 dB a step, 12 the most Xiaomi uses */
	gain = MIN(gain, 12u);
	/* (Xiaomi's paths: 18 dB on one microphone by itself, +6 dB in a call on bottom mic for crisp voice without overload) */
	level = rec_voice ? 6 : 18;
	PE_parse_boot_argn("mic_volume", &level, sizeof(level));
	level = MIN(level, 40u);
	/* the tree's third supply of the codec, its biases' 3.3 V, before the codec is asked for one */
	boost = hakios_rpmh_boost_on("bobb1", 3296);
	boost = boost ? boost : "on";
	sleep_ms(2);
	for (unsigned t = 0; t < sizeof(ways) / sizeof(ways[0]) && !up; t++) {
		unsigned way = (best + t) % (sizeof(ways) / sizeof(ways[0]));

		if (t != 0) {
			mic_hw(2);
		}
		up = onyx_mic_attempt(t + 1, ways[way].usage, ways[way].bias, ways[way].ports_first, gain, level, state);
		if (up) {
			best = way;
		}
		tell("adsp: mic: try %u: the bottom microphone %s (state %u), the top one %s (state %u); mode %u, bias code %u, boost %s; gain "
		    "%u; decimators %#x %#x; %u failed\n", t + 1, state[0] == 0 ? "ON" : "NOT ON", state[0],
		    state[1] == 0 ? "ON" : "NOT ON", state[1], ways[way].usage, ways[way].bias, boost, gain,
		    rd(mic_tx_base + 0x400 + 0x80 * 2), rd(mic_tx_base + 0x400 + 0x80 * 3), onyx_cdc_failed);
		/* (the same for the overlay, 40 characters) */
		tell("adsp: mic: try %u: low %s %u, top %s %u, mode %u, bad %u\n", t + 1, state[0] == 0 ? "ON" : "NO", state[0],
		    state[1] == 0 ? "ON" : "NO", state[1], ways[way].usage, onyx_cdc_failed);
	}
	/* (one microphone is better than none) */
	return up;
}

/* once the graph runs: the sound let through, the high-pass to its own corner */
static void
onyx_mic_unmute(void)
{
	sleep_ms(80);
	for (uint32_t n = 2; n <= 3; n++) {
		const vm_offset_t dec = mic_tx_base + 0x400 + 0x80 * n;

		mic_upd(dec, 0x10, 0x00);
		mic_upd(dec + 0x04, 0x60, 0x00);
		mic_upd(dec + 0x18, 0x02, 0x02);
		sleep_ms(1);
		mic_upd(dec + 0x18, 0x02, 0x00);
	}
	settle();
}
