/*
 * Adreno 8xx (gen8_6_0, Adreno 825 on SM8735) backend for drivers/board/adreno.c.
 * Dispatched when the active board lists feature "gpu-a8xx" (HAKIOS_HAS_GPU_A8XX).
 */
#ifndef HAKIOS_ADRENO_A8XX_H
#define HAKIOS_ADRENO_A8XX_H

#include <stdbool.h>
#include <stdint.h>

#if defined(KERNEL) && !defined(FAKEKERNEL_H)
void hakios_a8xx_init(void);
void hakios_a8xx_quiesce(void);
void hakios_a8xx_stop(void);
void hakios_a8xx_gpu_stop(void);
bool hakios_a8xx_gpu_ready(void);
bool hakios_a8xx_gpu_parameter(uint32_t which, uint64_t *value);
uint64_t hakios_a8xx_gpu_address(uint64_t size);
void hakios_a8xx_gpu_address_free(uint64_t address, uint64_t size);
bool hakios_a8xx_gpu_map(uint64_t address, uint64_t phys, bool read_only);
bool hakios_a8xx_gpu_map_range(uint64_t address, uint64_t phys, uint64_t size, bool read_only, bool uncached);
void hakios_a8xx_gpu_mapped(void);
bool hakios_a8xx_gpu_unmap(uint64_t address, uint64_t size);
void hakios_a8xx_gpu_to_memory(void *start, uint64_t size);
bool hakios_a8xx_gpu_done(uint32_t fence);
void hakios_a8xx_gpu_wait_event(uint32_t fence, uint32_t poll_us);
uint32_t hakios_a8xx_gpu_last(void);
void hakios_a8xx_gpu_worked(uint64_t *microseconds, uint32_t *submissions, uint32_t by[7]);
uint32_t hakios_a8xx_gpu_submit(const uint64_t *addresses, const uint32_t *words, uint32_t count);
void hakios_a8xx_gpu_report(const char *why);
bool hakios_a8xx_gpu_recover(void);
uint32_t hakios_a8xx_core_mhz(void);
bool hakios_a8xx_is_busy(void);
#else
static inline void hakios_a8xx_init(void) {}
static inline void hakios_a8xx_quiesce(void) {}
static inline void hakios_a8xx_stop(void) {}
static inline void hakios_a8xx_gpu_stop(void) {}
static inline bool hakios_a8xx_gpu_ready(void) { return false; }
static inline bool hakios_a8xx_gpu_parameter(uint32_t which, uint64_t *value) { (void)which; (void)value; return false; }
static inline uint64_t hakios_a8xx_gpu_address(uint64_t size) { (void)size; return 0; }
static inline void hakios_a8xx_gpu_address_free(uint64_t address, uint64_t size) { (void)address; (void)size; }
static inline bool hakios_a8xx_gpu_map(uint64_t address, uint64_t phys, bool read_only) { (void)address; (void)phys; (void)read_only; return false; }
static inline bool hakios_a8xx_gpu_map_range(uint64_t address, uint64_t phys, uint64_t size, bool read_only, bool uncached) {
	(void)address; (void)phys; (void)size; (void)read_only; (void)uncached; return false;
}
static inline void hakios_a8xx_gpu_mapped(void) {}
static inline bool hakios_a8xx_gpu_unmap(uint64_t address, uint64_t size) { (void)address; (void)size; return false; }
static inline void hakios_a8xx_gpu_to_memory(void *start, uint64_t size) { (void)start; (void)size; }
static inline bool hakios_a8xx_gpu_done(uint32_t fence) { (void)fence; return true; }
static inline void hakios_a8xx_gpu_wait_event(uint32_t fence, uint32_t poll_us) { (void)fence; (void)poll_us; }
static inline uint32_t hakios_a8xx_gpu_last(void) { return 0; }
static inline void hakios_a8xx_gpu_worked(uint64_t *microseconds, uint32_t *submissions, uint32_t by[7]) {
	(void)microseconds; (void)submissions; (void)by;
}
static inline uint32_t hakios_a8xx_gpu_submit(const uint64_t *addresses, const uint32_t *words, uint32_t count) {
	(void)addresses; (void)words; (void)count; return 0;
}
static inline void hakios_a8xx_gpu_report(const char *why) { (void)why; }
static inline bool hakios_a8xx_gpu_recover(void) { return false; }
static inline uint32_t hakios_a8xx_core_mhz(void) { return 0; }
static inline bool hakios_a8xx_is_busy(void) { return false; }
#endif

#endif /* HAKIOS_ADRENO_A8XX_H */
