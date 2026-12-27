/*
 * The battery, as the phone's resident UEFI reports it (feature battery-uefi).
 *
 * On a phone whose charger is behind the audio DSP (qcom,battery-charger over PMIC GLINK) rather
 * than a fuel gauge of its own, the resident UEFI carries Qualcomm's charger drivers.  xnuloader owns that firmware context on core 0,
 * polls it, and publishes a read-only cache; XNU only consumes that cache.
 * Charger limits and JEITA protection therefore remain firmware-owned.
 *
 * What is read is only believed while it is new: a cache whose loader has stopped polling still looks whole, and
 * an audio DSP that has stopped answering simply says nothing more. The source in use that has said nothing new
 * for BATTERY_QUIET_SECONDS is taken for quiet: its temperature is no longer handed out (-273), which the
 * flashlight's guard takes for trouble (hakios_battery_went_quiet()), and this is said once, and once again when
 * it speaks again. A quiet audio DSP gives way to the loader's cache while that is new.
 */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/board/input.h>
#include <sys/sysctl.h>
#include <sys/systm.h>

#include "kernel.h"
#include "board.h"
#include "battery_core.h"
/* what is said goes to the loader's log as it is said, and to the kernel's (board/log.h) */
#include "log.h"
#define printf hakios_say

#define LOADER_BATTERY_MAGIC            0x2154544142574452ULL
#define LOADER_BATTERY_VERSION          1
#define LOADER_BATTERY_VALID            (1u << 0)
#define LOADER_BATTERY_PRESENT          (1u << 1)
#define LOADER_BATTERY_CHARGER_PRESENT  (1u << 2)
#define LOADER_BATTERY_VOLTAGE_VALID    (1u << 3)
#define LOADER_BATTERY_CHARGING         (1u << 4)
#define LOADER_BATTERY_SOC_ESTIMATED    (1u << 5)
#define LOADER_PAGE_SIZE                0x4000UL

struct loader_battery {
	uint64_t magic;
	uint32_t version, size;
	volatile uint32_t sequence;
	uint32_t flags;
	int32_t soc_percent, voltage_mv, current_ma, temperature_c;
	uint32_t charger_action, polls, failures, reserved;
};

static volatile struct loader_battery *shared_battery;
static int battery_soc_percent = -1, battery_voltage_mv = -1, battery_current_ma;
static int battery_temperature_c = -273, battery_present, battery_charger_present;
static int battery_charging, battery_soc_estimated, battery_charger_action = -1;
static uint64_t battery_updates, battery_failures;

SYSCTL_NODE(_kern, OID_AUTO, hakios, CTLFLAG_RW | CTLFLAG_LOCKED, 0, "the values HakiOS' drivers keep");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_soc, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_soc_percent, 0, "battery state of charge, 0..100 percent, or -1 if unknown");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_voltage_mv, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_voltage_mv, 0, "battery voltage in millivolts, or -1 if unknown");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_current_ma, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_current_ma, 0, "battery current reported by Qualcomm firmware, in milliamps");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_temperature_c, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_temperature_c, 0, "battery temperature reported by Qualcomm firmware, in Celsius");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_present, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_present, 0, "1 if Qualcomm firmware reports a battery");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_charger_present, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_charger_present, 0, "1 if Qualcomm firmware reports an attached charger");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_charging, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_charging, 0, "1 while an attached charger is charging a non-full battery");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_soc_estimated, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_soc_estimated, 0, "1 only when SOC had to be estimated from voltage");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_charger_action, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_charger_action, 0, "last Qualcomm charger action, for diagnostics");

/* Legacy kern.redwood.* aliases read by SpringBoard's libhakios-sb.dylib */
SYSCTL_NODE(_kern, OID_AUTO, redwood, CTLFLAG_RW | CTLFLAG_LOCKED, 0, "legacy alias for kern.hakios");
SYSCTL_INT(_kern_redwood, OID_AUTO, battery_soc, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_soc_percent, 0, "legacy alias for kern.hakios.battery_soc");
SYSCTL_INT(_kern_redwood, OID_AUTO, battery_present, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_present, 0, "legacy alias for kern.hakios.battery_present");
SYSCTL_INT(_kern_redwood, OID_AUTO, battery_charger_present, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_charger_present, 0, "legacy alias for kern.hakios.battery_charger_present");
SYSCTL_INT(_kern_redwood, OID_AUTO, battery_charging, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_charging, 0, "legacy alias for kern.hakios.battery_charging");

/* what was loaded so far is loaded before what follows (the loader writes the cache on another core) */
static inline void
barrier(void)
{
#if defined(__arm64__) || defined(__aarch64__)
	__asm__ volatile ("dmb ishld" ::: "memory");
#else
	__asm__ volatile ("" ::: "memory");     /* (the host tests on another processor) */
#endif
}

static bool
battery_snapshot(struct loader_battery *out)
{
	uint32_t before, after;

	for (unsigned retry = 0; retry < 4; retry++) {
		before = shared_battery->sequence;
		if (before & 1) continue;
		barrier();
		memcpy(out, (const void *)(uintptr_t)shared_battery, sizeof(*out));
		barrier();
		after = shared_battery->sequence;
		if (before == after && !(after & 1)) return true;
	}
	return false;
}

static int battery_source_dsp;
static int battery_source_bq;

/*
 * When the source in use last said something new (mach_absolute_time): the loader's cache when its polls or its
 * sequence have moved on since the last look, the audio DSP's battery manager at every report. Written under
 * battery_report_lock; read without it (a 64-bit word: read whole).
 */
#define BATTERY_QUIET_SECONDS   60
static uint64_t battery_fresh_at;
static bool battery_heard;              /* the source in use has said something in this run */
static bool battery_quiet_said;         /* that it went quiet was said, and not yet that it speaks again */
static bool battery_dsp_gave_way;       /* the audio DSP went quiet and the loader's cache was passed on again */
static uint32_t loader_polls, loader_sequence;  /* the cache's at the last whole look */

static const char *
battery_source_name(void)
{
	if (battery_source_bq) {
		return "the TI BQ27Z561 fuel gauge";
	}
	return battery_source_dsp ? "the audio DSP's battery manager" : "xnuloader's cache";
}

/* nothing new from the source in use for BATTERY_QUIET_SECONDS, at `now` */
static bool
battery_silent_at(uint64_t now)
{
	uint64_t limit, fresh_at = __atomic_load_n(&battery_fresh_at, __ATOMIC_RELAXED);

	nanoseconds_to_absolutetime(BATTERY_QUIET_SECONDS * NSEC_PER_SEC, &limit);
	return __atomic_load_n(&battery_heard, __ATOMIC_RELAXED) && now > fresh_at && now - fresh_at >= limit;
}

/* The same, and said when it changes: once on going quiet, once on speaking again. */
static bool
battery_quiet(void)
{
	bool quiet = battery_silent_at(mach_absolute_time());

	if (__atomic_exchange_n(&battery_quiet_said, quiet, __ATOMIC_RELAXED) != quiet) {
		if (quiet) {
			printf("battery: nothing new from %s for %d s: the battery's temperature is taken for unknown until there is\n",
			    battery_source_name(), BATTERY_QUIET_SECONDS);
		} else {
			printf("battery: %s has news again: the battery's temperature is known again (%d C)\n", battery_source_name(),
			    battery_temperature_c);
		}
	}
	return quiet;
}

/*
 * A temperature that no cell has -- a thermistor open or shorted, a word of the firmware's status that is something
 * else (the loader passes it on unchecked), a number of the DSP's near the int's end -- is not a temperature: it is
 * taken for "not known" (-273). Taken as it was, a cell said to be at -400 C was cool enough for the flashlight's
 * guard, one at 6553 C kept the light off for good, and one near the int's end was multiplied past it for Darwin.
 */
#define BATTERY_COLDEST_C       (-40)
#define BATTERY_HOTTEST_C       100
static bool battery_temperature_was_known;      /* a temperature that can be was taken in this run */

static int
battery_plausible_c(int c)
{
	if (c < BATTERY_COLDEST_C || c > BATTERY_HOTTEST_C) {
		return -273;
	}
	__atomic_store_n(&battery_temperature_was_known, true, __ATOMIC_RELAXED);
	return c;
}

/* for others in the kernel (the flashlight's thermal guard): -273 while it is not known, or no longer */
int
hakios_battery_temperature(void)
{
	return battery_quiet() ? -273 : battery_temperature_c;
}

/*
 * For the flashlight's guard: a temperature known earlier in this run is no longer reported -- its source went
 * quiet holding one, or what it says now cannot be a temperature (battery_plausible_c()). Never true where no
 * battery was ever heard of, nor where no temperature that can be was ever said.
 */
bool
hakios_battery_went_quiet(void)
{
	return __atomic_load_n(&battery_temperature_was_known, __ATOMIC_RELAXED) &&
	       (battery_quiet() || battery_temperature_c == -273);
}

static int battery_shown_tenths = -1;   /* what iOS is shown, tenths of a percent (-1: nothing yet) */
/*
 * Boot-arg battery_shown=N (a test): iOS is shown N percent whatever the cell says, the rest (voltage, current, the
 * charger, the temperature) as it is -- for iOS's own low-battery alert at 19, an alert to look at on purpose
 * (the Metal plug-in's binning once left one out of most frames while a finger moved on it). The log's battery lines say N
 * as well.
 */
static uint32_t battery_shown_override = ~0u;

SYSCTL_INT(_kern_hakios, OID_AUTO, battery_shown, CTLFLAG_RD | CTLFLAG_LOCKED, &battery_shown_tenths, 0,
    "the charge iOS is shown, tenths of a percent: the firmware's when the voltage agrees, else the voltage's (-1 if none)");

extern void HakiosBatteryReport(const void *state, unsigned size);     /* iokit/Kernel/BoardBattery.cpp */

/*
 * How long the charge lasts, for Darwin's power source to say beside the percentage (battery_core.h has what is
 * said when; after the idea of the OnePlus Nord 2 port's piece 0701). The current of every reading that is handed
 * on, the loader's or the audio DSP's, goes into the one average; the charge is the gauge's count of it, or the full
 * charge the gauge has learnt at the percentage shown -- so a phone whose only source is the loader's cache, which
 * has neither, is never told a time, and one whose audio DSP reports is.
 * Boot-arg battery_time=0: nothing is averaged and nothing of it is said to Darwin, whose power source is then as
 * it was before this (no TimeRemaining, AvgTimeToEmpty or AvgTimeToFull at all).
 */
static struct bat_time battery_time;
static uint32_t battery_time_wanted = ~0u;      /* (~0: the boot-arg is not read yet) */
static int battery_minutes = BAT_TIME_UNKNOWN, battery_average_ma;
static int battery_time_said_way = 2;           /* which way the charge went when a time was last said in the log */
static int battery_full_uah;                    /* (below, with the audio DSP's other figures) */

SYSCTL_INT(_kern_hakios, OID_AUTO, battery_minutes, CTLFLAG_RD | CTLFLAG_LOCKED, &battery_minutes, 0,
    "minutes until the battery is empty, or full while it takes charge; -1 not known, -2 not worked out (battery_time=0)");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_average_ma, CTLFLAG_RD | CTLFLAG_LOCKED, &battery_average_ma, 0,
    "the battery's current averaged over about a minute, in milliamps, more than 0 while it takes charge");

/* What is handed on gets its minutes, and the average its look. Under battery_report_lock, as all of a report. */
static void
battery_time_tell(struct hakios_battery_state *state)
{
	uint64_t now_ns;
	int way, minutes;

	if (battery_time_wanted == ~0u) {
		battery_time_wanted = 1;
		PE_parse_boot_argn("battery_time", &battery_time_wanted, sizeof(battery_time_wanted));
	}
	if (!battery_time_wanted) {
		state->minutes_to_empty = state->minutes_to_full = battery_minutes = BAT_TIME_OFF;
		return;
	}
	absolutetime_to_nanoseconds(mach_absolute_time(), &now_ns);
	way = bat_time_way(state->external, state->status);
	bat_time_look(&battery_time, way, state->current_ua, now_ns / NSEC_PER_MSEC);
	/* (no battery: no time. The average is the look's own way, which is this reading's unless its current cannot be) */
	minutes = state->present && battery_time.way == way ? bat_time_minutes(&battery_time,
	    bat_time_charge_uah(state->charge_uah, state->full_uah > 0 ? state->full_uah : battery_full_uah,
	    state->percent_hundredths), state->full_uah > 0 ? state->full_uah : battery_full_uah) : BAT_TIME_UNKNOWN;
	battery_average_ma = battery_time.average_ua / 1000;
	if (minutes >= 0 && battery_time_said_way != way) {
		/* (once each time the charge turns: what Darwin is told can be read beside it, userland's battery_test) */
		battery_time_said_way = way;
		printf("battery: at %d mA on average, %d min until it is %s: said to Darwin from here on\n", battery_average_ma,
		    minutes, way > 0 ? "full" : "empty");
	}
	battery_minutes = minutes;
	state->minutes_to_empty = way < 0 ? minutes : BAT_TIME_UNKNOWN;
	state->minutes_to_full = way > 0 ? minutes : BAT_TIME_UNKNOWN;
}

/*
 * HakiosBatteryReport() takes one caller at a time, and two threads call it: the loader's readings here and the audio DSP's
 * battery manager (hakios_battery_report()). Both at once had the service's properties replaced under the other's
 * update, or two power sources made at the first reading. The lock is held around each report, and the readings
 * here look again under it whether the DSP has taken over. The values kept for the sysctls and for the flashlight's
 * guard are taken under it too, with the look at which source is in use: the loader's readings took theirs after
 * the look, unlocked, and a report of the DSP's that came in between -- its first, or its first after it had gone
 * quiet -- was written over by the cache's, the DSP then the source and its temperature, its charge not the ones
 * kept until it reported again.
 */
static LCK_GRP_DECLARE(battery_lock_group, "hakios-battery");
static LCK_MTX_DECLARE(battery_report_lock, &battery_lock_group);
extern void hakios_tl(const char *format, ...) __printflike(1, 2);

/*
 * The firmware's reading as iOS's power source wants it (iokit/Kernel/BoardBattery.cpp): the charge judged by
 * hakios_battery_core.h, the current the other way round (iOS's is more than 0 while the battery takes charge), and
 * charging only while charge goes in -- on a computer's port the phone can draw more than the port gives, and is
 * then on a charger and not charging, as iOS says of a battery on hold. Not while the audio DSP's battery manager
 * reports (hakios_battery_report): it knows better.
 */
static void
battery_tell_ios(const struct loader_battery *sample)
{
	const int mv = (sample->flags & LOADER_BATTERY_VOLTAGE_VALID) ? sample->voltage_mv : -1;
	const int external = (sample->flags & LOADER_BATTERY_CHARGER_PRESENT) != 0;
	/* (a current that cannot be is none: battery_core.h, BAT_MOST_MA) */
	const int ma = sample->current_ma >= -BAT_MOST_MA && sample->current_ma <= BAT_MOST_MA ? sample->current_ma : 0;
	const int gaining = external && ma < BAT_GAINING_MA;
	struct hakios_battery_state state;

	if (battery_source_dsp) {
		return;
	}
	battery_shown_tenths = bat_shown_tenths(battery_shown_tenths,
	    bat_estimate_tenths(sample->soc_percent, (sample->flags & LOADER_BATTERY_SOC_ESTIMATED) != 0, mv, ma), gaining);
	if (battery_shown_override <= 100) {
		battery_shown_tenths = (int)battery_shown_override * 10;
	}
	memset(&state, 0, sizeof(state));
	state.size = sizeof(state);
	state.percent_hundredths = battery_shown_tenths * 10;
	state.voltage_uv = mv > 0 ? mv * 1000 : 0;
	state.current_ua = -ma * 1000;
	state.temperature_hundredths = battery_plausible_c(sample->temperature_c) * 100;
	state.present = (sample->flags & LOADER_BATTERY_PRESENT) != 0;
	state.external = external;
	/* (POWER_SUPPLY_STATUS_*: charging 1, discharging 2, not charging 3, full 4) */
	state.status = !external ? 2 : gaining ? 1 : battery_shown_tenths >= 1000 ? 4 : 3;
	lck_mtx_lock(&battery_report_lock);
	if (!battery_source_dsp) {
		battery_time_tell(&state);
		HakiosBatteryReport(&state, sizeof(state));
	}
	lck_mtx_unlock(&battery_report_lock);
	{
		uint64_t now_ns;

		/* (a line a look, beside the thermal ones: darwin/tools/frames.py shows what the battery did in each phase) */
		absolutetime_to_nanoseconds(mach_absolute_time(), &now_ns);
		hakios_tl("tl: b at %llu shown %d mv %d ma %d c %d external %d\n", now_ns / 1000, battery_shown_tenths, mv,
		    -ma, battery_plausible_c(sample->temperature_c), external);
	}
}

/*
 * A look at the loader's cache. It is new when the loader has polled since the last look (its polls or its sequence
 * moved on; the loader polls every 5 seconds while the kernel runs, except while the kernel's own UFS list is in).
 * While the audio DSP's battery manager reports, the cache is only looked at: the DSP knows better, unless it has
 * gone quiet while the cache is new -- then the cache is passed on again, until the DSP speaks again.
 */
static void
battery_poll(void)
{
	struct loader_battery sample;
	bool fresh, taken_over = false;

	if (!battery_snapshot(&sample) || sample.magic != LOADER_BATTERY_MAGIC ||
	    sample.version != LOADER_BATTERY_VERSION || sample.size < sizeof(sample) ||
	    !(sample.flags & LOADER_BATTERY_VALID) || sample.soc_percent < 0 || sample.soc_percent > 100) {
		battery_failures++;
		return;
	}
	lck_mtx_lock(&battery_report_lock);
	fresh = loader_polls != sample.polls || loader_sequence != sample.sequence || !battery_heard;
	loader_polls = sample.polls;
	loader_sequence = sample.sequence;
	if (battery_source_dsp && fresh && battery_silent_at(mach_absolute_time())) {
		battery_source_dsp = 0;
		battery_dsp_gave_way = taken_over = true;
		/* (what is shown goes on from the DSP's last figure, not from the cache's of before the DSP spoke) */
		battery_shown_tenths = battery_soc_percent * 10;
	}
	if (battery_source_dsp) {
		lck_mtx_unlock(&battery_report_lock);
		return;
	}
	if (fresh) {
		__atomic_store_n(&battery_fresh_at, mach_absolute_time(), __ATOMIC_RELAXED);
		__atomic_store_n(&battery_heard, true, __ATOMIC_RELAXED);
	}
	/* (under the lock, with the look above: see battery_report_lock) */
	battery_soc_percent = sample.soc_percent;
	battery_voltage_mv = (sample.flags & LOADER_BATTERY_VOLTAGE_VALID) ? sample.voltage_mv : -1;
	battery_current_ma = sample.current_ma;
	battery_temperature_c = battery_plausible_c(sample.temperature_c);
	battery_present = (sample.flags & LOADER_BATTERY_PRESENT) != 0;
	battery_charger_present = (sample.flags & LOADER_BATTERY_CHARGER_PRESENT) != 0;
	battery_charging = (sample.flags & LOADER_BATTERY_CHARGING) != 0;
	battery_soc_estimated = (sample.flags & LOADER_BATTERY_SOC_ESTIMATED) != 0;
	battery_charger_action = (int)sample.charger_action;
	battery_updates++;
	lck_mtx_unlock(&battery_report_lock);
	if (taken_over) {
		/* (this says it, not battery_quiet(): the source is another now, and it is not quiet) */
		__atomic_store_n(&battery_quiet_said, false, __ATOMIC_RELAXED);
		printf("battery: nothing new from the audio DSP's battery manager for %d s: xnuloader's cache, which is new, is "
		    "passed on again\n", BATTERY_QUIET_SECONDS);
	}
	battery_tell_ios(&sample);
}

/*
 * What the audio DSP's battery manager says (bsd/dev/board/adsp.c, with adsp=1 unless battmgr=0):
 * the values that Android shows, from where Android takes them. They are kept here for the sysctls
 * and passed on to the power source that Darwin reads (iokit/Kernel/BoardBattery.cpp).
 */
static int battery_design_uah, battery_cycles;  /* (and battery_full_uah, above) */

SYSCTL_INT(_kern_hakios, OID_AUTO, battery_full_uah, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_full_uah, 0, "the battery's full charge as the fuel gauge has learnt it, in uAh (0 if unknown)");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_design_uah, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_design_uah, 0, "the battery's charge as designed, in uAh (0 if unknown)");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_cycles, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_cycles, 0, "the battery's charge cycles (0 if unknown)");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_from_dsp, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_source_dsp, 0, "1 when the values come from the audio DSP's battery manager");

void
hakios_battery_report(const struct hakios_battery_state *b)
{
	int percent = (b->percent_hundredths + 50) / 100;
	const int hundredths = b->temperature_hundredths;
	struct hakios_battery_state told = *b;  /* what is handed on: the DSP's, and how long the charge lasts */
	bool back;

	/* (under the lock, as the loader's readings: see battery_report_lock) */
	lck_mtx_lock(&battery_report_lock);
	battery_soc_percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
	battery_voltage_mv = b->voltage_uv / 1000;
	battery_current_ma = b->current_ua / 1000;
	/*
	 * (looked at before it is rounded: near the int's end, adding to it went past. Rounded half away from 0: C's division
	 * goes toward 0, and + 50 made -1.00 C 0 C, -40.00 C -39 C)
	 */
	battery_temperature_c = hundredths >= BATTERY_COLDEST_C * 100 && hundredths <= BATTERY_HOTTEST_C * 100 ?
	    battery_plausible_c((hundredths + (hundredths < 0 ? -50 : 50)) / 100) : -273;
	battery_present = b->present != 0;
	battery_charger_present = b->external != 0;
	battery_charging = b->status == 1;      /* POWER_SUPPLY_STATUS_CHARGING */
	battery_soc_estimated = 0;
	battery_charger_action = b->status;
	if (b->full_uah > 0) {
		battery_full_uah = b->full_uah;
	}
	if (b->design_uah > 0) {
		battery_design_uah = b->design_uah;
	}
	if (b->cycles > 0) {
		battery_cycles = b->cycles;
	}
	back = !battery_source_dsp && battery_dsp_gave_way;
	battery_dsp_gave_way = false;
	if (!battery_source_bq) {
		battery_source_dsp = 1;
	}
	__atomic_store_n(&battery_fresh_at, mach_absolute_time(), __ATOMIC_RELAXED);
	__atomic_store_n(&battery_heard, true, __ATOMIC_RELAXED);
	battery_updates++;
	battery_time_tell(&told);
	HakiosBatteryReport(&told, sizeof(told));
	lck_mtx_unlock(&battery_report_lock);
	if (back) {
		printf("battery: the audio DSP's battery manager speaks again: its readings are passed on again\n");
	}
	(void)battery_quiet();          /* (that it speaks again, if it had gone quiet) */
}

static void
battery_thread(__unused void *parameter, __unused wait_result_t result)
{
	for (unsigned tick = 0;; tick++) {
		battery_poll();
		(void)battery_quiet();  /* (said here too: nothing else may ask) */
		if (tick % 12 == 0) {
			printf("battery: SOC=%d%%%s, V=%d mV, I=%d mA, T=%d C, battery=%d charger=%d charging=%d "
			    "action=%d (%llu reads, %llu failed)\n", battery_soc_percent,
			    battery_soc_estimated ? " (voltage estimate)" : "", battery_voltage_mv,
			    battery_current_ma, battery_temperature_c, battery_present, battery_charger_present,
			    battery_charging, battery_charger_action, battery_updates, battery_failures);
		}
		delay_for_interval(5000, NSEC_PER_MSEC);
	}
}

/* ---- TI BQ27Z561 hardware fuel gauge over TLMM bitbang I2C (feature battery-bq27z561) ---- */
#define BQ_TLMM_SIZE            0x100000UL
#define BQ_GPIO_CFG(b, n)       ((b) + 0x1000UL * (n))
#define BQ_GPIO_IO(b, n)        ((b) + 0x1000UL * (n) + 0x4UL)
#define BQ_GPIO_EGPIO_PRES      (1u << 12)
#define BQ_GPIO_EGPIO_OWN       (1u << 11)

static vm_offset_t bq_tlmm;
static unsigned bq_sda_pin, bq_scl_pin;
static uint8_t bq_i2c_addr;
static uint16_t bq_design_mah;

/* USB / charger overlay reported by ADSP battmgr (PMIC_RTR_ADSP_APPS) while BQ27Z561 supplies gauge telemetry. */
static bool bq_usb_valid;
static bool bq_usb_online;
static int bq_usb_type, bq_usb_volt_uv, bq_usb_curr_ua, bq_usb_batt_status = -1;
static struct hakios_battery_state bq_last_state;
static bool bq_has_last_state;

bool
hakios_battery_is_bq(void)
{
	return battery_source_bq != 0;
}

static void
bq_apply_usb_overlay(struct hakios_battery_state *st, int cur_ma, int raw_soc, bool bq_charging, bool bq_external)
{
	if (!bq_usb_valid) {
		st->external = bq_external ? 1 : 0;
		st->status = bq_charging ? 1 : ((raw_soc >= 100 && bq_external) ? 4 : 2);
		st->usb_type = bq_external ? 2 : 0; /* DCP */
		st->usb_voltage_uv = bq_external ? 5000000 : 0;
		st->usb_current_ua = bq_external ? 2000000 : 0;
		return;
	}
	bool external = bq_usb_online || bq_charging;
	bool charging = external && (cur_ma > 10 || bq_usb_batt_status == 1 || (bq_charging && cur_ma >= 0));
	bool full = external && (raw_soc >= 100 || bq_usb_batt_status == 4);

	st->external = external ? 1 : 0;
	if (!external) {
		st->status = 2; /* discharging */
	} else if (charging && !full) {
		st->status = 1; /* charging */
	} else if (full) {
		st->status = 4; /* full */
	} else {
		st->status = 3; /* on external power, not charging (e.g. host USB port) */
	}
	st->usb_type = external ? (bq_usb_type > 0 ? bq_usb_type : 1) : 0;
	st->usb_voltage_uv = external ? (bq_usb_volt_uv > 0 ? bq_usb_volt_uv : 5000000) : 0;
	st->usb_current_ua = external ? (bq_usb_curr_ua > 0 ? bq_usb_curr_ua : 500000) : 0;
}

void
hakios_battery_usb_update(bool online, int usb_type, int usb_voltage_uv, int usb_current_ua, int batt_status)
{
	struct hakios_battery_state st;
	bool have_state;

	if (!battery_source_bq) {
		return;
	}
	lck_mtx_lock(&battery_report_lock);
	bq_usb_valid = true;
	bq_usb_online = online;
	bq_usb_type = usb_type;
	bq_usb_volt_uv = usb_voltage_uv;
	bq_usb_curr_ua = usb_current_ua;
	bq_usb_batt_status = batt_status;
	have_state = bq_has_last_state;
	if (have_state) {
		int cur_ma = bq_last_state.current_ua / 1000;
		int raw_soc = (bq_last_state.percent_hundredths + 50) / 100;
		bool bq_charging = cur_ma > 10;
		st = bq_last_state;
		bq_apply_usb_overlay(&st, cur_ma, raw_soc, bq_charging, bq_charging);
		bq_last_state = st;
	}
	lck_mtx_unlock(&battery_report_lock);
	if (have_state) {
		hakios_battery_report(&st);
	}
}

static inline uint32_t
bq_rd(vm_offset_t a)
{
	uint32_t v = *(volatile uint32_t *)a;
#if defined(__arm64__) || defined(__aarch64__)
	__asm__ volatile ("dsb ld" ::: "memory");
#else
	__asm__ volatile ("" ::: "memory");
#endif
	return v;
}

static inline void
bq_wr(vm_offset_t a, uint32_t v)
{
	*(volatile uint32_t *)a = v;
#if defined(__arm64__) || defined(__aarch64__)
	__asm__ volatile ("dsb st" ::: "memory");
#else
	__asm__ volatile ("" ::: "memory");
#endif
}

static inline void
bq_udelay(unsigned us)
{
	uint64_t end;

	clock_interval_to_deadline(us, NSEC_PER_USEC, &end);
	while (mach_absolute_time() < end) {
#if defined(__arm64__) || defined(__aarch64__)
		__asm__ volatile ("yield" ::: "memory");
#else
		__asm__ volatile ("" ::: "memory");
#endif
	}
}

/* Open-drain release (input + pull-up, func=0), preserving SM8735 EGPIO ownership */
static void
bq_pin_hi(unsigned pin)
{
	uint32_t cur = bq_rd(BQ_GPIO_CFG(bq_tlmm, pin));
	uint32_t cfg = 0x3u; /* pull-up, func=0, input */

	if (cur & BQ_GPIO_EGPIO_PRES) {
		cfg |= BQ_GPIO_EGPIO_OWN;
	}
	bq_wr(BQ_GPIO_CFG(bq_tlmm, pin), cfg);
}

/* Open-drain pull-low (output 0, 4mA drive, func=0), preserving SM8735 EGPIO ownership */
static void
bq_pin_lo(unsigned pin)
{
	uint32_t cur = bq_rd(BQ_GPIO_CFG(bq_tlmm, pin));
	uint32_t cfg = (1u << 9) | (1u << 6); /* OE=1, 4mA, no pull, func=0 */

	if (cur & BQ_GPIO_EGPIO_PRES) {
		cfg |= BQ_GPIO_EGPIO_OWN;
	}
	bq_wr(BQ_GPIO_IO(bq_tlmm, pin), 0);
	bq_wr(BQ_GPIO_CFG(bq_tlmm, pin), cfg);
}

static inline int
bq_pin_get(unsigned pin)
{
	return (bq_rd(BQ_GPIO_IO(bq_tlmm, pin)) & 1u) != 0;
}

static bool
bq_scl_hi_wait(void)
{
	bq_pin_hi(bq_scl_pin);
	for (unsigned i = 0; i < 1000; i++) {
		if (bq_pin_get(bq_scl_pin)) {
			return true;
		}
		bq_udelay(5);
	}
	return false;
}

static void
bq_i2c_recover(void)
{
	bq_pin_hi(bq_sda_pin);
	bq_pin_hi(bq_scl_pin);
	bq_udelay(10);
	if (!bq_pin_get(bq_sda_pin)) {
		for (unsigned i = 0; i < 9; i++) {
			bq_pin_lo(bq_scl_pin);
			bq_udelay(6);
			bq_pin_hi(bq_scl_pin);
			bq_udelay(6);
			if (bq_pin_get(bq_sda_pin)) {
				break;
			}
		}
	}
}

static void
bq_i2c_start(void)
{
	bq_pin_hi(bq_sda_pin);
	bq_scl_hi_wait();
	bq_udelay(5);
	bq_pin_lo(bq_sda_pin);
	bq_udelay(5);
	bq_pin_lo(bq_scl_pin);
	bq_udelay(5);
}

static void
bq_i2c_stop(void)
{
	bq_pin_lo(bq_sda_pin);
	bq_udelay(5);
	bq_scl_hi_wait();
	bq_udelay(5);
	bq_pin_hi(bq_sda_pin);
	bq_udelay(10);
}

static bool
bq_i2c_write_byte(uint8_t val)
{
	for (int b = 7; b >= 0; b--) {
		if ((val >> b) & 1u) {
			bq_pin_hi(bq_sda_pin);
		} else {
			bq_pin_lo(bq_sda_pin);
		}
		bq_udelay(4);
		if (!bq_scl_hi_wait()) {
			return false;
		}
		bq_udelay(5);
		bq_pin_lo(bq_scl_pin);
		bq_udelay(4);
	}
	bq_pin_hi(bq_sda_pin);
	bq_udelay(4);
	if (!bq_scl_hi_wait()) {
		return false;
	}
	bq_udelay(4);
	bool ack = !bq_pin_get(bq_sda_pin);
	bq_pin_lo(bq_scl_pin);
	bq_udelay(4);
	return ack;
}

static bool
bq_i2c_read_byte(uint8_t *out, bool send_ack)
{
	uint8_t v = 0;

	bq_pin_hi(bq_sda_pin);
	for (int b = 7; b >= 0; b--) {
		bq_udelay(4);
		if (!bq_scl_hi_wait()) {
			return false;
		}
		bq_udelay(4);
		if (bq_pin_get(bq_sda_pin)) {
			v |= (uint8_t)(1u << b);
		}
		bq_pin_lo(bq_scl_pin);
		bq_udelay(4);
	}
	if (send_ack) {
		bq_pin_lo(bq_sda_pin);
	} else {
		bq_pin_hi(bq_sda_pin);
	}
	bq_udelay(4);
	if (!bq_scl_hi_wait()) {
		return false;
	}
	bq_udelay(5);
	bq_pin_lo(bq_scl_pin);
	bq_pin_hi(bq_sda_pin);
	bq_udelay(4);
	*out = v;
	return true;
}

static bool
bq_read_word(uint8_t reg, uint16_t *out)
{
	uint8_t lo = 0, hi = 0;
	bool ok = false;

	bq_i2c_start();
	if (bq_i2c_write_byte((uint8_t)(bq_i2c_addr << 1)) &&
	    bq_i2c_write_byte(reg)) {
		bq_i2c_start(); /* repeated START */
		if (bq_i2c_write_byte((uint8_t)((bq_i2c_addr << 1) | 1u)) &&
		    bq_i2c_read_byte(&lo, true) &&
		    bq_i2c_read_byte(&hi, false)) {
			*out = (uint16_t)(lo | ((uint16_t)hi << 8));
			ok = true;
		}
	}
	bq_i2c_stop();
	return ok;
}

static bool
bq_read_byte_addr(uint8_t addr, uint8_t reg, uint8_t *out)
{
	uint8_t v = 0;
	bool ok = false;

	bq_i2c_start();
	if (bq_i2c_write_byte((uint8_t)(addr << 1)) &&
	    bq_i2c_write_byte(reg)) {
		bq_i2c_start();
		if (bq_i2c_write_byte((uint8_t)((addr << 1) | 1u)) &&
		    bq_i2c_read_byte(&v, false)) {
			*out = v;
			ok = true;
		}
	}
	bq_i2c_stop();
	return ok;
}

static bool bq_sc8581_present;
static LCK_GRP_DECLARE(bq_i2c_lock_grp, "hakios-bq-i2c");
static LCK_MTX_DECLARE(bq_i2c_lock, &bq_i2c_lock_grp);

static bool
bq_write_byte_addr(uint8_t addr, uint8_t reg, uint8_t val)
{
	bool ok = false;

	bq_i2c_start();
	if (bq_i2c_write_byte((uint8_t)(addr << 1)) &&
	    bq_i2c_write_byte(reg) &&
	    bq_i2c_write_byte(val)) {
		ok = true;
	}
	bq_i2c_stop();
	return ok;
}

static bool
bq_update_bits_addr(uint8_t addr, uint8_t reg, uint8_t mask, uint8_t val)
{
	uint8_t cur = 0;

	if (!bq_read_byte_addr(addr, reg, &cur)) {
		return false;
	}
	uint8_t next = (uint8_t)((cur & ~mask) | (val & mask));
	return bq_write_byte_addr(addr, reg, next);
}

static bool
bq_read_bytes_addr(uint8_t addr, uint8_t reg, uint8_t *buf, uint32_t len)
{
	bool ok = false;

	bq_i2c_start();
	if (bq_i2c_write_byte((uint8_t)(addr << 1)) &&
	    bq_i2c_write_byte(reg)) {
		bq_i2c_start();
		if (bq_i2c_write_byte((uint8_t)((addr << 1) | 1u))) {
			ok = true;
			for (uint32_t i = 0; i < len; i++) {
				if (!bq_i2c_read_byte(&buf[i], i + 1 < len)) {
					ok = false;
					break;
				}
			}
		}
	}
	bq_i2c_stop();
	return ok;
}

static void
bq_sc8581_log_state_locked(const char *tag)
{
	uint8_t r01 = 0, r03 = 0, r05 = 0, r06 = 0;
	uint8_t r0b = 0, r0e = 0, r0f = 0, r10 = 0, r11 = 0, r15 = 0, r2b = 0;
	uint8_t adc_buf[14] = { 0 };
	uint16_t raw[7] = { 0 };

	if (!bq_sc8581_present) {
		return;
	}
	(void)bq_read_byte_addr(0x6f, 0x01, &r01);
	(void)bq_read_byte_addr(0x6f, 0x03, &r03);
	(void)bq_read_byte_addr(0x6f, 0x05, &r05);
	(void)bq_read_byte_addr(0x6f, 0x06, &r06);
	(void)bq_read_byte_addr(0x6f, 0x0b, &r0b);
	(void)bq_read_byte_addr(0x6f, 0x0e, &r0e);
	(void)bq_read_byte_addr(0x6f, 0x0f, &r0f);
	(void)bq_read_byte_addr(0x6f, 0x10, &r10);
	(void)bq_read_byte_addr(0x6f, 0x11, &r11);
	(void)bq_read_byte_addr(0x6f, 0x15, &r15);
	(void)bq_read_byte_addr(0x6f, 0x2b, &r2b);
	bool adc_ok = bq_read_bytes_addr(0x6f, 0x17, adc_buf, sizeof(adc_buf));
	if (adc_ok) {
		for (int i = 0; i < 7; i++) {
			raw[i] = (uint16_t)(((unsigned)adc_buf[i * 2] << 8) | adc_buf[i * 2 + 1]);
		}
	}
	printf("battery(sc8581)[%s]: ovp(01/03/05/06)=%#x/%#x/%#x/%#x ctrl=%#x mode=%#x ovpg=%#x int=%#x/%#x adc_ctrl=%#x part=%#x "
	    "adc(ibus/vbus/vusb/ibat/vbat/vout)=%u/%u/%u/%u/%u/%u (ok=%d)\n",
	    tag, r01, r03, r05, r06, r0b, r0e, r0f, r10, r11, r15, r2b,
	    raw[0], raw[1], raw[2], raw[4], raw[5], raw[6], adc_ok ? 1 : 0);
}

static void
bq_sc8581_log_state(const char *tag)
{
	lck_mtx_lock(&bq_i2c_lock);
	bq_sc8581_log_state_locked(tag);
	lck_mtx_unlock(&bq_i2c_lock);
}

void
hakios_battery_sc8581_snap(const char *tag)
{
	if (battery_source_bq && bq_tlmm != 0) {
		bq_sc8581_log_state(tag);
	}
}

/*
 * Safe OVP preparation before HV PD (9V): raise SC8581 VUSB_OVP (0x03) from 6.5V (0x0f) to 14.0V (0x03)
 * and ensure OVPGATE (0x0b bit 3) is enabled, never touching CHG_EN (0x0b bit 7).
 */
bool
hakios_battery_prep_hv_ovp(void)
{
	uint8_t r03 = 0, r0b = 0, r0f = 0, r10 = 0, r11 = 0;

	if (!battery_source_bq || bq_tlmm == 0) {
		return false;
	}
	lck_mtx_lock(&bq_i2c_lock);
	if (!bq_sc8581_present) {
		uint8_t part = 0;
		if (bq_read_byte_addr(0x6f, 0x0f, &r0f) && bq_read_byte_addr(0x6f, 0x2b, &part) && part != 0) {
			bq_sc8581_present = true;
		}
	}
	if (!bq_sc8581_present) {
		lck_mtx_unlock(&bq_i2c_lock);
		return false;
	}
	bool ok = bq_read_byte_addr(0x6f, 0x03, &r03) && bq_read_byte_addr(0x6f, 0x0f, &r0f);
	if (ok && (r0f & 0x80u) != 0 && (r03 & 0x8fu) == 0x03u) {
		lck_mtx_unlock(&bq_i2c_lock);
		return true;
	}
	bool w = bq_update_bits_addr(0x6f, 0x03, 0x8fu, 0x03u) &&
	    bq_update_bits_addr(0x6f, 0x0b, 0x08u, 0x08u);
	(void)bq_read_byte_addr(0x6f, 0x03, &r03);
	(void)bq_read_byte_addr(0x6f, 0x0b, &r0b);
	(void)bq_read_byte_addr(0x6f, 0x0f, &r0f);
	(void)bq_read_byte_addr(0x6f, 0x10, &r10);
	(void)bq_read_byte_addr(0x6f, 0x11, &r11);
	lck_mtx_unlock(&bq_i2c_lock);

	bool confirmed = w && ((r0f & 0x80u) != 0) && ((r03 & 0x8fu) == 0x03u);
	printf("battery(sc8581): prep_hv_ovp w=%d confirmed=%d (r03=%#x r0b=%#x r0f=%#x int=%#x/%#x)\n",
	    w ? 1 : 0, confirmed ? 1 : 0, r03, r0b, r0f, r10, r11);
	return confirmed;
}

bool
hakios_battery_safe_for_hv(int *vbat_mv_out, int *temp_c_out)
{
	int mv = battery_voltage_mv;
	int tc = battery_temperature_c;

	if (vbat_mv_out != NULL) {
		*vbat_mv_out = mv;
	}
	if (temp_c_out != NULL) {
		*temp_c_out = tc;
	}
	return mv >= 3200 && mv < 4420 && tc >= 5 && tc <= 43;
}

static void
bq_probe_sc8581_once(void)
{
	uint8_t ctrl = 0, mode = 0, ovp_sts = 0, int_stat = 0, part = 0;

	lck_mtx_lock(&bq_i2c_lock);
	if (bq_read_byte_addr(0x6f, 0x0b, &ctrl) &&
	    bq_read_byte_addr(0x6f, 0x0e, &mode) &&
	    bq_read_byte_addr(0x6f, 0x0f, &ovp_sts) &&
	    bq_read_byte_addr(0x6f, 0x10, &int_stat)) {
		(void)bq_read_byte_addr(0x6f, 0x2b, &part);
		bq_sc8581_present = true;
		printf("battery(sc8581): detected @ 0x6f on gpio%u/%u: ctrl=%#x mode=%#x ovpgate=%#x int_stat=%#x part=%#x\n",
		    bq_sda_pin, bq_scl_pin, ctrl, mode, ovp_sts, int_stat, part);
		bq_sc8581_log_state_locked("boot");
	} else {
		printf("battery(sc8581): no ACK @ 0x6f on gpio%u/%u\n", bq_sda_pin, bq_scl_pin);
	}
	lck_mtx_unlock(&bq_i2c_lock);
}

static bool
bq_poll_once(void)
{
	uint16_t raw_soc = 0, raw_mv = 0, raw_cur = 0, raw_temp = 0;
	uint16_t raw_stat = 0, raw_rem = 0, raw_full = 0, raw_cyc = 0, raw_des = 0;

	lck_mtx_lock(&bq_i2c_lock);
	if (!bq_read_word(0x2c, &raw_soc) || !bq_read_word(0x08, &raw_mv)) {
		battery_failures++;
		bq_i2c_recover();
		lck_mtx_unlock(&bq_i2c_lock);
		return false;
	}
	if (raw_soc > 100 || raw_mv < 2500 || raw_mv > 5000) {
		battery_failures++;
		lck_mtx_unlock(&bq_i2c_lock);
		return false;
	}
	(void)bq_read_word(0x0c, &raw_cur);
	(void)bq_read_word(0x06, &raw_temp);
	(void)bq_read_word(0x0a, &raw_stat);
	(void)bq_read_word(0x10, &raw_rem);
	(void)bq_read_word(0x12, &raw_full);
	(void)bq_read_word(0x2a, &raw_cyc);
	(void)bq_read_word(0x3c, &raw_des);
	lck_mtx_unlock(&bq_i2c_lock);

	int16_t cur_ma = (int16_t)raw_cur;
	int32_t temp_c100 = (raw_temp >= 2300 && raw_temp <= 3600) ? ((int32_t)raw_temp * 10 - 27315) : 2500;
	bool dsg = (raw_stat & 0x0040u) != 0;
	bool fc  = (raw_stat & 0x0020u) != 0;
	bool charging = (cur_ma > 10) || (!dsg && raw_soc < 100);
	bool external = charging || (fc && cur_ma >= -5) || (!dsg && cur_ma >= 0);

	struct hakios_battery_state st;
	memset(&st, 0, sizeof(st));
	st.size = sizeof(st);
	st.percent_hundredths = (battery_shown_override <= 100 ? (int32_t)battery_shown_override : (int32_t)raw_soc) * 100;
	st.voltage_uv = (int32_t)raw_mv * 1000;
	st.current_ua = (int32_t)cur_ma * 1000;
	st.temperature_hundredths = temp_c100;
	st.present = 1;
	st.charge_uah = (int32_t)raw_rem * 1000;
	st.full_uah = (raw_full > 0 ? (int32_t)raw_full : (int32_t)bq_design_mah) * 1000;
	st.design_uah = (raw_des > 0 ? (int32_t)raw_des : (int32_t)bq_design_mah) * 1000;
	st.cycles = (int32_t)raw_cyc;

	lck_mtx_lock(&battery_report_lock);
	bq_apply_usb_overlay(&st, (int)cur_ma, (int)raw_soc, charging, external);
	bq_last_state = st;
	bq_has_last_state = true;
	lck_mtx_unlock(&battery_report_lock);

	battery_shown_tenths = st.percent_hundredths / 10;
	hakios_battery_report(&st);
	{
		uint64_t now_ns;
		absolutetime_to_nanoseconds(mach_absolute_time(), &now_ns);
		hakios_tl("tl: b at %llu shown %d mv %d ma %d c %d external %d\n", now_ns / 1000, battery_shown_tenths,
		    (int)raw_mv, (int)cur_ma, battery_temperature_c, st.external);
	}
	return true;
}

static void
bq_battery_thread(__unused void *parameter, __unused wait_result_t result)
{
	int last_ext = -1;

	bq_probe_sc8581_once();
	for (unsigned tick = 0;; tick++) {
		bool ok = bq_poll_once();
		(void)battery_quiet();
		int cur_ext = battery_charger_present ? 1 : 0;
		if (cur_ext != last_ext) {
			last_ext = cur_ext;
			if (tick > 0) {
				bq_sc8581_log_state(cur_ext ? "plug" : "unplug");
			}
		} else if (tick > 0 && tick % 6 == 0) {
			bq_sc8581_log_state("poll");
		}
		if (tick == 0 || tick % 12 == 0) {
			printf("battery(bq27z561): SOC=%d%%, V=%d mV, I=%d mA, T=%d C, charger=%d charging=%d, full=%d mAh, "
			    "cycles=%d (%s, %llu reads, %llu failed)\n",
			    battery_soc_percent, battery_voltage_mv, battery_current_ma, battery_temperature_c,
			    battery_charger_present, battery_charging, battery_full_uah / 1000, battery_cycles,
			    ok ? "ok" : "err", battery_updates, battery_failures);
		}
		delay_for_interval(5000, NSEC_PER_MSEC);
	}
}

void
hakios_battery_init(void)
{
	const struct hakios_board *board = hakios_board();
	uint32_t enabled = 0;
	uint64_t shared_pa = 0;
	vm_offset_t page;
	thread_t thread;

	if (!PE_parse_boot_argn("battery", &enabled, sizeof(enabled)) || !enabled) return;
	PE_parse_boot_argn("battery_shown", &battery_shown_override, sizeof(battery_shown_override));
	if (hakios_board_has(HAKIOS_HAS_BATTERY_BQ27Z561) && board != NULL && board->pins.tlmm != 0) {
		bq_sda_pin = board->battery_bq.sda;
		bq_scl_pin = board->battery_bq.scl;
		bq_i2c_addr = board->battery_bq.address;
		bq_design_mah = board->battery_bq.design_mah ? board->battery_bq.design_mah : 5000;
		bq_tlmm = ml_io_map(board->pins.tlmm, BQ_TLMM_SIZE);
		if (bq_tlmm == 0) {
			printf("battery(bq27z561): cannot map TLMM at %#x\n", board->pins.tlmm);
			return;
		}
		battery_source_bq = 1;
		bq_i2c_recover();
		printf("battery(bq27z561): polling TI BQ27Z561 @ 0x%02x (TLMM SDA=gpio%u SCL=gpio%u, design=%u mAh) every 5s\n",
		    bq_i2c_addr, bq_sda_pin, bq_scl_pin, bq_design_mah);
		if (kernel_thread_start(bq_battery_thread, NULL, &thread) == KERN_SUCCESS) thread_deallocate(thread);
		return;
	}
	if (!hakios_board_has(HAKIOS_HAS_BATTERY_UEFI)) return;
	/* battery_shared_pa=ADDRESS: the page the loader shares the charger's state in (the loader gives it) */
	if (!PE_parse_boot_argn("battery_shared_pa", &shared_pa, sizeof(shared_pa)) || shared_pa == 0) {
		printf("battery: xnuloader did not provide battery_shared_pa\n");
		return;
	}
	page = ml_io_map((vm_offset_t)(shared_pa & ~(LOADER_PAGE_SIZE - 1)), LOADER_PAGE_SIZE);
	shared_battery = (volatile struct loader_battery *)(page + (shared_pa & (LOADER_PAGE_SIZE - 1)));
	if (shared_battery->magic != LOADER_BATTERY_MAGIC || shared_battery->version != LOADER_BATTERY_VERSION ||
	    shared_battery->size < sizeof(struct loader_battery)) {
		printf("battery: bad xnuloader cache at %#llx (magic %#llx version %u size %u)\n", shared_pa,
		    shared_battery->magic, shared_battery->version, shared_battery->size);
		return;
	}
	printf("battery: Qualcomm UEFI cache at pa %#llx; polling every 5 seconds\n", shared_pa);
	if (kernel_thread_start(battery_thread, NULL, &thread) == KERN_SUCCESS) thread_deallocate(thread);
}
