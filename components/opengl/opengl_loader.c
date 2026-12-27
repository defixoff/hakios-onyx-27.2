/*
 * Enable OpenGL's loader (the tweak itself, 2026-11-13). Run 1 of the tweak: Geometry Dash died with SIGSEGV 117 ms after
 * its start, inside the tweak loader's dlopen of the tweak -- before a single line was written: in Mesa's own start-up or
 * the tweak's. There are no crash reports on this phone (osanalyticshelper does not run). So the tweak is now this small
 * dylib, linked to nothing of Mesa, which first takes SIGSEGV / SIGBUS / SIGILL / SIGTRAP / SIGABRT -- on a fault it writes
 * the registers and the frame-pointer chain, each address as library + symbol + offset (dladdr) -- and only then opens
 * the real one, /var/jb/usr/lib/EnableOpenGL/EnableOpenGLCore.dylib (EnableOpenGL.c + gl_osmesa.c + Mesa).
 * The handler stays for the game's life (a crash while it draws is said the same way) unless the game puts its own.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdbool.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/ucontext.h>
#include <unistd.h>

#define CORE "/hakios/lib/libhakios-openglcore.dylib"

static int log_fd = -1;

/* which half of this library the program took ("a64", "a64e"): told on the screen (2026-12-25: the arm64e one was empty) */
extern const struct mach_header_64 __dso_handle;

static const char *
half(void)
{
	return (__dso_handle.cpusubtype & 0xff) == 2 ? "a64e" : "a64";
}

static void
say(const char *format, ...)
{
	char line[512];
	va_list ap;
	int n = snprintf(line, sizeof(line), "EnableOpenGL[%s %d]: ", getprogname(), getpid());

	va_start(ap, format);
	if (vsnprintf(line + n, sizeof(line) - (size_t)n, format, ap) >= (int)(sizeof(line) - (size_t)n)) {
		line[sizeof(line) - 2] = '\n';
	}
	va_end(ap);
	(void)!write(log_fd, line, strlen(line));
}

static void
where(const char *what, uint64_t address)
{
	Dl_info info;

	if (address != 0 && dladdr((void *)address, &info) != 0 && info.dli_fname != NULL) {
		const char *file = strrchr(info.dli_fname, '/');

		file = file != NULL ? file + 1 : info.dli_fname;
		if (info.dli_sname != NULL) {
			say("  %s %#llx  %s  %s + %llu\n", what, (unsigned long long)address, file, info.dli_sname,
			    (unsigned long long)(address - (uint64_t)info.dli_saddr));
		} else {
			say("  %s %#llx  %s + %#llx\n", what, (unsigned long long)address, file,
			    (unsigned long long)(address - (uint64_t)info.dli_fbase));
		}
	} else {
		say("  %s %#llx\n", what, (unsigned long long)address);
	}
}

static void
crashed(int signal_number, siginfo_t *info, void *context)
{
	ucontext_t *uc = context;
	uint64_t pc = uc->uc_mcontext->__ss.__pc, lr = uc->uc_mcontext->__ss.__lr, fp = uc->uc_mcontext->__ss.__fp;

	say("CRASH: signal %d (%s), fault address %p\n", signal_number, strsignal(signal_number), info->si_addr);
	{
		/* (2026-12-25) short, for the line on the screen (fb_numbers=1) */
		Dl_info in = { 0 }, from = { 0 };
		const char *a = "?", *b = "?";

		if (dladdr((void *)pc, &in) != 0 && in.dli_fname != NULL) {
			a = strrchr(in.dli_fname, '/') != NULL ? strrchr(in.dli_fname, '/') + 1 : in.dli_fname;
		}
		if (dladdr((void *)lr, &from) != 0 && from.dli_fname != NULL) {
			b = strrchr(from.dli_fname, '/') != NULL ? strrchr(from.dli_fname, '/') + 1 : from.dli_fname;
		}
		say("gl-note: S%d %.14s+%llx %.14s+%llx\n", signal_number, a, (unsigned long long)(pc - (uint64_t)in.dli_fbase), b,
		    (unsigned long long)(lr - (uint64_t)from.dli_fbase));
	}
	where("pc", pc);
	where("lr", lr);
	for (int i = 0; i < 24 && fp != 0 && (fp & 7) == 0 && fp > 0x100000000ULL; i++) {
		uint64_t next = ((uint64_t *)fp)[0], ret = ((uint64_t *)fp)[1];

		where("<-", ret);
		if (next <= fp) {
			break;
		}
		fp = next;
	}
	for (int r = 0; r < 4; r++) {
		say("  x%d %#llx\n", r, (unsigned long long)uc->uc_mcontext->__ss.__x[r]);
	}
	signal(signal_number, SIG_DFL);         /* (back from here, the instruction faults again: the default kills) */
}

static void
open_core(void)
{
	void *core;

	say("loader: opening %s\n", CORE);
	if ((core = dlopen(CORE, RTLD_NOW | RTLD_GLOBAL)) == NULL) {
		const char *why = dlerror(), *symbol = why != NULL ? strstr(why, "not found") : NULL;

		say("loader: %s\n", why);
		say("gl-note: NO CORE %s %.60s\n", half(), symbol != NULL && symbol - why > 30 ? symbol - 30 : why);
		return;
	}
	say("loader: the core is open\n");
	say("gl-note: asks nothing yet, core %s\n", half());
}

/*
 * (2026-12-24) Every application the owner installed ("@installed" in inject.conf), not the four named ones alone: a game of
 * another name (Geometry Dash Lite, say) made an EAGLContext, whose driver iOS does not have here, and crashed. Most
 * applications link OpenGLES and never use it, so in those nothing is opened, and no signal taken, until the first
 * EAGLContext is made: +alloc and +allocWithZone: of that class alone are ours, open the core once -- its constructor
 * takes the class's methods over -- and go on as NSObject's. Boot-arg gl_apps=0: only the named ones, as before.
 */
static void
open_core_once(void)
{
	static pthread_once_t once = PTHREAD_ONCE_INIT;

	pthread_once(&once, open_core);
}

static id
lazy_alloc(id self, SEL selector)
{
	struct objc_super super = { self, class_getSuperclass(object_getClass((id)objc_getClass("EAGLContext"))) };

	open_core_once();
	return ((id (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
}

static id
lazy_allocWithZone(id self, SEL selector, void *zone)
{
	struct objc_super super = { self, class_getSuperclass(object_getClass((id)objc_getClass("EAGLContext"))) };

	open_core_once();
	return ((id (*)(struct objc_super *, SEL, void *))objc_msgSendSuper)(&super, selector, zone);
}

static bool
named(void)
{
	/* (the ones it was made for: opened at the start, with the crash handler, as always) */
	static const char *const names[] = { "GeometryJump", "minecraftpe", "jetpack", "SystemCheck" };

	for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (strcmp(getprogname(), names[i]) == 0) {
			return true;
		}
	}
	return false;
}

static void
load_when_asked(void)
{
	char arguments[1024] = "";
	size_t size = sizeof(arguments) - 1;
	Class class = objc_getClass("EAGLContext"), meta;

	if (class == Nil || (sysctlbyname("kern.bootargs", arguments, &size, NULL, 0) == 0 &&
	    strstr(arguments, "gl_apps=0") != NULL)) {
		return;
	}
	meta = object_getClass((id)class);
	if (!class_addMethod(meta, sel_registerName("alloc"), (IMP)lazy_alloc, "@@:") ||
	    !class_addMethod(meta, sel_registerName("allocWithZone:"), (IMP)lazy_allocWithZone, "@@:^v")) {
		say("loader: EAGLContext has a +alloc of its own: OpenGL ES is opened now\n");
		open_core_once();
	}
}

/*
 * (2026-12-25) More than 60 frames a second. iOS holds an application to 60 on a phone unless its Info.plist has
 * CADisableMinimumFrameDurationOnPhone; QuartzCore looks once, in the main bundle's dictionary in memory
 * (CADeviceDisableMinimumFrameDurationOnPhone), when the first frame is made. So the key is put there before. How often the
 * application then draws is its own to say. Two games are named: what they ask of CADisplayLink is told on the screen
 * ("gl-note", fb_numbers=1), and 31 to 119 becomes 120. Boot-args app_hz=0: none of this; app_hz=1: the key and the telling alone;
 * app_hz=3: Minecraft raised too (it has a setting of its own).
 */
struct rates {                          /* CAFrameRateRange */
	float least, most, wanted;
};
static int app_hz = 2;
static void (*was_range)(id, SEL, struct rates);
static void (*was_fps)(id, SEL, long);
static void (*was_interval)(id, SEL, long);

static bool
raised(float asked)
{
	return app_hz >= 2 && asked > 30 && asked < 120;
}

static void
tell_asked(const char *how, int a, int b, int c)
{
	static int last[3] = { -1, -1, -1 }, told;

	if (told < 12 && (a != last[0] || b != last[1] || c != last[2])) {
		told++;
		last[0] = a;
		last[1] = b;
		last[2] = c;
		say("gl-note: asks %s %d %d %d%s\n", how, a, b, c, app_hz >= 2 ? " (up to 120)" : "");
	}
}

static void
my_range(id self, SEL selector, struct rates r)
{
	tell_asked("range", (int)r.least, (int)r.most, (int)r.wanted);
	if (raised(r.most)) {
		r.most = r.wanted = 120;
	} else if (r.most >= 120 && raised(r.wanted)) {
		r.wanted = 120;
	}
	was_range(self, selector, r);
}

static void
my_fps(id self, SEL selector, long fps)
{
	tell_asked("fps", (int)fps, 0, 0);
	was_fps(self, selector, raised((float)fps) ? 120 : fps);
}

/* (the old way: every Nth refresh of a screen counted as 60 a second; 1 of it is 60) */
static void
my_interval(id self, SEL selector, long interval)
{
	SEL fps = sel_registerName("setPreferredFramesPerSecond:");

	tell_asked("interval", (int)interval, 0, 0);
	if (interval == 1 && app_hz >= 2 && was_fps != NULL) {
		was_fps(self, fps, 120);
		return;
	}
	was_interval(self, selector, interval);
}

static void *
take_over(Class class, const char *name, IMP ours)
{
	Method m = class != Nil ? class_getInstanceMethod(class, sel_registerName(name)) : NULL;

	return m != NULL ? (void *)method_setImplementation(m, ours) : NULL;
}

static void
more_frames(void)
{
	const char *name = getprogname();
	char arguments[1024] = "";
	size_t size = sizeof(arguments) - 1;
	const char *at;
	CFBundleRef bundle;
	CFDictionaryRef info;

	if (sysctlbyname("kern.bootargs", arguments, &size, NULL, 0) == 0 && (at = strstr(arguments, "app_hz=")) != NULL) {
		app_hz = atoi(at + 7);
	}
	if (app_hz <= 0 || strcmp(name, "SystemCheck") == 0) {
		return;
	}
	if ((bundle = CFBundleGetMainBundle()) != NULL && (info = CFBundleGetInfoDictionary(bundle)) != NULL &&
	    CFDictionaryGetValue(info, CFSTR("CADisableMinimumFrameDurationOnPhone")) == NULL) {
		/* (CFBundle makes it mutable and adds keys of its own to it) */
		CFDictionarySetValue((CFMutableDictionaryRef)info, CFSTR("CADisableMinimumFrameDurationOnPhone"), kCFBooleanTrue);
	}
	if (strcmp(name, "GeometryJump") == 0 || strcmp(name, "minecraftpe") == 0) {
		Class link = objc_getClass("CADisplayLink");

		if (app_hz == 2 && strcmp(name, "minecraftpe") == 0) {
			app_hz = 1;             /* (it has a frame rate setting of its own; app_hz=3: raised too) */
		}

		was_range = (void (*)(id, SEL, struct rates))take_over(link, "setPreferredFrameRateRange:", (IMP)my_range);
		was_fps = (void (*)(id, SEL, long))take_over(link, "setPreferredFramesPerSecond:", (IMP)my_fps);
		was_interval = (void (*)(id, SEL, long))take_over(link, "setFrameInterval:", (IMP)my_interval);
	}
}

__attribute__((constructor)) static void
load(void)
{
	static const int signals[] = { SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGABRT };
	struct sigaction action;
	struct stat err, null;

	log_fd = 2;
	if (fstat(2, &err) == 0 && stat("/dev/null", &null) == 0 && S_ISCHR(err.st_mode) && err.st_rdev == null.st_rdev) {
		int console = open("/dev/console", O_WRONLY | O_NOCTTY);

		if (console >= 0) {
			log_fd = console;
		}
	}
	if (!named()) {
		more_frames();
		load_when_asked();
		return;
	}
	memset(&action, 0, sizeof(action));
	action.sa_sigaction = crashed;
	action.sa_flags = SA_SIGINFO | SA_RESETHAND;
	sigemptyset(&action.sa_mask);
	for (unsigned i = 0; i < sizeof(signals) / sizeof(signals[0]); i++) {
		sigaction(signals[i], &action, NULL);
	}
	say("loader: crash handler in\n");
	more_frames();
	open_core();
}
