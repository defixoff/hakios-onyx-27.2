// libhakios-aegir.mm: Fix AegirPoster crash (CAMetalLayerInvalid: unsupported extended range format)
// by clamping extended-range MTLPixelFormat values to MTLPixelFormatBGRA8Unorm (80) and
// disabling wantsExtendedDynamicRangeContent on CAMetalLayer.
#import <Foundation/Foundation.h>
#import <objc/message.h>
#import <objc/runtime.h>

static void (*orig_set_pf)(id, SEL, NSUInteger);
static void
hook_set_pf(id self, SEL _cmd, NSUInteger pf)
{
	// Clamp extended-range / 10-bit XR / RGBA16Float formats to BGRA8Unorm (80)
	if (pf == 115 || pf == 550 || pf == 552 || pf == 553 || pf == 554 || pf == 555 || pf == 90 || pf == 91 || pf == 92 || pf == 93) {
		pf = 80; // MTLPixelFormatBGRA8Unorm
	}
	if (orig_set_pf) orig_set_pf(self, _cmd, pf);
}

static void (*orig_set_edr)(id, SEL, BOOL);
static void
hook_set_edr(id self, SEL _cmd, BOOL edr)
{
	(void)edr;
	if (orig_set_edr) orig_set_edr(self, _cmd, NO);
}

__attribute__((constructor))
static void
hakios_aegir_init(void)
{
	Class cls = objc_getClass("CAMetalLayer");
	if (cls == Nil) return;
	Method m1 = class_getInstanceMethod(cls, sel_registerName("setPixelFormat:"));
	if (m1) {
		orig_set_pf = (void (*)(id, SEL, NSUInteger))method_getImplementation(m1);
		method_setImplementation(m1, (IMP)hook_set_pf);
	}
	Method m2 = class_getInstanceMethod(cls, sel_registerName("setWantsExtendedDynamicRangeContent:"));
	if (m2) {
		orig_set_edr = (void (*)(id, SEL, BOOL))method_getImplementation(m2);
		method_setImplementation(m2, (IMP)hook_set_edr);
	}
}
