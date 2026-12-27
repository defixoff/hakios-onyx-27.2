/*
 * camera_sm8735.c: SM8735 (onyx / tuna) camera subsystem bring-up.
 * Board feature: "camera-sm8735"; boot-args:
 *   cam8=1       read-only hardware probe (TLMM pins, cmd_db VRM rails, GCC/MCLKCC/CAMCC)
 *   cam8=2       power-up, MCLK toggle check, Chip ID read & I2C scan for all 3 sensors, clean power-down
 *   cam8=3       + GCC AXI, TITAN_TOP_GDSC, CAMCC IFE-lite/CSIPHY clocks and HW_VERSION reads
 *   cam8=4       + TPG13 -> CSID-lite0 -> IFE-lite0 -> RAM capture over APPS SMMU (stream 0x1c00)
 *   cam8=5       + OV20B40 front single-frame capture (2592x1944 RAW10 -> CSIPHY4 -> CSID-lite0 -> IFE-lite0 -> RAM)
 *   cam8=6       + OV20B40 front continuous ping-pong streaming + auto-exposure loop (cam8_secs, cam8_target)
 *   cam8=7       + /dev/hakios-camera for iOS (or cam=5: on-demand 4-buffer stream for cameracaptured / Camera.app)
 *   cam8_only=N  optional: probe only sensor slot N (0=wide IMX882, 1=front OV20B40, 2=ultra OV08F)
 *   cam8_delay=S seconds to wait after boot before probing (default 20, unused for cam8=7 on-demand)
 *   cam8_bayer=N Bayer order for /dev/hakios-camera (0=RGGB, 1=GRBG, 2=GBRG, 3=BGGR; default 3=BGGR for OV20B40)
 *   cam8_flip=N  upside_down flag for /dev/hakios-camera (0 or 1; default 1 for front OV20B40)
 *
 * Verified hardware map from live onyx-live.dts, gcc-tuna.ko, cambistmclkcc-tuna.ko, camcc-tuna.ko,
 * dmesg_cam.txt, regulator_summary.txt, and com.qti.sensormodule.onyx_*.bin:
 *   TLMM          0x0f100000
 *   GCC           0x00100000 (CAMERA_AHB=0x26004, HF_AXI=0x26014, SF_AXI=0x26024, XO=0x26034, MCLK_AHB=0xa0004)
 *   CAMBISTMCLKCC 0x01760000 (size 0x6000, MCLKn RCG=0x4000+0x1c*n, CBCR=+0x18)
 *   CAMCC         0x0ade0000 (size 0x20000, TITAN_TOP_GDSCR=0x1134c)
 *   CAM_CPAS      0x0ac04000
 *   CSID/IFE_LITE 0x0ad6d000 (csid-lite975 / vfe-lite975)
 *   TPG13         0x0ad8b000
 *   CSIPHY0..4    0x0ada9000 + 0x2000 * n
 *   Sensors:
 *     slot 0 (wide  IMX882):  CCI1 M0 gpio74/75, addr 0x10, reg16 0x0016 -> 0x8202, MCLK3=gpio67, RESET=gpio180,
 *                             BOB=bobb1(3008mV), VIO=ldon4(1800mV), VDIG=ldon1(1104mV), VANA=gpio123(active-high)
 *     slot 1 (front OV20B40): I2C8    gpio0/1,   addr 0x10, reg16 0x300b -> 0x2042, MCLK4=gpio68, RESET=gpio3,
 *                             BOB=bobb1(3008mV), VANA=ldon6(2800mV), VIO=ldon5(1800mV), VDIG=ldon2(1250mV)
 *     slot 2 (ultra OV08F):   CCI0 M1 gpio72/73, addr 0x36, reg8  0x00   -> 0x5608, MCLK1=gpio65, RESET=gpio28,
 *                             BOB=bobb1(3008mV), VIO=ldon4(1800mV), VDIG=ldog1(1230mV), VANA=ldon7(2850mV)
 */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>
#include <sys/systm.h>
#include <sys/conf.h>
#include <sys/uio.h>
#include <sys/errno.h>
#include <sys/proc.h>
#include <miscfs/devfs/devfs.h>
#include <sys/board/camera.h>
#include <stdarg.h>

#include "kernel.h"
#include "board.h"
extern void hakios_rpmh_lock(void);
extern void hakios_rpmh_unlock(void);
extern lck_mtx_t hakios_smmu_lock;
extern void flush_dcache64(addr64_t addr, unsigned count, int phys);
#include "cmd_db.h"
#include "log.h"
#include "smmu.h"
#include "cache.h"

HAKIOS_DEFINE_SAY(true)

#include "mmio.h"
#include "time.h"
#include "rpmh.h"

#define TLMM_PHYS               (hakios_board()->pins.tlmm)
#define GCC_PHYS                (hakios_board()->clocks.gcc)
#define CMD_DB_PHYS             (hakios_board()->rpmh.cmd_db)
#define MCLKCC_PHYS             0x01760000UL
#define MCLKCC_SIZE             0x6000UL
#define CAMCC_PHYS              0x0ade0000UL
#define CAMCC_SIZE              0x20000UL
#define CPAS_PHYS               0x0ac04000UL
#define CSID_LITE0_PHYS         0x0ad6d000UL
#define TPG13_PHYS              0x0ad8b000UL
#define CSIPHY0_PHYS            0x0ada9000UL

/* Verified GCC offsets from gcc-tuna.ko */
#define GCC_CAMERA_AHB          0x26004u
#define GCC_CAMERA_HF_AXI       0x26014u
#define GCC_CAMERA_SF_AXI       0x26024u
#define GCC_CAMERA_XO           0x26034u
#define GCC_CAM_BIST_MCLK_AHB   0xa0004u

/* Verified CAMBISTMCLKCC offsets from cambistmclkcc-tuna.ko */
#define MCLK_CMD(n)             (0x4000u + 0x1cu * (n))
#define MCLK_CFG(n)             (0x4004u + 0x1cu * (n))
#define MCLK_CBCR(n)            (0x4018u + 0x1cu * (n))

/* Verified CAMCC offsets from camcc-tuna.ko & onyx-live.dts */
#define CAMCC_TITAN_TOP_GDSCR   0x1134cu
#define CAMCC_TITAN_TOP_CFG     0x11350u
#define CAMCC_CORE_AHB          0x11360u
#define CAMCC_GDSC_CLK          0x1137cu
#define CAMCC_SLEEP_CLK         0x11398u
#define CAMCC_TOP_FAST_AHB      0x1139cu
#define CAMCC_TOP_AHB           0x113acu
#define CAMCC_DRV_XO            0x113c0u
#define CAMCC_DRV_AHB           0x113c4u
#define CAMCC_SLOW_AHB_RCG      0x10100u
#define CAMCC_FAST_AHB_RCG      0x100dcu
#define CAMCC_CAMNOC_RT_RCG     0x112e8u
#define CAMCC_CAMNOC_RT_AXI     0x11300u
#define CAMCC_CAMNOC_NRT_AXI    0x11310u
#define CAMCC_CAMNOC_DCD_XO     0x11320u
#define CAMCC_IFE_LITE_RCG      0x11150u
#define CAMCC_IFE_LITE_CBCR     0x11168u
#define CAMCC_IFE_LITE_RT_NOC   0x11178u
#define CAMCC_IFE_LITE_CSID_RCG 0x1117cu
#define CAMCC_IFE_LITE_CSID     0x11194u
#define CAMCC_IFE_LITE_CPHY_RX  0x111a4u
#define CAMCC_IFE_LITE_AHB      0x111a8u
#define CAMCC_CPHY_RX_RCG       0x11068u
#define CAMCC_CSI0PHYTIMER_RCG  0x10000u
#define CAMCC_CSI0PHYTIMER_CBCR 0x10018u
#define CAMCC_CSIPHY0_CBCR      0x1001cu
#define CAMCC_CSID_CSIPHY_RX    0x10020u
#define CAMCC_CSIPHY2_CBCR      0x10060u
#define CAMCC_CSI3PHYTIMER_RCG  0x10064u
#define CAMCC_CSI3PHYTIMER_CBCR 0x1007cu
#define CAMCC_CSIPHY3_CBCR      0x10080u
#define CAMCC_CSI4PHYTIMER_RCG  0x10084u
#define CAMCC_CSI4PHYTIMER_CBCR 0x1009cu
#define CAMCC_CSIPHY4_CBCR      0x100a0u
#define CAMCC_QDSS_DEBUG_XO     0x11348u
#define CPAS_AON_CAM_SEL0       0x1e0u

/* CSIPHY v2.2.1 (qcom,csiphy-v2.2.1 @ 0x0ada9000 + 0x2000 * n) */
#define CSIPHY_SIZE             0x2000UL
#define PHY_RESET               0x1000u
#define PHY_LANE_ENABLE         0x1014u
#define PHY_IRQ_CLEAR_CMD       0x1028u
#define PHY_IRQ_CLEAR0          0x1058u
#define PHY_IRQ_STATUS0         0x10b0u
#define PHY_COMMON_STATUS       0x10fcu

/* CAMCC PLL0 (lucid_evo, 1200 MHz, verified from camcc-tuna.ko) */
#define CAMCC_PLL_MODE          0x00u
#define CAMCC_PLL_OPMODE        0x04u
#define CAMCC_PLL_L             0x10u
#define CAMCC_PLL_ALPHA         0x14u
#define CAMCC_PLL_USER_CTL      0x18u
#define CAMCC_PLL_USER_CTL_U    0x1cu
#define CAMCC_PLL_CONFIG_CTL    0x20u
#define CAMCC_PLL_CONFIG_CTL_U  0x24u
#define CAMCC_PLL_CONFIG_CTL_U1 0x28u
#define CAMCC_PLL_TEST_CTL      0x2cu
#define CAMCC_PLL_TEST_CTL_U    0x30u
#define CAMCC_PLL_OUTCTRL       (1u << 0)
#define CAMCC_PLL_RESET_N       (1u << 2)
#define CAMCC_PLL_LOCK_DET      (1u << 31)

/*
 * Verified SM8735 csid-lite975 & vfe-lite975 offsets inside 0x0ad6d000 (size 0x2800),
 * extracted directly from onyx camera.ko (cam_ife_csid_lite_975_reg_info & cam_vfe_lite97x_hw_info).
 */
#define CSID_LITE0_SIZE         0x3000UL
#define CSID_HW_VERSION         0x000u
#define CSID_RESET_CFG          0x00cu
#define CSID_RESET_CMD          0x010u
#define CSID_IRQ_CMD            0x014u
#define CSID_RUP_AUP_CMD        0x018u  /* unified RUP/AUP: RDI0 = 0x00100010 (bit 4 RUP | bit 20 AUP) */
#define CSID_RDI0_RUP_AUP_MASK  0x00100010u
#define CSID_TOP_IRQ_STATUS     0x07cu
#define CSID_TOP_IRQ_MASK       0x080u
#define CSID_TOP_IRQ_CLEAR      0x084u
#define CSID_RX_IRQ_STATUS      0x09cu
#define CSID_RX_IRQ_MASK        0x0a0u
#define CSID_RX_IRQ_CLEAR       0x0a4u
#define CSID_RDI0_IRQ_STATUS    0x0ecu
#define CSID_RDI0_IRQ_MASK      0x0f0u
#define CSID_RDI0_IRQ_CLEAR     0x0f4u
#define CSID_RX_CFG0            0x200u
#define CSID_RX_CFG1            0x204u
#define CSID_RX_CAPTURE_CTRL    0x208u
#define CSID_RX_UNMAP_HDR_0     0x210u
#define CSID_RX_SHORT_PKT_0     0x218u
#define CSID_RX_SHORT_PKT_1     0x21cu
#define CSID_RX_LONG_PKT_0      0x220u
#define CSID_RX_CPHY_HDR        0x22cu
#define CSID_RX_LANE0_MISR      0x230u
#define CSID_RX_TOTAL_PKTS      0x240u
#define CSID_RX_TOTAL_CRC_ERR   0x248u
#define CSID_RDI0_CFG0          0x500u
#define CSID_RDI0_CTRL          0x504u
#define CSID_RDI0_DEBUG_CAMIF0  0x53cu
#define CSID_RDI0_HALT_STATUS   0x568u
#define CSID_RDI0_FMT_MEASURE0  0x588u

/* IFE-lite0 (vfe-lite975 / vfe_lite98x) inside 0x0ad6d000 */
#define IFE_TOP                 0x1000u
#define IFE_TOP_IRQ_STATUS0     0x01cu
#define IFE_TOP_IRQ_MASK0       0x024u
#define IFE_TOP_IRQ_CLEAR0      0x02cu
#define IFE_TOP_IRQ_CMD         0x034u
#define IFE_TOP_DIAG_FRM_CNT    0x050u

#define IFE_BUS                 0x1200u
#define IFE_BUS_IRQ_MASK0       0x018u
#define IFE_BUS_IRQ_CLEAR0      0x020u
#define IFE_BUS_IRQ_STATUS0     0x028u
#define IFE_BUS_IRQ_CMD         0x030u
#define IFE_BUS_OVERFLOW_CLEAR  0x060u
#define IFE_BUS_VIOLATION       0x064u
#define IFE_BUS_OVERFLOW        0x068u
#define IFE_BUS_SIZE_VIOLATION  0x070u

#define IFE_WM0                 0x1700u /* IFE_BUS + 0x500 */
#define WM_CFG                  0x000u
#define WM_IMAGE_ADDR           0x004u
#define WM_FRAME_INCR           0x008u
#define WM_IMAGE_CFG0           0x00cu
#define WM_IMAGE_CFG1           0x010u
#define WM_IMAGE_CFG2           0x014u
#define WM_PACKER_CFG           0x018u
#define WM_IRQ_SUBSAMPLE_PERIOD 0x030u
#define WM_IRQ_SUBSAMPLE_PATTERN 0x034u
#define WM_MMU_PREFETCH_CFG     0x060u
#define WM_MMU_PREFETCH_MAX     0x064u
#define WM_ADDR_CFG             0x070u
#define WM_DEBUG_STATUS_0       0x080u
#define WM_ADDR_STATUS_0        0x090u

/* TPG 1.4 (qcom,cam-tpg104 @ 0x0ad8b000) */
#define TPG_HW_VERSION          0x000u
#define TPG_HW_STATUS           0x004u
#define TPG_CTRL                0x064u
#define TPG_VC0_CFG0            0x068u
#define TPG_VC0_LFSR_SEED       0x06cu
#define TPG_VC0_HBI             0x070u
#define TPG_VC0_VBI             0x074u
#define TPG_VC0_COLOR_BARS      0x078u
#define TPG_VC0_DT0_CFG0        0x07cu
#define TPG_VC0_DT0_CFG1        0x080u
#define TPG_VC0_DT0_CFG2        0x084u
#define TPG_VC0_THROTTLE        0x0acu
#define TPG_TOP_IRQ_STATUS      0x1e0u
#define TPG_TOP_IRQ_MASK        0x1e4u
#define TPG_TOP_IRQ_CLEAR       0x1e8u
#define TPG_IRQ_CMD             0x1f0u
#define TPG_CTRL_CMD            0x1f4u

/* Stage 4 TPG capture parameters & SMMU (msm_cam_smmu_ife: stream 0x1c00, expanded_memory) */
#define CAM_IFE_STREAM          0x1c00u
#define CAM_IFE_IOVA            0x3c000000ULL
#define CAM_IFE_BYTES           (1u << 20)
#define CAM_IFE_FILL            0x5au
#define CAM_SMMU_SCTLR_ON       (1u << 0 | 1u << 1 | 1u << 2 | 1u << 5 | 1u << 8 | 1u << 12)
#define CAM_SMMU_PTE            (3ull | (1ull << 6) | (3ull << 8) | (1ull << 10) | (1ull << 11))
#define TP_W                    640u
#define TP_H                    480u
#define TP_LINE                 (TP_W * 5u / 4u)        /* RAW10 packed: 800 bytes/line */
#define TP_FRAME                (TP_LINE * TP_H)        /* 384000 bytes */
#define TP_DT                   0x2bu                   /* RAW10 */
#define TP_FRAMES               4u

/* Stage 5+: Front OV20B40 (2592x1944 D-PHY 4-lane) & Rear Wide IMX882 (4096x3072 C-PHY 3-trio) */
#include "camera_sm8735_ov20b40_front.h"
#include "camera_sm8735_imx882_wide.h"
#define SN5_W                   2592u
#define SN5_H                   1944u
#define SN5_LINE                (SN5_W * 5u / 4u)       /* RAW10 packed: 3240 bytes/line */
#define SN5_STRIDE              ((SN5_LINE + 15u) & ~15u) /* 3248 bytes (16B aligned for PLAIN128) */
#define SN5_FRAME               (SN5_STRIDE * SN5_H)    /* 6314112 bytes (~6.02 MiB) */
#define IMX_W                   4096u
#define IMX_H                   3072u
#define IMX_LINE                (IMX_W * 5u / 4u)       /* RAW10 packed: 5120 bytes/line */
#define IMX_STRIDE              ((IMX_LINE + 15u) & ~15u) /* 5120 bytes (already 16B aligned) */
#define IMX_FRAME               (IMX_STRIDE * IMX_H)    /* 15728640 bytes (15.0 MiB) */
#define SN5_SLOT_BYTES          (16u << 20)             /* 16 MiB per frame slot (8 x 2 MiB SMMU L3 slots) */
#define SN5_BUF_BYTES           SN5_SLOT_BYTES
#define SN6_NBUF                2u                      /* ping-pong double buffering for stage 6 */
#define SN7_NBUF                4u                      /* 4-buffer ring for stage 7 (/dev/hakios-camera) */
#define SN5_DT                  0x2bu                   /* RAW10 */
#define CAM8_IOS_WIDE_ID        1u                      /* IMX882 rear wide sensor ID in /dev/hakios-camera */
#define CAM8_IOS_FRONT_ID       2u                      /* OV20B40 front sensor ID in /dev/hakios-camera */

/* OV20B40 AE parameters verified from ov20b40_front_2592x1944 & com.qti.sensor.onyx_sunny_ov20b40_front_ii.so */
#define OV20B40_VTS_MIN         3333u                   /* 0x0d05 (~30 fps) */
#define OV20B40_VTS_MAX         10000u                  /* ~10 fps dark-scene floor */
#define OV20B40_MARGIN          20u
#define OV20B40_EXP_INIT        512u                    /* 0x000200 from mode table */
#define OV20B40_GAIN_UNITY      0x0100u                 /* 1.0x (8.8 fixed point) */
#define OV20B40_GAIN_INIT       0x0400u                 /* 4.0x from mode table */
#define OV20B40_GAIN_MAX        0x0ff0u                 /* 15.9375x max analog gain */

/* IMX882 AE parameters verified from imx882_wide_4096x3072 (mode 2) & com.qti.sensor.onyx_ofilm_imx882_wide_i.so */
#define IMX882_VTS_MIN          3900u                   /* 0x0f3c (~30 fps) */
#define IMX882_VTS_MAX          11700u                  /* ~10 fps dark-scene floor */
#define IMX882_MARGIN           48u
#define IMX882_EXP_INIT         1000u                   /* 0x03e8 from mode 2 table */
#define IMX882_GAIN_UNITY       256u                    /* 1.0x linear (converted to Sony 16384 - 16384/g) */
#define IMX882_GAIN_INIT        384u                    /* 1.5x initial gain */
#define IMX882_GAIN_MAX         4096u                   /* 16.0x max analog gain (Sony reg 0x3c00) */

struct cam8_sensor_cfg {
	uint32_t ios_id;
	const char *name;
	const char *chip;
	uint16_t w, h;
	uint32_t line, stride, frame;
	uint32_t vts_min, vts_max, margin, exp_init;
	uint32_t gain_unity, gain_init, gain_max;
	uint8_t bayer;
	uint8_t upside_down;
	bool cphy;
};

static vm_offset_t tlmm_base;
#define HAKIOS_TLMM             tlmm_base
#include "tlmm.h"
#include "i2c_gpio.h"

static uint32_t cam8_level;
static uint32_t cam8_delay_s = 20;
static uint32_t cam8_only = 0xffffffffu;
static uint32_t cam8_bayer = 3u;
static uint32_t cam8_flip = 1u;
static uint32_t cam8_wide_bayer = 3u;
static uint32_t cam8_wide_flip = 0u;
static uint32_t cam8_default_cam = CAM8_IOS_WIDE_ID;
static volatile bool cam8_leaving;
static volatile vm_offset_t cam8_active_lite;
static volatile uint32_t cam8_sensor_want = CAM8_IOS_WIDE_ID;
static volatile uint32_t cam8_sensor_cur = CAM8_IOS_WIDE_ID;

static inline void
cam8_pin_cfg(unsigned pin, uint32_t cfg)
{
	uint32_t cur = rd(GPIO_CFG(pin));
	if (cur & (1u << 11)) {
		cfg |= (1u << 12); /* EGPIO_ENABLE: hand EGPIO-capable pad to APPS TLMM */
	}
	wr(GPIO_CFG(pin), cfg);
}

static inline void
cam8_pin_out(unsigned pin, bool high)
{
	wr(GPIO_IO(pin), high ? 2u : 0u);
	cam8_pin_cfg(pin, CFG_OUTPUT | CFG_DRIVE_MA(2));
}

static bool
cam8_cbcr_set(vm_offset_t base, uint32_t off, bool on)
{
	uint32_t v = rd(base + off);
	if (on) {
		wr(base + off, v | 1u);
		for (unsigned i = 0; i < 200; i++) {
			if ((rd(base + off) & 0x80000000u) == 0) {
				return true;
			}
			delay(10);
		}
		return false;
	}
	wr(base + off, v & ~1u);
	return true;
}

static bool
cam8_rcg_xo(vm_offset_t base, uint32_t cmd_off)
{
	wr(base + cmd_off, rd(base + cmd_off) | 2u);
	/* Clear SRC_SEL, SRC_DIV, MODE and HW_CLK_CTRL (bit 20 / CESTA); select XO (0) div=1 */
	wr(base + cmd_off + 4u, (rd(base + cmd_off + 4u) & ~(0x371fu | (1u << 20))) | 1u);
	wr(base + cmd_off, rd(base + cmd_off) | 1u);
	for (unsigned i = 0; i < 200; i++) {
		if ((rd(base + cmd_off) & 1u) == 0) {
			return true;
		}
		delay(10);
	}
	return false;
}

static void
cam8_probe_pins_base(void)
{
	static const struct {
		unsigned pin;
		const char *label;
	} pins[] = {
		{ 67,  "s0 MCLK3 (wide)" },
		{ 180, "s0 RESET2 (wide)" },
		{ 68,  "s1 MCLK4 (front)" },
		{ 3,   "s1 RESET3 (front)" },
		{ 65,  "s2 MCLK1 (ultra)" },
		{ 28,  "s2 RESET1 (ultra)" },
	};
	for (unsigned i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) {
		uint32_t cfg = rd(GPIO_CFG(pins[i].pin));
		uint32_t io = rd(GPIO_IO(pins[i].pin));
		say("cam8: gpio%-3u (%-18s): cfg=0x%04x (fn=%u pull=%u %umA %s) in=%u out=%u\n",
		    pins[i].pin, pins[i].label, cfg, (cfg >> 2) & 0xf, cfg & 3,
		    (((cfg >> 6) & 7) + 1) * 2, (cfg & CFG_OUTPUT) ? "out" : "in",
		    io & 1, (io >> 1) & 1);
	}
}

static void
cam8_probe_pins_extra(void)
{
	static const struct {
		unsigned pin;
		const char *label;
	} pins[] = {
		{ 0,   "s1 I2C8 SDA (front)" },
		{ 1,   "s1 I2C8 SCL (front)" },
		{ 72,  "s2 CCI0_M1 SDA" },
		{ 73,  "s2 CCI0_M1 SCL" },
		{ 74,  "s0 CCI1_M0 SDA" },
		{ 75,  "s0 CCI1_M0 SCL" },
		{ 123, "s0 VANA_LDO (wide)" },
	};
	for (unsigned i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) {
		uint32_t cfg = rd(GPIO_CFG(pins[i].pin));
		uint32_t io = rd(GPIO_IO(pins[i].pin));
		say("cam8: gpio%-3u (%-18s): cfg=0x%04x (fn=%u pull=%u %umA %s) in=%u out=%u\n",
		    pins[i].pin, pins[i].label, cfg, (cfg >> 2) & 0xf, cfg & 3,
		    (((cfg >> 6) & 7) + 1) * 2, (cfg & CFG_OUTPUT) ? "out" : "in",
		    io & 1, (io >> 1) & 1);
	}
}

static void
cam8_probe_supplies(void)
{
	static const char *const rails[] = {
		"bobb1", "ldon1", "ldon2", "ldon4", "ldon5", "ldon6", "ldon7", "ldog1",
	};
	const struct hakios_board *b = hakios_board();
	if (!b->rpmh.cmd_db || !b->rpmh.cmd_db_size) {
		say("cam8: cmd_db not configured in board.dts\n");
		return;
	}
	vm_offset_t db = ml_io_map_wcomb(b->rpmh.cmd_db, b->rpmh.cmd_db_size);
	if (db == 0) {
		say("cam8: cmd_db map failed\n");
		return;
	}
	const struct cmd_db_header *header = (const struct cmd_db_header *)db;
	if (!hakios_cmd_db_valid(header)) {
		say("cam8: cmd_db header invalid at 0x%llx\n", (unsigned long long)b->rpmh.cmd_db);
		return;
	}
	for (unsigned i = 0; i < sizeof(rails) / sizeof(rails[0]); i++) {
		uint32_t addr = hakios_cmd_db_address(header, b->rpmh.cmd_db_size, rails[i]);
		say("cam8: cmd_db %-6s -> 0x%x%s\n", rails[i], addr, addr ? "" : " (not found)");
	}
}

static void
cam8_probe_clocks_base(void)
{
	vm_offset_t gcc = ml_io_map(GCC_PHYS, 0xb0000UL);
	if (gcc == 0) {
		say("cam8: gcc map failed\n");
		return;
	}
	uint32_t cam_ahb = rd(gcc + GCC_CAMERA_AHB);
	uint32_t mclk_ahb = rd(gcc + GCC_CAM_BIST_MCLK_AHB);
	say("cam8: gcc ahb=0x%08x mclk_ahb=0x%08x\n", cam_ahb, mclk_ahb);

	if ((cam_ahb & 0x80000000u) == 0 && (cam_ahb & 1u) != 0) {
		vm_offset_t camcc = ml_io_map(CAMCC_PHYS, CAMCC_SIZE);
		if (camcc != 0) {
			say("cam8: camcc +0x0=0x%08x +0x4=0x%08x\n", rd(camcc), rd(camcc + 4));
		}
	} else {
		say("cam8: camcc bus clock is off (safe read-only skip)\n");
	}
}

static void
cam8_probe_clocks_extra(void)
{
	vm_offset_t gcc = ml_io_map(GCC_PHYS, 0xb0000UL);
	if (gcc == 0) {
		return;
	}
	uint32_t cam_xo = rd(gcc + GCC_CAMERA_XO);
	uint32_t cam_9f004 = rd(gcc + 0x9f004u);
	uint32_t cam_9f01c = rd(gcc + 0x9f01cu);
	say("cam8: gcc extra xo(0x26034)=0x%08x 9f004=0x%08x 9f01c=0x%08x\n",
	    cam_xo, cam_9f004, cam_9f01c);
}

/*
 * VRM vote (voltage + enable only). Do NOT write VRM_MODE (+0x8): PM8010 LDOs
 * (ldon4..7) and PMXR2230 BOB (bobb1) do not accept LDO_HPM mode=7 on SM8735
 * and writing +0x8 causes an immediate AOP/PMIC hardware reset.
 */
static bool
cam8_vrm_set(vm_offset_t rsc, uint32_t addr, uint32_t mv, __unused bool is_ldo, bool on)
{
	uint32_t a[2], d[2];
	unsigned n = 0;
	const char *err;

	if (on && mv) {
		a[n] = addr + 0x0u;
		d[n++] = mv;
	}
	a[n] = addr + 0x4u;
	d[n++] = on ? 1u : 0u;

	hakios_rpmh_lock();
	err = hakios_rpmh_send_rsc(rsc, hakios_board()->rpmh.tcs_offset, a, d, n);
	hakios_rpmh_unlock();
	if (err != NULL) {
		say("cam8: vrm 0x%x (%s %umV) err: %s\n", addr, on ? "on" : "off", mv, err);
		return false;
	}
	return true;
}

static bool
cam8_i2c_probe_addr(struct i2c_gpio *bus, uint8_t addr7)
{
	if (!i2c_gpio_take(bus)) {
		return false;
	}
	i2c_gpio_start(bus);
	bool ack = i2c_gpio_write(bus, (uint8_t)(addr7 << 1));
	i2c_gpio_stop(bus);
	i2c_gpio_give_back(bus);
	return ack;
}

static bool
cam8_i2c_read_reg(struct i2c_gpio *bus, uint8_t addr7, uint16_t reg, unsigned addr_bytes, uint8_t *out, unsigned len)
{
	if (!i2c_gpio_take(bus)) {
		return false;
	}
	i2c_gpio_start(bus);
	bool ok = i2c_gpio_write(bus, (uint8_t)(addr7 << 1));
	if (ok && addr_bytes == 2) {
		ok = i2c_gpio_write(bus, (uint8_t)(reg >> 8));
	}
	if (ok) {
		ok = i2c_gpio_write(bus, (uint8_t)(reg & 0xff));
	}
	if (ok) {
		i2c_gpio_start(bus);
		ok = i2c_gpio_write(bus, (uint8_t)((addr7 << 1) | 1u));
		if (ok) {
			for (unsigned i = 0; i < len; i++) {
				out[i] = i2c_gpio_read(bus, i + 1 < len);
			}
		}
	}
	i2c_gpio_stop(bus);
	i2c_gpio_give_back(bus);
	return ok;
}

static bool
cam8_i2c_write_reg16(struct i2c_gpio *bus, uint8_t addr7, uint16_t reg, uint8_t val)
{
	if (!i2c_gpio_take(bus)) {
		return false;
	}
	i2c_gpio_start(bus);
	bool ok = i2c_gpio_write(bus, (uint8_t)(addr7 << 1)) &&
	    i2c_gpio_write(bus, (uint8_t)(reg >> 8)) &&
	    i2c_gpio_write(bus, (uint8_t)(reg & 0xffu)) &&
	    i2c_gpio_write(bus, val);
	i2c_gpio_stop(bus);
	i2c_gpio_give_back(bus);
	return ok;
}

static bool
cam8_i2c_write_burst(struct i2c_gpio *bus, uint8_t addr7, uint16_t reg, const uint8_t *data, unsigned len)
{
	if (!i2c_gpio_take(bus)) {
		return false;
	}
	i2c_gpio_start(bus);
	bool ok = i2c_gpio_write(bus, (uint8_t)(addr7 << 1)) &&
	    i2c_gpio_write(bus, (uint8_t)(reg >> 8)) &&
	    i2c_gpio_write(bus, (uint8_t)(reg & 0xffu));
	for (unsigned i = 0; ok && i < len; i++) {
		ok = i2c_gpio_write(bus, data[i]);
	}
	i2c_gpio_stop(bus);
	i2c_gpio_give_back(bus);
	return ok;
}

static bool
cam8_i2c_write_table(struct i2c_gpio *bus, uint8_t addr7, const struct cam8_reg8 *tbl, unsigned count, const char *tag)
{
	unsigned failed = 0, pauses = 0;

	for (unsigned i = 0; i < count; i++) {
		if (!cam8_i2c_write_reg16(bus, addr7, tbl[i].reg, tbl[i].val)) {
			if (failed++ == 0) {
				say("cam8: %s: write %u (0x%04x=0x%02x) NACK\n", tag, i, tbl[i].reg, tbl[i].val);
			}
			if (i == 0) {
				return false;
			}
		}
		if (tbl[i].delay_ms > 0) {
			hakios_wait_ms(tbl[i].delay_ms, false);
			pauses += tbl[i].delay_ms;
		}
	}
	say("cam8: %s: %u writes, %u NACK, %u ms delays\n", tag, count, failed, pauses);
	return failed == 0;
}

struct cam8_rail {
	const char *vrm_name;   /* NULL if GPIO regulator */
	unsigned gpio;          /* used when vrm_name == NULL */
	uint32_t mv;
};

struct cam8_sensor_desc {
	unsigned slot;
	const char *name;
	unsigned sda, scl;
	unsigned mclk_idx, mclk_pin;
	unsigned reset_pin;
	uint8_t addr7;
	uint8_t id_addr_bytes;
	uint16_t id_reg;
	uint16_t expected_id;
	struct cam8_rail rails[3]; /* VIO / VDIG / VANA in power-up order (after bobb1) */
};

static const struct cam8_sensor_desc cam8_sensors[] = {
	{
		.slot = 2,
		.name = "ultra (OV08F)",
		.sda = 72, .scl = 73,
		.mclk_idx = 1, .mclk_pin = 65,
		.reset_pin = 28,
		.addr7 = 0x36, .id_addr_bytes = 1, .id_reg = 0x0000, .expected_id = 0x5608,
		.rails = {
			{ "ldon4", 0, 1800 }, /* VIO */
			{ "ldog1", 0, 1230 }, /* VDIG */
			{ "ldon7", 0, 2850 }, /* VANA */
		},
	},
	{
		.slot = 0,
		.name = "wide (IMX882)",
		.sda = 74, .scl = 75,
		.mclk_idx = 3, .mclk_pin = 67,
		.reset_pin = 180,
		.addr7 = 0x10, .id_addr_bytes = 2, .id_reg = 0x0016, .expected_id = 0x8202,
		.rails = {
			{ "ldon4", 0, 1800 }, /* VIO */
			{ "ldon1", 0, 1104 }, /* VDIG */
			{ NULL,  123, 2800 }, /* VANA: camera_wide_avdd_ldo gpio123 */
		},
	},
	{
		.slot = 1,
		.name = "front (OV20B40)",
		.sda = 0, .scl = 1,
		.mclk_idx = 4, .mclk_pin = 68,
		.reset_pin = 3,
		.addr7 = 0x10, .id_addr_bytes = 2, .id_reg = 0x300b, .expected_id = 0x2042,
		.rails = {
			{ "ldon6", 0, 2800 }, /* VANA */
			{ "ldon5", 0, 1800 }, /* VIO */
			{ "ldon2", 0, 1250 }, /* VDIG */
		},
	},
};

static bool
cam8_mclk_set(vm_offset_t mclk, unsigned idx, unsigned pin, bool on, uint32_t orig_cfg)
{
	if (!on) {
		if (mclk != 0) {
			wr(mclk + MCLK_CBCR(idx), rd(mclk + MCLK_CBCR(idx)) & ~1u);
			wr(mclk + MCLK_CMD(idx), rd(mclk + MCLK_CMD(idx)) & ~2u);
		}
		wr(GPIO_CFG(pin), orig_cfg);
		return true;
	}
	if (mclk == 0) {
		return false;
	}
	uint32_t cbcr = rd(mclk + MCLK_CBCR(idx));
	if (!(cbcr & 0x80000000u) && !(cbcr & 1u)) {
		say("cam8: MCLK%u: unexpected cbcr=0x%08x, skipping\n", idx, cbcr);
		return false;
	}
	bool rcg_ok = cam8_rcg_xo(mclk, MCLK_CMD(idx));
	bool cbcr_ok = cam8_cbcr_set(mclk, MCLK_CBCR(idx), true);
	cam8_pin_cfg(pin, CFG_FUNCTION(1) | CFG_DRIVE_MA(2));

	unsigned ones = 0;
	for (unsigned i = 0; i < 1000; i++) {
		ones += rd(GPIO_IO(pin)) & 1u;
	}
	say("cam8: MCLK%u (gpio%u): rcg=%d cbcr=%d cmd=0x%08x cfg=0x%08x branch=0x%08x samples=%u/1000 (%s)\n",
	    idx, pin, rcg_ok, cbcr_ok, rd(mclk + MCLK_CMD(idx)), rd(mclk + MCLK_CFG(idx)),
	    rd(mclk + MCLK_CBCR(idx)), ones, (ones > 0 && ones < 1000) ? "toggles!" : "still");
	return cbcr_ok;
}

static void
cam8_probe_one_sensor(const struct cam8_sensor_desc *s, vm_offset_t rsc, const struct cmd_db_header *hdr,
    size_t db_sz, vm_offset_t gcc, vm_offset_t mclk)
{
	uint32_t a_bob = hakios_cmd_db_address(hdr, db_sz, "bobb1");
	uint32_t r_addr[3] = { 0 };
	uint32_t orig_gpio_cfg[3] = { 0 }, orig_gpio_io[3] = { 0 };
	bool r_on[3] = { false };

	if (!a_bob) {
		say("cam8: slot%u %s: missing bobb1 in cmd_db\n", s->slot, s->name);
		return;
	}
	for (unsigned i = 0; i < 3; i++) {
		if (s->rails[i].vrm_name != NULL) {
			r_addr[i] = hakios_cmd_db_address(hdr, db_sz, s->rails[i].vrm_name);
			if (!r_addr[i]) {
				say("cam8: slot%u %s: missing %s in cmd_db\n", s->slot, s->name, s->rails[i].vrm_name);
				return;
			}
		} else {
			orig_gpio_cfg[i] = rd(GPIO_CFG(s->rails[i].gpio));
			orig_gpio_io[i] = rd(GPIO_IO(s->rails[i].gpio));
		}
	}

	uint32_t orig_mclk_cfg = rd(GPIO_CFG(s->mclk_pin));
	uint32_t orig_rst_cfg = rd(GPIO_CFG(s->reset_pin));
	uint32_t orig_rst_io = rd(GPIO_IO(s->reset_pin));

	say("cam8: ---- slot%u %s (i2c gpio%u/%u addr 0x%02x) ----\n",
	    s->slot, s->name, s->sda, s->scl, s->addr7);

	/* 1. Hold RESET low */
	cam8_pin_out(s->reset_pin, false);
	hakios_wait_ms(1, false);

	/* 2. Power up BOB (not an LDO; left on afterwards like SM8850) + sensor rails */
	bool p_bob = cam8_vrm_set(rsc, a_bob, 3008, false, true);
	hakios_wait_ms(2, false);
	for (unsigned i = 0; i < 3; i++) {
		if (s->rails[i].vrm_name != NULL) {
			r_on[i] = cam8_vrm_set(rsc, r_addr[i], s->rails[i].mv, true, true);
		} else {
			cam8_pin_out(s->rails[i].gpio, true);
			r_on[i] = true;
		}
		hakios_wait_ms(1, false);
	}
	say("cam8: slot%u: rails bob=%d r0=%d r1=%d r2=%d\n", s->slot, p_bob, r_on[0], r_on[1], r_on[2]);

	/* 3. Start MCLK (19.2 MHz XO) */
	(void)gcc;
	(void)cam8_mclk_set(mclk, s->mclk_idx, s->mclk_pin, true, orig_mclk_cfg);
	hakios_wait_ms(2, false);

	/* 4. Release RESET high */
	cam8_pin_out(s->reset_pin, true);
	hakios_wait_ms(15, false);

	/* 5. Direct Chip ID read */
	struct i2c_gpio bus = { .sda = s->sda, .scl = s->scl };
	uint8_t idb[2] = { 0, 0 };
	bool id_ok = cam8_i2c_read_reg(&bus, s->addr7, s->id_reg, s->id_addr_bytes, idb, 2);
	uint16_t got_id = ((uint16_t)idb[0] << 8) | idb[1];
	say("cam8: slot%u %s: ChipID @0x%02x reg=0x%04x (%uB) -> %s 0x%04x (expected 0x%04x)%s\n",
	    s->slot, s->name, s->addr7, s->id_reg, s->id_addr_bytes,
	    id_ok ? "OK" : "NACK", got_id, s->expected_id,
	    (id_ok && got_id == s->expected_id) ? " [MATCH - THE SENSOR ANSWERS!]" : "");

	/* 6. Scan bus for sensor + EEPROM + actuator/OIS */
	unsigned found = 0;
	for (uint8_t a = 0x08; a <= 0x77; a++) {
		if (cam8_i2c_probe_addr(&bus, a)) {
			say("cam8: slot%u: I2C ACK at 0x%02x\n", s->slot, a);
			found++;
		}
	}
	say("cam8: slot%u: I2C scan found %u device(s)\n", s->slot, found);

	/* 7. Clean power-down in reverse order */
	(void)cam8_mclk_set(mclk, s->mclk_idx, s->mclk_pin, false, orig_mclk_cfg);
	hakios_wait_ms(1, false);
	cam8_pin_out(s->reset_pin, false);
	hakios_wait_ms(1, false);
	wr(GPIO_IO(s->reset_pin), orig_rst_io & 2u);
	wr(GPIO_CFG(s->reset_pin), orig_rst_cfg);

	for (int i = 2; i >= 0; i--) {
		if (!r_on[i]) {
			continue;
		}
		if (s->rails[i].vrm_name != NULL) {
			cam8_vrm_set(rsc, r_addr[i], 0, true, false);
		} else {
			wr(GPIO_IO(s->rails[i].gpio), orig_gpio_io[i] & 2u);
			wr(GPIO_CFG(s->rails[i].gpio), orig_gpio_cfg[i]);
		}
		hakios_wait_ms(1, false);
	}
	/* bobb1 is left on (stay=true, as on SM8850) */
	say("cam8: slot%u %s: powered down cleanly\n", s->slot, s->name);
}

static bool
cam8_arc_vote(vm_offset_t rsc, const struct cmd_db_header *hdr, size_t db_sz, const char *name, uint32_t min_corner)
{
	uint16_t levels[16] = { 0 };
	unsigned count = 0;
	uint32_t addr = hakios_cmd_db_levels(hdr, (uint32_t)db_sz, name, levels, 16, &count);
	if (addr == 0 || count == 0) {
		say("cam8: arc %s: not found in cmd_db (addr=0x%x count=%u)\n", name, addr, count);
		return false;
	}
	uint32_t idx = count - 1;
	for (unsigned i = 0; i < count; i++) {
		if (levels[i] >= min_corner) {
			idx = i;
			break;
		}
	}
	hakios_rpmh_lock();
	const char *err = hakios_rpmh_send_rsc(rsc, hakios_board()->rpmh.tcs_offset, &addr, &idx, 1);
	hakios_rpmh_unlock();
	if (err != NULL) {
		say("cam8: arc %s (0x%x idx=%u lvl=%u) err: %s\n", name, addr, idx, levels[idx], err);
		return false;
	}
	say("cam8: arc %s (0x%x): voted idx=%u (lvl=%u, want>=%u)\n", name, addr, idx, levels[idx], min_corner);
	return true;
}

static void
cam8_probe_front_sensor(vm_offset_t rsc, const struct cmd_db_header *hdr, size_t db_sz, vm_offset_t gcc, vm_offset_t mclk)
{
	uint32_t a_bob = hakios_cmd_db_address(hdr, db_sz, "bobb1");
	uint32_t a_vana = hakios_cmd_db_address(hdr, db_sz, "ldon6");
	uint32_t a_vio = hakios_cmd_db_address(hdr, db_sz, "ldon5");
	uint32_t a_vdig = hakios_cmd_db_address(hdr, db_sz, "ldon2");

	if (!a_bob || !a_vana || !a_vio || !a_vdig) {
		say("cam8: slot1 front: missing cmd_db rail (bob=%x vana=%x vio=%x vdig=%x)\n",
		    a_bob, a_vana, a_vio, a_vdig);
		return;
	}

	uint32_t orig_mclk_cfg = rd(GPIO_CFG(68));
	uint32_t orig_rst_cfg = rd(GPIO_CFG(3)), orig_rst_io = rd(GPIO_IO(3));

	say("cam8: ---- slot1 front (OV20B40, I2C8 gpio0/1 addr 0x10) ----\n");

	/* Hold RESET3 (gpio3, EGPIO) low before power-up */
	cam8_pin_out(3, false);
	hakios_wait_ms(1, false);

	/*
	 * Power up BOB (3008mV, stay=true) and PM8010 LDOs (enable-only: PMIC defaults
	 * already match regulator_summary: ldon6=2800mV, ldon5=1800mV, ldon2=1250mV;
	 * avoids non-8mV-step voltage votes on SM8735).
	 */
	bool p_bob = cam8_vrm_set(rsc, a_bob, 3008, false, true);
	hakios_wait_ms(2, false);
	bool p_vana = cam8_vrm_set(rsc, a_vana, 0, false, true);
	hakios_wait_ms(1, false);
	bool p_vio = cam8_vrm_set(rsc, a_vio, 0, false, true);
	hakios_wait_ms(1, false);
	bool p_vdig = cam8_vrm_set(rsc, a_vdig, 0, false, true);
	hakios_wait_ms(5, false);
	say("cam8: slot1 front: rails bob=%d ldon6(vana)=%d ldon5(vio)=%d ldon2(vdig)=%d\n",
	    p_bob, p_vana, p_vio, p_vdig);

	(void)gcc;
	(void)cam8_mclk_set(mclk, 4, 68, true, orig_mclk_cfg);
	hakios_wait_ms(5, false);
	cam8_pin_out(3, true);
	hakios_wait_ms(20, false);
	say("cam8: slot1 front: RESET3 gpio3 cfg=0x%04x in=%u; I2C8 gpio0=0x%04x(in=%u) gpio1=0x%04x(in=%u)\n",
	    rd(GPIO_CFG(3)), rd(GPIO_IO(3)) & 1u,
	    rd(GPIO_CFG(0)), rd(GPIO_IO(0)) & 1u,
	    rd(GPIO_CFG(1)), rd(GPIO_IO(1)) & 1u);

	struct i2c_gpio bus1 = { .sda = 0, .scl = 1 };
	uint8_t fid[2] = { 0, 0 };
	bool fok = cam8_i2c_read_reg(&bus1, 0x10, 0x300b, 2, fid, 2);
	uint16_t fgot = ((uint16_t)fid[0] << 8) | fid[1];
	say("cam8: slot1 front (OV20B40): ChipID @0x10 reg=0x300b (2B) -> %s 0x%04x (expected 0x2042)%s\n",
	    fok ? "OK" : "NACK", fgot, (fok && fgot == 0x2042) ? " [MATCH - THE SENSOR ANSWERS!]" : "");
	uint8_t feep[8] = { 0 };
	bool feok = cam8_i2c_read_reg(&bus1, 0x51, 0x0000, 2, feep, 8);
	say("cam8: slot1 front EEPROM @0x51[0..7]: %s %02x %02x %02x %02x %02x %02x %02x %02x\n",
	    feok ? "OK" : "NACK", feep[0], feep[1], feep[2], feep[3], feep[4], feep[5], feep[6], feep[7]);

	unsigned ffound = 0;
	for (uint8_t a = 0x08; a <= 0x77; a++) {
		if (cam8_i2c_probe_addr(&bus1, a)) {
			say("cam8: slot1: I2C ACK at 0x%02x\n", a);
			ffound++;
		}
	}
	say("cam8: slot1: I2C scan found %u device(s)\n", ffound);

	/* Clean power-down in reverse order (bobb1 stays on) */
	(void)cam8_mclk_set(mclk, 4, 68, false, orig_mclk_cfg);
	cam8_pin_out(3, false);
	wr(GPIO_IO(3), orig_rst_io & 2u);
	wr(GPIO_CFG(3), orig_rst_cfg);
	if (p_vdig) cam8_vrm_set(rsc, a_vdig, 0, false, false);
	if (p_vio)  cam8_vrm_set(rsc, a_vio, 0, false, false);
	if (p_vana) cam8_vrm_set(rsc, a_vana, 0, false, false);
	say("cam8: slot1 front powered down cleanly\n");
}

static void
cam8_probe_all_sensors(void)
{
	const struct hakios_board *b = hakios_board();
	if (!b->rpmh.rsc || !b->rpmh.cmd_db || !b->rpmh.cmd_db_size) {
		say("cam8: sensors: rpmh not configured\n");
		return;
	}
	vm_offset_t db = ml_io_map_wcomb(b->rpmh.cmd_db, b->rpmh.cmd_db_size);
	vm_offset_t rsc = ml_io_map(b->rpmh.rsc, 0x10000UL);
	vm_offset_t gcc = ml_io_map(GCC_PHYS, 0xb0000UL);
	if (db == 0 || rsc == 0 || gcc == 0) {
		say("cam8: sensors: mmio map failed\n");
		return;
	}
	const struct cmd_db_header *hdr = (const struct cmd_db_header *)db;
	if (!hakios_cmd_db_valid(hdr)) {
		say("cam8: sensors: cmd_db invalid\n");
		return;
	}

	uint32_t orig_cam_xo = rd(gcc + GCC_CAMERA_XO);
	uint32_t orig_mclk_ahb = rd(gcc + GCC_CAM_BIST_MCLK_AHB);
	bool xo_ok = cam8_cbcr_set(gcc, GCC_CAMERA_XO, true);
	bool mclk_ahb_ok = cam8_cbcr_set(gcc, GCC_CAM_BIST_MCLK_AHB, true);
	vm_offset_t mclk = mclk_ahb_ok ? ml_io_map(MCLKCC_PHYS, MCLKCC_SIZE) : 0;
	if (mclk != 0) {
		wr(mclk + 0x40f8u, rd(mclk + 0x40f8u) | 1u);
	}
	say("cam8: sensors: gcc xo=%d mclk_ahb=%d\n", xo_ok, mclk_ahb_ok);

	/* Slot 0: rear wide (IMX882) */
	if (cam8_only == 0xffffffffu || cam8_only == 0) {
		uint32_t a_bob = hakios_cmd_db_address(hdr, b->rpmh.cmd_db_size, "bobb1");
		uint32_t a_vio = hakios_cmd_db_address(hdr, b->rpmh.cmd_db_size, "ldon4");
		uint32_t a_w_vdig = hakios_cmd_db_address(hdr, b->rpmh.cmd_db_size, "ldon1");

		uint32_t orig_w_vana_cfg = rd(GPIO_CFG(123)), orig_w_vana_io = rd(GPIO_IO(123));
		uint32_t orig_w_mclk_cfg = rd(GPIO_CFG(67));
		uint32_t orig_w_rst_cfg = rd(GPIO_CFG(180)), orig_w_rst_io = rd(GPIO_IO(180));

		cam8_pin_out(180, false);
		hakios_wait_ms(1, false);

		bool p_bob = a_bob ? cam8_vrm_set(rsc, a_bob, 3008, false, true) : false;
		hakios_wait_ms(2, false);
		bool p_vio = a_vio ? cam8_vrm_set(rsc, a_vio, 0, false, true) : false;
		hakios_wait_ms(1, false);
		bool p_w_vdig = a_w_vdig ? cam8_vrm_set(rsc, a_w_vdig, 1104, false, true) : false;
		hakios_wait_ms(1, false);
		cam8_pin_out(123, true); /* camera_wide_avdd_ldo 2.8V */
		hakios_wait_ms(5, false);
		say("cam8: slot0 wide: rails bob=%d ldon4=%d ldon1(1104mV)=%d vana(gpio123)=1 (in=%u)\n",
		    p_bob, p_vio, p_w_vdig, rd(GPIO_IO(123)) & 1u);

		(void)cam8_mclk_set(mclk, 3, 67, true, orig_w_mclk_cfg);
		hakios_wait_ms(5, false);
		cam8_pin_out(180, true);
		hakios_wait_ms(20, false);
		say("cam8: slot0 wide: RESET2 gpio180 cfg=0x%04x in=%u\n", rd(GPIO_CFG(180)), rd(GPIO_IO(180)) & 1u);

		struct i2c_gpio bus0 = { .sda = 74, .scl = 75 };
		uint8_t wid[2] = { 0, 0 };
		bool wok = cam8_i2c_read_reg(&bus0, 0x10, 0x0016, 2, wid, 2);
		uint16_t wgot = ((uint16_t)wid[0] << 8) | wid[1];
		say("cam8: slot0 wide (IMX882): ChipID @0x10 reg=0x0016 (2B) -> %s 0x%04x (expected 0x8202)%s\n",
		    wok ? "OK" : "NACK", wgot, (wok && wgot == 0x8202) ? " [MATCH - THE SENSOR ANSWERS!]" : "");
		uint8_t eep[8] = { 0 };
		bool eok = cam8_i2c_read_reg(&bus0, 0x51, 0x0000, 2, eep, 8);
		say("cam8: slot0 wide EEPROM @0x51[0..7]: %s %02x %02x %02x %02x %02x %02x %02x %02x\n",
		    eok ? "OK" : "NACK", eep[0], eep[1], eep[2], eep[3], eep[4], eep[5], eep[6], eep[7]);
		unsigned wfound = 0;
		for (uint8_t a = 0x08; a <= 0x77; a++) {
			if (cam8_i2c_probe_addr(&bus0, a)) {
				say("cam8: slot0: I2C ACK at 0x%02x\n", a);
				wfound++;
			}
		}
		say("cam8: slot0: I2C scan found %u device(s)\n", wfound);

		(void)cam8_mclk_set(mclk, 3, 67, false, orig_w_mclk_cfg);
		cam8_pin_out(180, false);
		wr(GPIO_IO(180), orig_w_rst_io & 2u);
		wr(GPIO_CFG(180), orig_w_rst_cfg);
		wr(GPIO_IO(123), orig_w_vana_io & 2u);
		wr(GPIO_CFG(123), orig_w_vana_cfg);
		if (p_w_vdig) cam8_vrm_set(rsc, a_w_vdig, 0, false, false);
		if (p_vio)    cam8_vrm_set(rsc, a_vio, 0, false, false);
		say("cam8: slot0 powered down cleanly\n");
	}

	/* Slot 1: front (OV20B40) */
	if (cam8_only == 0xffffffffu || cam8_only == 1) {
		cam8_probe_front_sensor(rsc, hdr, b->rpmh.cmd_db_size, gcc, mclk);
	}

	wr(gcc + GCC_CAM_BIST_MCLK_AHB, orig_mclk_ahb);
	wr(gcc + GCC_CAMERA_XO, orig_cam_xo);
}

static bool
cam8_rcg_set(vm_offset_t base, uint32_t cmd_off, uint32_t src, uint32_t hid_div, const char *name)
{
	uint32_t before_cmd = rd(base + cmd_off);
	uint32_t before_cfg = rd(base + cmd_off + 4u);

	wr(base + cmd_off, before_cmd | 2u);
	wr(base + cmd_off + 4u, (before_cfg & ~(0x371fu | (1u << 20))) | ((src & 7u) << 8) | (hid_div & 0x1fu));
	wr(base + cmd_off, rd(base + cmd_off) | 1u);
	for (unsigned i = 0; i < 200; i++) {
		if ((rd(base + cmd_off) & 1u) == 0) {
			break;
		}
		delay(10);
	}
	uint32_t after_cmd = rd(base + cmd_off);
	uint32_t after_cfg = rd(base + cmd_off + 4u);
	bool ok = ((after_cmd & 1u) == 0) && ((after_cmd & 0x80000000u) == 0);
	say("cam8: stage4: rcg %-14s (0x%05x): 0x%08x/0x%08x -> 0x%08x/0x%08x (%s)\n",
	    name, cmd_off, before_cmd, before_cfg, after_cmd, after_cfg,
	    ok ? "running" : ((after_cmd & 1u) ? "UPDATE PENDING" : "ROOT OFF"));
	return ok;
}

static bool
cam8_pll0_on(vm_offset_t camcc)
{
	if ((rd(camcc + CAMCC_PLL_OPMODE) & 1u) &&
	    (rd(camcc + CAMCC_PLL_MODE) & CAMCC_PLL_OUTCTRL) &&
	    (rd(camcc + CAMCC_PLL_MODE) & CAMCC_PLL_LOCK_DET)) {
		say("cam8: stage4: camcc PLL0 already locked: mode=0x%08x L=0x%08x user=0x%08x\n",
		    rd(camcc + CAMCC_PLL_MODE), rd(camcc + CAMCC_PLL_L), rd(camcc + CAMCC_PLL_USER_CTL));
		return true;
	}
	/* Exact cam_cc_pll0_config from camcc-tuna.ko (lucid_evo, 1200 MHz, even=600, odd=400) */
	wr(camcc + CAMCC_PLL_L, 0x3eu | (0x44u << 16));
	wr(camcc + CAMCC_PLL_ALPHA, 0x8000u);
	wr(camcc + CAMCC_PLL_CONFIG_CTL, 0x20485699u);
	wr(camcc + CAMCC_PLL_CONFIG_CTL_U, 0x00182261u);
	wr(camcc + CAMCC_PLL_CONFIG_CTL_U1, 0x82aa299cu);
	wr(camcc + CAMCC_PLL_USER_CTL, 0x00008400u);
	wr(camcc + CAMCC_PLL_USER_CTL_U, 0x00000005u);
	wr(camcc + CAMCC_PLL_TEST_CTL, 0u);
	wr(camcc + CAMCC_PLL_TEST_CTL_U, 0u);

	wr(camcc + CAMCC_PLL_MODE, rd(camcc + CAMCC_PLL_MODE) & ~CAMCC_PLL_OUTCTRL);
	wr(camcc + CAMCC_PLL_OPMODE, 0u);
	wr(camcc + CAMCC_PLL_MODE, rd(camcc + CAMCC_PLL_MODE) | CAMCC_PLL_RESET_N);
	wr(camcc + CAMCC_PLL_OPMODE, 1u);
	for (unsigned i = 0; i < 200; i++) {
		if (rd(camcc + CAMCC_PLL_MODE) & CAMCC_PLL_LOCK_DET) {
			break;
		}
		delay(10);
	}
	if ((rd(camcc + CAMCC_PLL_MODE) & CAMCC_PLL_LOCK_DET) == 0) {
		say("cam8: stage4: camcc PLL0 NOT locked: mode=0x%08x\n", rd(camcc + CAMCC_PLL_MODE));
		return false;
	}
	wr(camcc + CAMCC_PLL_USER_CTL, rd(camcc + CAMCC_PLL_USER_CTL) | 7u);
	wr(camcc + CAMCC_PLL_MODE, rd(camcc + CAMCC_PLL_MODE) | CAMCC_PLL_OUTCTRL);
	say("cam8: stage4: camcc PLL0 locked (1200 MHz): mode=0x%08x L=0x%08x user=0x%08x\n",
	    rd(camcc + CAMCC_PLL_MODE), rd(camcc + CAMCC_PLL_L), rd(camcc + CAMCC_PLL_USER_CTL));
	return true;
}

static bool
cam8_bcm_vote(vm_offset_t rsc, const struct cmd_db_header *hdr, size_t db_sz, const char *name,
    uint64_t ab_kbps, uint64_t ib_kbps, uint32_t node_bytes)
{
	unsigned slave = 0, aux_len = 0;
	const struct cmd_db_entry *e = hakios_cmd_db_find(hdr, (uint32_t)db_sz, name, CMD_DB_BCM, &slave);
	if (e == NULL) {
		say("cam8: stage4: BCM %s not in cmd_db\n", name);
		return false;
	}
	const uint8_t *aux = hakios_cmd_db_data(hdr, (uint32_t)db_sz, slave, e, &aux_len);
	if (aux == NULL || aux_len < 6) {
		say("cam8: stage4: BCM %s aux missing (%uB)\n", name, aux_len);
		return false;
	}
	uint32_t unit = (uint32_t)aux[0] | ((uint32_t)aux[1] << 8) | ((uint32_t)aux[2] << 16) | ((uint32_t)aux[3] << 24);
	uint32_t width = (uint32_t)aux[4] | ((uint32_t)aux[5] << 8);
	if (unit == 0) {
		return false;
	}
	uint32_t w = width ? width : node_bytes;
	uint32_t x = (uint32_t)(ab_kbps * w / node_bytes * 1000ull / unit);
	uint32_t y = (uint32_t)(ib_kbps * w / node_bytes * 1000ull / unit);
	if (x > 0x3fffu) x = 0x3fffu; else if (x == 0) x = 1u;
	if (y > 0x3fffu) y = 0x3fffu; else if (y == 0) y = 1u;
	uint32_t addr = e->address;
	uint32_t cmd = (1u << 30) | (1u << 29) | (x << 14) | y;

	hakios_rpmh_lock();
	const char *err = hakios_rpmh_send_rsc(rsc, hakios_board()->rpmh.tcs_offset, &addr, &cmd, 1);
	hakios_rpmh_unlock();
	if (err != NULL) {
		say("cam8: stage4: BCM %s (0x%x) err: %s\n", name, addr, err);
		return false;
	}
	say("cam8: stage4: BCM %s (0x%x unit=%u width=%u): x=%u y=%u cmd=0x%08x\n", name, addr, unit, width, x, y, cmd);
	return true;
}

static void
cam8_cpas_qchannels(vm_offset_t cpas)
{
	/* Verified from camera.ko: cam975_cpas100_qchannel_info_rt (0xec/0xf0), nrt (0xf4/0xf8) */
	static const struct { const char *name; uint32_t ctrl, status; } q[] = {
		{ "RT",  0xecu, 0xf0u },
		{ "NRT", 0xf4u, 0xf8u },
	};
	for (unsigned i = 0; i < sizeof(q) / sizeof(q[0]); i++) {
		uint32_t before = rd(cpas + q[i].status);
		uint32_t ctrl = rd(cpas + q[i].ctrl);
		bool forced = false;
		for (unsigned t = 0; t < 100 && !(rd(cpas + q[i].status) & 1u); t++) {
			delay(10);
		}
		if (!(rd(cpas + q[i].status) & 1u)) {
			wr(cpas + q[i].ctrl, 1u);
			forced = true;
			for (unsigned t = 0; t < 100 && !(rd(cpas + q[i].status) & 1u); t++) {
				delay(10);
			}
		}
		say("cam8: stage4: CAMNOC %s Q-channel: ctrl=0x%x status=0x%x -> ctrl=0x%x status=0x%x (%s%s)\n",
		    q[i].name, ctrl, before, rd(cpas + q[i].ctrl), rd(cpas + q[i].status),
		    (rd(cpas + q[i].status) & 1u) ? "ACCEPTED" : "NOT ACCEPTED",
		    forced ? ", forced" : "");
	}
}

/* ---- Stage 4/5: Direct APPS SMMU mapping for msm_cam_smmu_ife (stream 0x1c00) ---- */
static struct {
	bool active;
	bool bypassed;
	vm_offset_t smmu_base;
	vm_offset_t cb_base;
	vm_offset_t buf;
	uint32_t buf_bytes;
	vm_offset_t tables;
	uint32_t tables_bytes;
	uint32_t page;
	uint32_t pages;
	uint32_t match;
	uint32_t context;
	uint32_t old_smr;
	uint32_t old_s2cr;
	uint32_t old_sctlr;
} cam8_smmu;

static bool
cam8_smmu_on(uint32_t bytes)
{
	const struct hakios_board *b = hakios_board();
	bool used[256] = { false };
	uint32_t slots = (bytes + (2u << 20) - 1u) / (2u << 20);
	uint32_t need_tables = (2u + slots) * 4096u;

	if (b->smmu.apps == 0) {
		say("cam8: smmu: apps SMMU not configured in board.dts\n");
		return false;
	}
	lck_mtx_lock(&hakios_smmu_lock);
	if (cam8_smmu.active) {
		lck_mtx_unlock(&hakios_smmu_lock);
		return true;
	}
	if (cam8_smmu.buf != 0 && cam8_smmu.buf_bytes < bytes) {
		kmem_free(kernel_map, cam8_smmu.buf, cam8_smmu.buf_bytes);
		cam8_smmu.buf = 0;
		cam8_smmu.buf_bytes = 0;
	}
	if (cam8_smmu.buf == 0) {
		if (kmem_alloc(kernel_map, &cam8_smmu.buf, bytes,
		        KMA_KOBJECT | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
			cam8_smmu.buf = 0;
			lck_mtx_unlock(&hakios_smmu_lock);
			say("cam8: smmu: failed to allocate %u KB capture buffer\n", bytes >> 10);
			return false;
		}
		cam8_smmu.buf_bytes = bytes;
	}
	memset((void *)cam8_smmu.buf, CAM_IFE_FILL, bytes);
	if (cam8_smmu.smmu_base == 0) {
		cam8_smmu.smmu_base = ml_io_map(b->smmu.apps, 0x100000UL);
	}
	if (cam8_smmu.smmu_base == 0) {
		lck_mtx_unlock(&hakios_smmu_lock);
		return false;
	}
	uint32_t scr0 = rd(cam8_smmu.smmu_base + SMMU_SCR0);
	uint32_t idr0 = rd(cam8_smmu.smmu_base + SMMU_IDR0);
	uint32_t idr1 = rd(cam8_smmu.smmu_base + SMMU_IDR1);
	uint32_t matches = idr0 & 0xffu;
	uint32_t contexts = idr1 & 0xffu;
	cam8_smmu.page = (idr1 >> 31) ? 0x10000u : 0x1000u;
	cam8_smmu.pages = 2u << ((idr1 >> 28) & 7u);
	if ((scr0 & (1u << 3)) || 2u * cam8_smmu.pages * cam8_smmu.page != 0x100000u) {
		lck_mtx_unlock(&hakios_smmu_lock);
		say("cam8: smmu: unsupported SMMU geometry scr0=0x%x idr1=0x%x\n", scr0, idr1);
		return false;
	}
	cam8_smmu.match = ~0u;
	cam8_smmu.bypassed = false;
	for (uint32_t n = 0; n < matches && SMMU_SMR(n) < 0xc00; n++) {
		uint32_t smr = rd(cam8_smmu.smmu_base + SMMU_SMR(n));
		uint32_t s2cr = rd(cam8_smmu.smmu_base + SMMU_S2CR(n));
		if (smr >> 31) {
			used[s2cr & 0xffu] = true;
			if ((smr & 0x7fffu) == CAM_IFE_STREAM && ((smr >> 16) & 0x7fffu) == 0) {
				if (((s2cr >> 16) & 3u) == 1u) {
					cam8_smmu.bypassed = true;
					break;
				}
			}
		} else if (cam8_smmu.match == ~0u) {
			cam8_smmu.match = n;
			cam8_smmu.old_smr = smr;
			cam8_smmu.old_s2cr = s2cr;
		}
	}
	if (cam8_smmu.bypassed) {
		flush_dcache64((addr64_t)cam8_smmu.buf, bytes, FALSE);
		cam8_smmu.active = true;
		lck_mtx_unlock(&hakios_smmu_lock);
		say("cam8: smmu: stream 0x%x bypassed\n", CAM_IFE_STREAM);
		return true;
	}
	for (cam8_smmu.context = 0; cam8_smmu.context < contexts && used[cam8_smmu.context]; cam8_smmu.context++) {
	}
	if (cam8_smmu.match == ~0u || cam8_smmu.context >= contexts) {
		lck_mtx_unlock(&hakios_smmu_lock);
		say("cam8: smmu: no free SMMU match/context (match=%u ctx=%u/%u)\n",
		    cam8_smmu.match, cam8_smmu.context, contexts);
		return false;
	}
	if (cam8_smmu.tables != 0 && cam8_smmu.tables_bytes < need_tables) {
		kmem_free(kernel_map, cam8_smmu.tables, cam8_smmu.tables_bytes);
		cam8_smmu.tables = 0;
		cam8_smmu.tables_bytes = 0;
	}
	if (cam8_smmu.tables == 0) {
		if (kmem_alloc(kernel_map, &cam8_smmu.tables, need_tables,
		        KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
			cam8_smmu.tables = 0;
			lck_mtx_unlock(&hakios_smmu_lock);
			return false;
		}
		cam8_smmu.tables_bytes = need_tables;
	}
	uint64_t *l1 = (uint64_t *)cam8_smmu.tables;
	uint64_t *l2 = (uint64_t *)(cam8_smmu.tables + 4096u);
	bzero(l1, need_tables);
	l1[(CAM_IFE_IOVA >> 30) & 0x1ffu] = (uint64_t)kvtophys((vm_offset_t)l2) | 3ull;
	uint32_t l2_base = (uint32_t)((CAM_IFE_IOVA >> 21) & 0x1ffu);
	for (uint32_t s = 0; s < slots; s++) {
		uint64_t *l3 = (uint64_t *)(cam8_smmu.tables + (2u + s) * 4096u);
		l2[l2_base + s] = (uint64_t)kvtophys((vm_offset_t)l3) | 3ull;
		for (uint32_t p = 0; p < 512u; p++) {
			uint32_t off = (s << 21) + (p << 12);
			if (off >= bytes) {
				break;
			}
			l3[p] = (uint64_t)kvtophys(cam8_smmu.buf + off) | CAM_SMMU_PTE;
		}
	}
	flush_dcache64((addr64_t)cam8_smmu.tables, need_tables, FALSE);
	flush_dcache64((addr64_t)cam8_smmu.buf, bytes, FALSE);
	hakios_barrier();

	vm_offset_t gr1 = cam8_smmu.smmu_base + cam8_smmu.page;
	uint32_t cb_off = cam8_smmu.pages * cam8_smmu.page + cam8_smmu.context * cam8_smmu.page;
	uint64_t ttbr0 = (uint64_t)kvtophys((vm_offset_t)l1) | ((uint64_t)cam8_smmu.context << 48);
	cam8_smmu.cb_base = cam8_smmu.smmu_base + cb_off;
	cam8_smmu.old_sctlr = rd(cam8_smmu.cb_base + SMMU_CB_SCTLR);
	wr(cam8_smmu.cb_base + SMMU_CB_SCTLR, 0u);
	wr(gr1 + SMMU_CBA2R(cam8_smmu.context), SMMU_CBA2R_64_BIT);
	wr(gr1 + SMMU_CBAR(cam8_smmu.context), SMMU_CBAR_STAGE_1);
	wr(cam8_smmu.cb_base + SMMU_CB_TCR2, SMMU_TCR2);
	wr(cam8_smmu.cb_base + SMMU_CB_TCR, SMMU_TCR_39_BITS);
	wr(cam8_smmu.cb_base + SMMU_CB_TTBR0, (uint32_t)ttbr0);
	wr(cam8_smmu.cb_base + SMMU_CB_TTBR0 + 4u, (uint32_t)(ttbr0 >> 32));
	wr(cam8_smmu.cb_base + SMMU_CB_TTBR1, 0u);
	wr(cam8_smmu.cb_base + SMMU_CB_TTBR1 + 4u, 0u);
	wr(cam8_smmu.cb_base + SMMU_CB_MAIR0, SMMU_MAIR0);
	wr(cam8_smmu.cb_base + SMMU_CB_FSR, rd(cam8_smmu.cb_base + SMMU_CB_FSR) | SMMU_FSR_ALL);
	wr(cam8_smmu.cb_base + SMMU_CB_TLBIASID, cam8_smmu.context);
	wr(cam8_smmu.cb_base + SMMU_CB_TLBSYNC, 0u);
	hakios_barrier();
	wr(cam8_smmu.cb_base + SMMU_CB_SCTLR, CAM_SMMU_SCTLR_ON);
	wr(cam8_smmu.smmu_base + SMMU_S2CR(cam8_smmu.match), cam8_smmu.context);
	wr(cam8_smmu.smmu_base + SMMU_SMR(cam8_smmu.match), (1u << 31) | CAM_IFE_STREAM);
	hakios_barrier();

	cam8_smmu.active = true;
	lck_mtx_unlock(&hakios_smmu_lock);
	say("cam8: smmu: mapped %u KB (%u slots) at IOVA 0x%llx stream=0x%x match=%u cb=%u\n",
	    bytes >> 10, slots, (unsigned long long)CAM_IFE_IOVA,
	    CAM_IFE_STREAM, cam8_smmu.match, cam8_smmu.context);
	return true;
}

static void
cam8_smmu_off(void)
{
	lck_mtx_lock(&hakios_smmu_lock);
	if (cam8_smmu.active && !cam8_smmu.bypassed) {
		wr(cam8_smmu.smmu_base + SMMU_SMR(cam8_smmu.match), cam8_smmu.old_smr);
		wr(cam8_smmu.smmu_base + SMMU_S2CR(cam8_smmu.match), cam8_smmu.old_s2cr);
		wr(cam8_smmu.cb_base + SMMU_CB_SCTLR, cam8_smmu.old_sctlr);
		wr(cam8_smmu.cb_base + SMMU_CB_TLBIASID, cam8_smmu.context);
		wr(cam8_smmu.cb_base + SMMU_CB_TLBSYNC, 0u);
		hakios_barrier();
		say("cam8: stage4: SMMU stream 0x%x released (match=%u cb=%u)\n",
		    CAM_IFE_STREAM, cam8_smmu.match, cam8_smmu.context);
	}
	cam8_smmu.active = false;
	lck_mtx_unlock(&hakios_smmu_lock);
}

static void
cam8_tpg_status(const char *when, vm_offset_t lite, vm_offset_t tpg)
{
	vm_offset_t wm = lite + IFE_WM0;
	uint32_t un = rd(lite + CSID_RX_UNMAP_HDR_0);
	uint32_t cp = rd(lite + CSID_RX_CPHY_HDR);

	say("cam8: stage4 %s: TPG st=0x%x irq=0x%x ctrl=0x%x cmd=0x%x | CSID top=0x%x rx=0x%x rdi0=0x%x\n",
	    when, rd(tpg + TPG_HW_STATUS), rd(tpg + TPG_TOP_IRQ_STATUS), rd(tpg + TPG_CTRL), rd(tpg + TPG_CTRL_CMD),
	    rd(lite + CSID_TOP_IRQ_STATUS), rd(lite + CSID_RX_IRQ_STATUS), rd(lite + CSID_RDI0_IRQ_STATUS));
	say("cam8: stage4 %s: CSID pkts=%u crc=%u long=0x%x short=0x%x/0x%x unmap=0x%x(DT=0x%x,WC=%u) cphy=0x%x\n",
	    when, rd(lite + CSID_RX_TOTAL_PKTS), rd(lite + CSID_RX_TOTAL_CRC_ERR), rd(lite + CSID_RX_LONG_PKT_0),
	    rd(lite + CSID_RX_SHORT_PKT_0), rd(lite + CSID_RX_SHORT_PKT_1),
	    un, (un >> 16) & 0x3fu, un & 0xffffu, cp);
	say("cam8: stage4 %s: CSID MISR=%x/%x/%x/%x | RDI0 camif0=0x%x halt=0x%x meas=0x%x\n",
	    when, rd(lite + CSID_RX_LANE0_MISR), rd(lite + CSID_RX_LANE0_MISR + 4u),
	    rd(lite + CSID_RX_LANE0_MISR + 8u), rd(lite + CSID_RX_LANE0_MISR + 12u),
	    rd(lite + CSID_RDI0_DEBUG_CAMIF0), rd(lite + CSID_RDI0_HALT_STATUS), rd(lite + CSID_RDI0_FMT_MEASURE0));
	say("cam8: stage4 %s: IFE top_irq=0x%x frm=%u | bus_irq=0x%x viol=0x%x ovf=0x%x sz=0x%x | WM0 cfg=0x%x dbg=0x%x addr=0x%x/0x%x\n",
	    when, rd(lite + IFE_TOP + IFE_TOP_IRQ_STATUS0), rd(lite + IFE_TOP + IFE_TOP_DIAG_FRM_CNT),
	    rd(lite + IFE_BUS + IFE_BUS_IRQ_STATUS0), rd(lite + IFE_BUS + IFE_BUS_VIOLATION),
	    rd(lite + IFE_BUS + IFE_BUS_OVERFLOW), rd(lite + IFE_BUS + IFE_BUS_SIZE_VIOLATION),
	    rd(wm + WM_CFG), rd(wm + WM_DEBUG_STATUS_0), rd(wm + WM_ADDR_STATUS_0), rd(wm + WM_ADDR_STATUS_0 + 4u));
	if (cam8_smmu.active && !cam8_smmu.bypassed && cam8_smmu.cb_base != 0) {
		say("cam8: stage4 %s: SMMU cb%u FSR=0x%x FAR=0x%x%08x FSYNR0=0x%x | sGFSR=0x%x sGFSYNR1=0x%x\n",
		    when, cam8_smmu.context, rd(cam8_smmu.cb_base + SMMU_CB_FSR),
		    rd(cam8_smmu.cb_base + SMMU_CB_FAR + 4u), rd(cam8_smmu.cb_base + SMMU_CB_FAR),
		    rd(cam8_smmu.cb_base + SMMU_CB_FSYNR0),
		    rd(cam8_smmu.smmu_base + SMMU_SGFSR), rd(cam8_smmu.smmu_base + SMMU_SGFSYNR1));
	}
}

static void
cam8_tpg_buffer(void)
{
	const uint8_t *b = (const uint8_t *)cam8_smmu.buf;
	uint32_t changed = 0, last = 0;
	char text[180];

	flush_dcache64((addr64_t)cam8_smmu.buf, CAM_IFE_BYTES, FALSE);
	for (uint32_t i = 0; i < CAM_IFE_BYTES; i++) {
		if (b[i] != CAM_IFE_FILL) {
			changed++;
			last = i;
		}
	}
	say("cam8: stage4: buffer %u / %u bytes written (last=0x%x, 1 frame=%u)\n",
	    changed, CAM_IFE_BYTES, last, TP_FRAME);
	for (uint32_t row = 0; row < TP_H; row += TP_H / 4) {
		int n = snprintf(text, sizeof(text), "line %3u:", row);
		for (uint32_t x = 0; x < TP_LINE; x += TP_LINE / 16) {
			n += snprintf(text + n, sizeof(text) - (size_t)n, " %02x%02x",
			    b[row * TP_LINE + x], b[row * TP_LINE + x + 1]);
		}
		say("cam8: stage4: %s\n", text);
	}
}

static void
cam8_tpg_stop(vm_offset_t lite, vm_offset_t tpg)
{
	wr(tpg + TPG_CTRL_CMD, 0u);
	wr(lite + IFE_WM0 + WM_CFG, 0u);
	wr(lite + CSID_RDI0_CTRL, 0u);
	wr(lite + CSID_RDI0_CFG0, rd(lite + CSID_RDI0_CFG0) & ~(1u << 31));
	wr(lite + CSID_RUP_AUP_CMD, CSID_RDI0_RUP_AUP_MASK);
	delay(100);
	wr(lite + CSID_RX_CFG0, 0u);
	wr(lite + CSID_RX_CFG1, 0u);
}

static uint32_t
cam8_tpg_run_variant(unsigned v, vm_offset_t lite, vm_offset_t tpg)
{
	vm_offset_t wm = lite + IFE_WM0;
	uint32_t frame_incr = (TP_FRAME + 4095u) & ~4095u;
	bool cphy = (v == 2 || v == 4);
	bool latch = (v == 0);
	uint32_t lanes = cphy ? 3u : 4u;

	say("cam8: stage4: ---- variant %u: %s %u lanes, latch=%s%s ----\n",
	    v, cphy ? "C-PHY" : "D-PHY", lanes, latch ? "on" : "off",
	    v >= 3 ? ", CSIPHY0 clks on" : "");

	/* CSID-lite0 reset */
	wr(lite + CSID_TOP_IRQ_CLEAR, 0xffffffffu);
	wr(lite + CSID_RX_IRQ_CLEAR, 0x0fffffffu);
	wr(lite + CSID_RDI0_IRQ_CLEAR, 0x7fffu);
	wr(lite + CSID_IRQ_CMD, 1u);
	wr(lite + CSID_TOP_IRQ_MASK, 1u);
	wr(lite + CSID_RESET_CFG, (1u << 4) | 1u);
	wr(lite + CSID_RESET_CMD, 1u);
	for (unsigned i = 0; i < 100 && !(rd(lite + CSID_TOP_IRQ_STATUS) & 1u); i++) {
		delay(10);
	}
	say("cam8: stage4: CSID-lite0 reset: top=0x%x (%s)\n",
	    rd(lite + CSID_TOP_IRQ_STATUS), (rd(lite + CSID_TOP_IRQ_STATUS) & 1u) ? "done" : "NOT DONE");
	wr(lite + CSID_TOP_IRQ_CLEAR, 0xffffffffu);
	wr(lite + CSID_IRQ_CMD, 1u);
	wr(lite + CSID_TOP_IRQ_MASK, 0xffffffffu);
	wr(lite + CSID_RX_IRQ_MASK, 0x0fffffffu);
	wr(lite + CSID_RDI0_IRQ_MASK, 0x7fffu);

	/* CSID-lite0 RX from TPG13 (mux on, tpg_num_sel=1, ECC/MISR) */
	wr(lite + CSID_RX_CFG0, ((cphy ? 0x210u : 0x3210u) << 4) | (lanes - 1u) |
	    ((cphy ? 1u : 0u) << 24) | (1u << 28) | (1u << 27));
	wr(lite + CSID_RX_CFG1, (1u << 0) | (1u << 6) | (latch ? (1u << 13) : 0u));
	wr(lite + CSID_RX_CAPTURE_CTRL, (1u << 0) | (1u << 1));

	/* CSID-lite0 RDI0: VC 0, DT 0x2b (RAW10), payload only (0xf), timestamps on */
	wr(lite + CSID_RDI0_CFG0, (0u << 22) | (TP_DT << 16) | (0xfu << 12) | (1u << 6) | (2u << 8));
	wr(lite + CSID_RDI0_CFG0, rd(lite + CSID_RDI0_CFG0) | (1u << 31));

	/* IFE-lite0 top + bus + WM0 (bus ver3, PLAIN128, expanded_memory >> 8) */
	wr(lite + IFE_TOP + IFE_TOP_IRQ_CLEAR0, 0xffffffffu);
	wr(lite + IFE_TOP + IFE_TOP_IRQ_CMD, 1u);
	wr(lite + IFE_TOP + IFE_TOP_IRQ_MASK0, 0x30000u);
	wr(lite + IFE_BUS + IFE_BUS_IRQ_CLEAR0, 0xffffffffu);
	wr(lite + IFE_BUS + IFE_BUS_IRQ_CMD, 1u);
	wr(lite + IFE_BUS + IFE_BUS_IRQ_MASK0, 0xd0000000u | (1u << 16));

	wr(wm + WM_PACKER_CFG, 0u);
	wr(wm + WM_MMU_PREFETCH_CFG, 1u);
	wr(wm + WM_MMU_PREFETCH_MAX, 0xffffffffu);
	wr(wm + WM_IMAGE_CFG0, (TP_H << 16) | ((TP_LINE + 15u) / 16u));
	wr(wm + WM_IMAGE_CFG1, 0u);
	wr(wm + WM_IMAGE_CFG2, TP_LINE);
	wr(wm + WM_IRQ_SUBSAMPLE_PERIOD, 0u);
	wr(wm + WM_IRQ_SUBSAMPLE_PATTERN, 1u);
	wr(wm + WM_IMAGE_ADDR, (uint32_t)(CAM_IFE_IOVA >> 8));
	wr(wm + WM_ADDR_CFG, (uint32_t)(CAM_IFE_IOVA & 0xffu));
	wr(wm + WM_FRAME_INCR, frame_incr >> 8);
	wr(wm + WM_CFG, 1u);

	/* Unified RUP/AUP for RDI0 on csid-lite975, then resume RDI0 */
	wr(lite + CSID_RUP_AUP_CMD, CSID_RDI0_RUP_AUP_MASK);
	wr(lite + CSID_RDI0_CTRL, 1u);
	if (v == 0) {
		cam8_tpg_status("armed", lite, tpg);
	}

	/* TPG13 (tpg_hw_v_1_4: reset, VC0/DT0 640x480 RAW10 color bars, handshake, test on) */
	wr(tpg + TPG_CTRL, 0u);
	wr(tpg + TPG_TOP_IRQ_MASK, 0u);
	wr(tpg + TPG_TOP_IRQ_CLEAR, 1u);
	wr(tpg + TPG_IRQ_CMD, 1u);
	wr(tpg + TPG_CTRL_CMD, 1u);
	delay(100);
	wr(tpg + TPG_VC0_DT0_CFG0, (TP_W << 16) | TP_H);
	wr(tpg + TPG_VC0_DT0_CFG1, TP_DT);
	wr(tpg + TPG_VC0_DT0_CFG2, (2u << 28) | 0x8u);
	wr(tpg + TPG_VC0_COLOR_BARS, 0u);
	wr(tpg + TPG_VC0_HBI, 0x800u);
	wr(tpg + TPG_VC0_VBI, 0x400u);
	wr(tpg + TPG_VC0_THROTTLE, 0u);
	wr(tpg + TPG_VC0_LFSR_SEED, 0x12345678u);
	wr(tpg + TPG_VC0_CFG0, (TP_FRAMES << 16) | 0u);
	wr(tpg + TPG_TOP_IRQ_MASK, 3u);
	wr(tpg + TPG_CTRL, ((lanes - 1u) << 4) | ((cphy ? 1u : 0u) << 3) | (0x0au << 16));

	/* TPG 1.4 register update handshake: test on -> test off -> wait irq bit 1 -> test on */
	wr(tpg + TPG_CTRL_CMD, 1u << 4);
	wr(tpg + TPG_CTRL_CMD, 0u);
	for (unsigned i = 0; i < 1000 && !(rd(tpg + TPG_TOP_IRQ_STATUS) & 2u); i++) {
		delay(10);
	}
	say("cam8: stage4: TPG13 handshake irq=0x%x (%s)\n",
	    rd(tpg + TPG_TOP_IRQ_STATUS), (rd(tpg + TPG_TOP_IRQ_STATUS) & 2u) ? "update done" : "NO UPDATE");
	wr(tpg + TPG_TOP_IRQ_CLEAR, rd(tpg + TPG_TOP_IRQ_STATUS));
	wr(tpg + TPG_IRQ_CMD, 1u);
	wr(tpg + TPG_CTRL_CMD, 1u << 4);

	hakios_wait_ms(300, false);
	cam8_tpg_status("+300ms", lite, tpg);
	uint32_t pkts = rd(lite + CSID_RX_TOTAL_PKTS);
	cam8_tpg_stop(lite, tpg);
	say("cam8: stage4: variant %u -> %u packets\n", v, pkts);
	return pkts;
}

static void
cam8_stage4_tpg(vm_offset_t camcc, vm_offset_t lite, vm_offset_t tpg)
{
	say("cam8: ---- stage 4: TPG13 -> CSID-lite0 -> IFE-lite0 -> RAM (SMMU 0x1c00) ----\n");
	say("cam8: stage4: IFE_LITE0 top=0x%08x bus=0x%08x\n",
	    rd(lite + IFE_TOP), rd(lite + IFE_BUS));
	if (!cam8_smmu_on(CAM_IFE_BYTES)) {
		return;
	}
	uint32_t pkts = 0;
	bool phy0_on = false;
	for (unsigned v = 0; v < 5 && pkts == 0; v++) {
		if (v == 3) {
			(void)cam8_rcg_set(camcc, CAMCC_CSI0PHYTIMER_RCG, 2u, 5u, "csi0phytimer");
			(void)cam8_cbcr_set(camcc, CAMCC_CSI0PHYTIMER_CBCR, true);
			(void)cam8_cbcr_set(camcc, CAMCC_CSIPHY0_CBCR, true);
			phy0_on = true;
		}
		pkts = cam8_tpg_run_variant(v, lite, tpg);
	}
	cam8_tpg_status("stopped", lite, tpg);
	cam8_tpg_buffer();
	cam8_smmu_off();
	if (phy0_on) {
		cam8_cbcr_set(camcc, CAMCC_CSIPHY0_CBCR, false);
		cam8_cbcr_set(camcc, CAMCC_CSI0PHYTIMER_CBCR, false);
	}
}

/* ---- Stage 5: Front OV20B40 -> CSIPHY4 (v2.2.1) -> CSID-lite0 -> IFE-lite0 -> RAM ---- */

static void
cam8_csiphy_2ph_phase1(vm_offset_t phy, uint32_t base)
{
	/* Phase 1: csiphy_2ph_v2_2_1_reg [0..24] bias/power-up */
	wr(phy + base + 0x94u, 0x00u);
	wr(phy + base + 0xa0u, 0x00u);
	wr(phy + base + 0x90u, 0x0fu);
	wr(phy + base + 0x98u, 0x08u);
	wr(phy + base + 0x94u, 0x07u);
	delay(209);
}

static void
cam8_csiphy_2ph_phase2(vm_offset_t phy, uint32_t base, bool clk_lane, uint8_t settle)
{
	/* Phase 2: exact csiphy_2ph_v2_2_1_reg_o10u [25..86] (onyx DT: qcom,csiphy-v2.2.1-o10u) */
	wr(phy + base + 0x30u, 0x00u);
	if (clk_lane) {
		wr(phy + base + 0x28u, 0x04u);
		wr(phy + base + 0x00u, 0x80u);
		wr(phy + base + 0x0cu, 0xffu);
		wr(phy + base + 0x38u, 0x1fu);
	} else {
		wr(phy + base + 0x00u, 0x88u);
		wr(phy + base + 0x38u, 0xfeu);
	}
	wr(phy + base + 0x2cu, 0x01u);
	wr(phy + base + 0x34u, 0x0fu);
	wr(phy + base + 0x1cu, 0x0au);
	wr(phy + base + 0x14u, 0x20u);
	wr(phy + base + 0x3cu, 0xb8u);
	wr(phy + base + 0x04u, 0x0cu);
	wr(phy + base + 0x20u, 0x00u);
	wr(phy + base + 0x08u, settle);
	wr(phy + base + 0x10u, 0x72u);
}

static void
cam8_csiphy_common_prog(vm_offset_t phy)
{
	/* csiphy_common_reg_2_2_1 (D-PHY) */
	wr(phy + 0x1084u, 0x00u);
	wr(phy + 0x108cu, 0x00u);
	delay(1);
	wr(phy + 0x101cu, 0x7au);
	wr(phy + 0x1018u, 0x01u);
}

static vm_offset_t
cam8_csiphy4_on(vm_offset_t rsc, const struct cmd_db_header *hdr, size_t db_sz,
    vm_offset_t camcc, vm_offset_t cpas, uint8_t settle)
{
	static const uint16_t irq_regs[] = {
		0x102c, 0x1030, 0x1034, 0x1038, 0x103c, 0x1040, 0x1044, 0x1048, 0x104c, 0x1050, 0x1054,
	};
	static const uint8_t irq_vals[] = {
		0xff, 0xff, 0xfb, 0xff, 0x7f, 0xff, 0xff, 0xef, 0xff, 0xff, 0xff,
	};
	static const uint32_t lane_bases[5] = { 0x0e00u, 0x0000u, 0x0400u, 0x0800u, 0x0c00u };

	/* csi-vdd-0p9 = ldob2 (880 mV), csi-vdd-1p2 = ldob4 (1200 mV) */
	uint32_t a_0p9 = hakios_cmd_db_address(hdr, db_sz, "ldob2");
	uint32_t a_1p2 = hakios_cmd_db_address(hdr, db_sz, "ldob4");
	bool p09 = a_0p9 ? cam8_vrm_set(rsc, a_0p9, 880, true, true) : false;
	bool p12 = a_1p2 ? cam8_vrm_set(rsc, a_1p2, 1200, true, true) : false;
	say("cam8: stage5: CSIPHY4 rails ldob2(0p9)=%d ldob4(1p2)=%d\n", p09, p12);
	if (!p09 || !p12) {
		return 0;
	}

	/* Route CSIPHY4 + MCLK4 from AON to main path */
	uint32_t aon = rd(cpas + CPAS_AON_CAM_SEL0);
	wr(cpas + CPAS_AON_CAM_SEL0, aon & ~((1u << 0) | (1u << 8)));
	say("cam8: stage5: CPAS AON_SEL0 0x%x -> 0x%x\n", aon, rd(cpas + CPAS_AON_CAM_SEL0));

	/* csi0phytimer/csiphy0 (for shared common regs) + csi4phytimer (400 MHz) + csiphy4 branch */
	(void)cam8_rcg_set(camcc, CAMCC_CSI0PHYTIMER_RCG, 2u, 5u, "csi0phytimer");
	(void)cam8_cbcr_set(camcc, CAMCC_CSI0PHYTIMER_CBCR, true);
	(void)cam8_cbcr_set(camcc, CAMCC_CSIPHY0_CBCR, true);
	if (!cam8_rcg_set(camcc, CAMCC_CSI4PHYTIMER_RCG, 2u, 5u, "csi4phytimer") ||
	    !cam8_cbcr_set(camcc, CAMCC_CSI4PHYTIMER_CBCR, true) ||
	    !cam8_cbcr_set(camcc, CAMCC_CSIPHY4_CBCR, true)) {
		say("cam8: stage5: CSIPHY4 clocks failed\n");
		return 0;
	}

	vm_offset_t phy0 = ml_io_map(CSIPHY0_PHYS, CSIPHY_SIZE);
	vm_offset_t phy = ml_io_map(CSIPHY0_PHYS + 4UL * CSIPHY_SIZE, CSIPHY_SIZE);
	if (phy == 0) {
		return 0;
	}

	/* Enter reset (csiphy_reset_enter_reg_2_2_1) */
	wr(phy + PHY_RESET, 0x01u);
	delay(20);

	/* Program csiphy_common_reg_2_2_1 on CSIPHY0 (shared bias/refgen) and CSIPHY4 */
	if (phy0 != 0) {
		cam8_csiphy_common_prog(phy0);
	}
	cam8_csiphy_common_prog(phy);

	/* 4 data lanes + clock lane */
	wr(phy + PHY_LANE_ENABLE, 0xd5u);

	/* Phase 1 on ALL 5 lanes first, then Phase 2 on ALL 5 lanes (exact csiphy_2ph_v2_2_1_reg order) */
	for (unsigned i = 0; i < 5; i++) {
		cam8_csiphy_2ph_phase1(phy, lane_bases[i]);
	}
	for (unsigned i = 0; i < 5; i++) {
		cam8_csiphy_2ph_phase2(phy, lane_bases[i], i == 0, settle);
	}

	/* Clear and unmask IRQs (csiphy_v2_2_1: clear0=0x1058, cmd=0x1028, mask=0x102c..0x1054) */
	for (unsigned i = 0; i < sizeof(irq_regs) / sizeof(irq_regs[0]); i++) {
		wr(phy + PHY_IRQ_CLEAR0 + i * 4u, 0xffu);
		wr(phy + irq_regs[i], irq_vals[i]);
	}
	wr(phy + PHY_IRQ_CLEAR_CMD, 1u);
	wr(phy + PHY_IRQ_CLEAR_CMD, 0u);

	delay(100);
	wr(phy + PHY_RESET, 0x02u); /* D-PHY reset exit */
	delay(10);

	say("cam8: stage5: CSIPHY4 ready: lane_en=0x%x rst=0x%x settle=0x%x clk0=0x%x cmn_st=0x%x\n",
	    rd(phy + PHY_LANE_ENABLE), rd(phy + PHY_RESET), rd(phy + 0x0008u),
	    rd(phy + 0x0e00u), rd(phy + PHY_COMMON_STATUS));
	return phy;
}

/* CSIPHY3 C-PHY 3-trio bring-up (csiphy_3ph_v2_2_1_reg + datarate_221_1p7Gsps from onyx camera.ko) */
static vm_offset_t
cam8_csiphy3_cphy_on(vm_offset_t rsc, const struct cmd_db_header *hdr, size_t db_sz,
    vm_offset_t camcc, uint8_t settle)
{
	static const uint16_t irq_regs[] = {
		0x102c, 0x1030, 0x1034, 0x1038, 0x103c, 0x1040, 0x1044, 0x1048, 0x104c, 0x1050, 0x1054,
	};
	static const uint8_t irq_vals[] = {
		0xff, 0xff, 0xfb, 0xff, 0x7f, 0xff, 0xff, 0xef, 0xff, 0xff, 0xff,
	};
	static const uint32_t trio_bases[3] = { 0x0200u, 0x0600u, 0x0a00u };

	uint32_t a_0p9 = hakios_cmd_db_address(hdr, db_sz, "ldob2");
	uint32_t a_1p2 = hakios_cmd_db_address(hdr, db_sz, "ldob4");
	bool p09 = a_0p9 ? cam8_vrm_set(rsc, a_0p9, 880, true, true) : false;
	bool p12 = a_1p2 ? cam8_vrm_set(rsc, a_1p2, 1200, true, true) : false;
	say("cam8: stage5: CSIPHY3 rails ldob2(0p9)=%d ldob4(1p2)=%d\n", p09, p12);
	if (!p09 || !p12) {
		return 0;
	}

	/* Shared CSIPHY0 + CSIPHY3 timer (400 MHz) + CSIPHY3 branch */
	(void)cam8_rcg_set(camcc, CAMCC_CSI0PHYTIMER_RCG, 2u, 5u, "csi0phytimer");
	(void)cam8_cbcr_set(camcc, CAMCC_CSI0PHYTIMER_CBCR, true);
	(void)cam8_cbcr_set(camcc, CAMCC_CSIPHY0_CBCR, true);
	if (!cam8_rcg_set(camcc, CAMCC_CSI3PHYTIMER_RCG, 2u, 5u, "csi3phytimer") ||
	    !cam8_cbcr_set(camcc, CAMCC_CSI3PHYTIMER_CBCR, true) ||
	    !cam8_cbcr_set(camcc, CAMCC_CSIPHY3_CBCR, true)) {
		say("cam8: stage5: CSIPHY3 clocks failed\n");
		return 0;
	}

	vm_offset_t phy0 = ml_io_map(CSIPHY0_PHYS, CSIPHY_SIZE);
	vm_offset_t phy = ml_io_map(CSIPHY0_PHYS + 3UL * CSIPHY_SIZE, CSIPHY_SIZE);
	if (phy == 0) {
		return 0;
	}

	/* Enter reset (csiphy_reset_enter_reg_2_2_1) */
	wr(phy + PHY_RESET, 0x01u);
	delay(20);

	/* Common registers: shared bias/refgen on CSIPHY0, C-PHY mode (0x108c=0x0e) on CSIPHY3 */
	if (phy0 != 0) {
		cam8_csiphy_common_prog(phy0);
	}
	wr(phy + 0x1084u, 0x00u);
	wr(phy + 0x108cu, 0x0eu);
	delay(1);
	wr(phy + 0x101cu, 0x7au);
	wr(phy + 0x1018u, 0x01u);

	/* 3 C-PHY trios (bits 1, 3, 5 = 0x2a) */
	wr(phy + PHY_LANE_ENABLE, 0x2au);

	/* Phase 1 (power-up) on all 3 trios first (exact csiphy_3ph_v2_2_1_reg order) */
	for (unsigned t = 0; t < 3u; t++) {
		uint32_t b = trio_bases[t];
		wr(phy + b + 0x0f4u, 0x00u);
		wr(phy + b + 0x0f8u, 0x00u);
		wr(phy + b + 0x0fcu, 0x00u);
		wr(phy + b + 0x0f0u, 0xefu);
		delay(211);
	}

	/* Phase 2 (lane config + datarate_221_1p7Gsps) on all 3 trios */
	for (unsigned t = 0; t < 3u; t++) {
		uint32_t b = trio_bases[t];
		wr(phy + b + 0x004u, 0x00u);
		wr(phy + b + 0x0e4u, 0x00u);
		wr(phy + b + 0x0e8u, 0x7fu);
		wr(phy + b + 0x0ecu, 0x7fu);
		wr(phy + b + 0x018u, 0x3eu);
		wr(phy + b + 0x01cu, 0x41u);
		wr(phy + b + 0x020u, 0x41u);
		wr(phy + b + 0x024u, 0x7fu);
		wr(phy + b + 0x028u, 0x00u);
		wr(phy + b + 0x02cu, 0x00u);
		wr(phy + b + 0x064u, 0x01u);
		wr(phy + b + 0x044u, 0xb2u);
		wr(phy + b + 0x110u, 0x35u);
		wr(phy + b + 0x0bcu, 0xd0u);
		wr(phy + b + 0x054u, 0x00u);
		wr(phy + b + 0x040u, 0x00u);
		wr(phy + b + 0x060u, 0xa8u);
		wr(phy + b + 0x084u, 0x00u);
		wr(phy + b + 0x090u, 0x02u);
		/* datarate_221_1p7Gsps */
		wr(phy + b + 0x068u, 0xf1u);
		wr(phy + b + 0x094u, 0x01u);
		wr(phy + b + 0x078u, 0x2eu);
		wr(phy + b + 0x088u, 0x20u);
		wr(phy + b + 0x06cu, 0x05u);
		wr(phy + b + 0x08cu, 0x37u);
		wr(phy + b + 0x070u, 0x00u);
		wr(phy + b + 0x074u, 0x03u);
		wr(phy + b + 0x00cu, settle);
		wr(phy + b + 0x008u, 0x00u);
		wr(phy + b + 0x010u, 0x00u);
		wr(phy + b + 0x014u, 0x09u);
	}

	/* Clear and unmask IRQs */
	for (unsigned i = 0; i < sizeof(irq_regs) / sizeof(irq_regs[0]); i++) {
		wr(phy + PHY_IRQ_CLEAR0 + i * 4u, 0xffu);
		wr(phy + irq_regs[i], irq_vals[i]);
	}
	wr(phy + PHY_IRQ_CLEAR_CMD, 1u);
	wr(phy + PHY_IRQ_CLEAR_CMD, 0u);

	delay(100);
	wr(phy + PHY_RESET, 0x0eu); /* C-PHY reset exit (csiphy_reset_exit_reg_2_2_1) */
	delay(10);

	say("cam8: stage5: CSIPHY3 (C-PHY) ready: lane_en=0x%x rst=0x%x settle=0x%x/%x/%x cdr=0x%x/%x cmn_st=0x%x\n",
	    rd(phy + PHY_LANE_ENABLE), rd(phy + PHY_RESET),
	    rd(phy + 0x020cu), rd(phy + 0x060cu), rd(phy + 0x0a0cu),
	    rd(phy + 0x0278u), rd(phy + 0x028cu), rd(phy + PHY_COMMON_STATUS));
	return phy;
}

static inline vm_offset_t
cam8_buf_va(unsigned idx)
{
	return cam8_smmu.buf + (vm_offset_t)idx * SN5_SLOT_BYTES;
}

static inline uint32_t
cam8_buf_iova8(unsigned idx)
{
	return (uint32_t)((CAM_IFE_IOVA + (uint64_t)idx * SN5_SLOT_BYTES) >> 8);
}

static void
cam8_wm_queue(vm_offset_t lite, uint32_t iova8)
{
	vm_offset_t wm = lite + IFE_WM0;

	wr(wm + WM_IMAGE_ADDR, iova8);
	wr(wm + WM_ADDR_CFG, 0u);
	wr(lite + CSID_RUP_AUP_CMD, CSID_RDI0_RUP_AUP_MASK);
}

struct cam8_ae {
	uint32_t vts, exposure, gain;
};

static bool
cam8_ov20b40_ae_write(struct i2c_gpio *bus, const struct cam8_ae *a)
{
	uint8_t hold = 0x01, l1 = 0x11, l2 = 0xa1;
	uint8_t vts[2] = { (uint8_t)(a->vts >> 8), (uint8_t)a->vts };
	uint8_t et[3] = { (uint8_t)(a->exposure >> 16), (uint8_t)(a->exposure >> 8), (uint8_t)a->exposure };
	uint8_t gain[5] = { (uint8_t)(a->gain >> 8), (uint8_t)a->gain, 0x01, 0x00, 0x00 };

	return cam8_i2c_write_burst(bus, 0x10, 0x3208, &hold, 1) &&
	    cam8_i2c_write_burst(bus, 0x10, 0x380e, vts, 2) &&
	    cam8_i2c_write_burst(bus, 0x10, 0x3500, et, 3) &&
	    cam8_i2c_write_burst(bus, 0x10, 0x3508, gain, 5) &&
	    cam8_i2c_write_burst(bus, 0x10, 0x3208, &l1, 1) &&
	    cam8_i2c_write_burst(bus, 0x10, 0x3208, &l2, 1);
}

static bool
cam8_imx882_ae_write(struct i2c_gpio *bus, const struct cam8_ae *a)
{
	uint8_t hold = 0x01, rel = 0x00;
	uint8_t fll[2] = { (uint8_t)(a->vts >> 8), (uint8_t)a->vts };
	uint8_t cit[2] = { (uint8_t)(a->exposure >> 8), (uint8_t)a->exposure };
	/* Sony IMX882 gain register: reg = 16384 - 16384 / gain_real, where a->gain is linear (256 = 1.0x) */
	uint32_t g = (a->gain < IMX882_GAIN_UNITY) ? IMX882_GAIN_UNITY : a->gain;
	uint32_t reg_g = 16384u - (16384u * IMX882_GAIN_UNITY) / g;
	if (reg_g > 0x3c00u) {
		reg_g = 0x3c00u;
	}
	uint8_t ag[2] = { (uint8_t)(reg_g >> 8), (uint8_t)reg_g };

	return cam8_i2c_write_burst(bus, 0x10, 0x0104, &hold, 1) &&
	    cam8_i2c_write_burst(bus, 0x10, 0x0340, fll, 2) &&
	    cam8_i2c_write_burst(bus, 0x10, 0x0202, cit, 2) &&
	    cam8_i2c_write_burst(bus, 0x10, 0x0204, ag, 2) &&
	    cam8_i2c_write_burst(bus, 0x10, 0x0104, &rel, 1);
}

static bool
cam8_sensor_ae_write(const struct cam8_sensor_cfg *cfg, struct i2c_gpio *bus, const struct cam8_ae *a)
{
	return (cfg->ios_id == CAM8_IOS_WIDE_ID)
	    ? cam8_imx882_ae_write(bus, a)
	    : cam8_ov20b40_ae_write(bus, a);
}

/* Mean brightness (0-239 above black level 16) over a 64 x 48 grid of RAW10 high bytes */
static uint32_t
cam8_frame_mean(const struct cam8_sensor_cfg *cfg, vm_offset_t buf, uint32_t stride)
{
	uint32_t sum = 0;

	for (uint32_t gy = 0; gy < 48u; gy++) {
		vm_offset_t row = buf + ((gy * cfg->h) / 48u + cfg->h / 96u) * stride;

		for (uint32_t gx = 0; gx < 64u; gx++) {
			uint32_t x = (gx * cfg->w) / 64u + cfg->w / 128u;
			vm_offset_t p = row + (x / 4u) * 5u;
			uint8_t v;

			flush_dcache64((addr64_t)p, 64, FALSE);
			v = *(volatile uint8_t *)p;
			sum += (v > 16u) ? (v - 16u) : 0u;
		}
	}
	return sum / (64u * 48u);
}

static void
cam8_ae_step(const struct cam8_sensor_cfg *cfg, struct cam8_ae *a, uint32_t mean, uint32_t target)
{
	uint64_t total = (uint64_t)a->exposure * a->gain;
	uint32_t ratio = mean ? (target * 256u) / mean : (4u * 256u);

	if (ratio > 4u * 256u) {
		ratio = 4u * 256u;
	} else if (ratio < 64u) {
		ratio = 64u;
	}
	uint64_t want = total * ratio / 256u;
	a->vts = cfg->vts_min;
	a->gain = cfg->gain_unity;
	a->exposure = (uint32_t)(want / cfg->gain_unity);
	if (a->exposure > a->vts - cfg->margin) {
		a->exposure = a->vts - cfg->margin;
		a->gain = (uint32_t)(want / a->exposure);
		if (a->gain > cfg->gain_max) {
			a->gain = cfg->gain_max;
			a->exposure = (uint32_t)(want / a->gain);
			if (a->exposure > cfg->vts_max - cfg->margin) {
				a->exposure = cfg->vts_max - cfg->margin;
			}
			if (a->exposure + cfg->margin > a->vts) {
				a->vts = a->exposure + cfg->margin;
			}
		}
	}
	if (a->exposure < 8u) {
		a->exposure = 8u;
	}
}

static void
cam8_stage5_diag(const char *tag, vm_offset_t lite, vm_offset_t phy)
{
	vm_offset_t wm = lite + IFE_WM0;
	uint32_t un = rd(lite + CSID_RX_UNMAP_HDR_0);

	say("cam8: %s: CSIPHY4 lanes=%x/%x/%x/%x clk=%x cmn=%x | irq0..7=%x/%x/%x/%x/%x/%x/%x/%x\n",
	    tag, rd(phy + 0x00c0u), rd(phy + 0x04c0u), rd(phy + 0x08c0u), rd(phy + 0x0cc0u), rd(phy + 0x0ec0u),
	    rd(phy + PHY_COMMON_STATUS),
	    rd(phy + PHY_IRQ_STATUS0), rd(phy + PHY_IRQ_STATUS0 + 4u),
	    rd(phy + PHY_IRQ_STATUS0 + 8u), rd(phy + PHY_IRQ_STATUS0 + 12u),
	    rd(phy + PHY_IRQ_STATUS0 + 16u), rd(phy + PHY_IRQ_STATUS0 + 20u),
	    rd(phy + PHY_IRQ_STATUS0 + 24u), rd(phy + PHY_IRQ_STATUS0 + 28u));
	say("cam8: %s: CSID top=0x%x rx=0x%x rdi0=0x%x | pkts=%u crc=%u long=0x%x short=0x%x/%x unmap=0x%x(DT=0x%x,WC=%u)\n",
	    tag, rd(lite + CSID_TOP_IRQ_STATUS), rd(lite + CSID_RX_IRQ_STATUS), rd(lite + CSID_RDI0_IRQ_STATUS),
	    rd(lite + CSID_RX_TOTAL_PKTS), rd(lite + CSID_RX_TOTAL_CRC_ERR),
	    rd(lite + CSID_RX_LONG_PKT_0), rd(lite + CSID_RX_SHORT_PKT_0), rd(lite + CSID_RX_SHORT_PKT_1),
	    un, (un >> 16) & 0x3fu, un & 0xffffu);
	say("cam8: %s: CSID MISR=%x/%x/%x/%x | RDI0 camif0=0x%x halt=0x%x meas=0x%x\n",
	    tag, rd(lite + CSID_RX_LANE0_MISR), rd(lite + CSID_RX_LANE0_MISR + 4u),
	    rd(lite + CSID_RX_LANE0_MISR + 8u), rd(lite + CSID_RX_LANE0_MISR + 12u),
	    rd(lite + CSID_RDI0_DEBUG_CAMIF0), rd(lite + CSID_RDI0_HALT_STATUS), rd(lite + CSID_RDI0_FMT_MEASURE0));
	say("cam8: %s: IFE top_irq=0x%x frm=%u | bus_irq=0x%x viol=0x%x ovf=0x%x sz=0x%x | WM0 cfg=0x%x dbg=0x%x addr=0x%x/0x%x\n",
	    tag, rd(lite + IFE_TOP + IFE_TOP_IRQ_STATUS0), rd(lite + IFE_TOP + IFE_TOP_DIAG_FRM_CNT),
	    rd(lite + IFE_BUS + IFE_BUS_IRQ_STATUS0), rd(lite + IFE_BUS + IFE_BUS_VIOLATION),
	    rd(lite + IFE_BUS + IFE_BUS_OVERFLOW), rd(lite + IFE_BUS + IFE_BUS_SIZE_VIOLATION),
	    rd(wm + WM_CFG), rd(wm + WM_DEBUG_STATUS_0), rd(wm + WM_ADDR_STATUS_0), rd(wm + WM_ADDR_STATUS_0 + 4u));
	if (cam8_smmu.active && !cam8_smmu.bypassed && cam8_smmu.cb_base != 0) {
		say("cam8: %s: SMMU cb%u FSR=0x%x FAR=0x%x%08x FSYNR0=0x%x | sGFSR=0x%x sGFSYNR1=0x%x\n",
		    tag, cam8_smmu.context, rd(cam8_smmu.cb_base + SMMU_CB_FSR),
		    rd(cam8_smmu.cb_base + SMMU_CB_FAR + 4u), rd(cam8_smmu.cb_base + SMMU_CB_FAR),
		    rd(cam8_smmu.cb_base + SMMU_CB_FSYNR0),
		    rd(cam8_smmu.smmu_base + SMMU_SGFSR), rd(cam8_smmu.smmu_base + SMMU_SGFSYNR1));
	}
}

/* ---- Stage 7: /dev/hakios-camera character device for Darwin (cameracaptured / Camera.app) ---- */
enum { CAM8_B_FREE, CAM8_B_HW, CAM8_B_READY, CAM8_B_HELD };

static lck_grp_t *cam8_lck_grp;
static lck_mtx_t *cam8_mtx;
static int cam8_dev_major = -1;
static bool cam8_node_made;
static volatile bool cam8_want, cam8_fault;
static volatile uint32_t cam8_gen, cam8_run_gen;
static uint32_t cam8_buf_state[SN7_NBUF];
static uint32_t cam8_buf_readers[SN7_NBUF];
static int cam8_ready_idx = -1;
static uint64_t cam8_ready_seq;
static struct hakios_camera_frame cam8_buf_meta[SN7_NBUF];

#define CAM8_READER_SLOTS 4
static struct { int pid; uint64_t seq; } cam8_readers[CAM8_READER_SLOTS];

static struct {
	bool pending;
	uint32_t lines, gain, frame_lines;
} cam8_cmd_exposure;
static bool cam8_user_ae;

static uint64_t *
cam8_reader_seq(int pid)
{
	int free_i = -1, oldest_i = 0;

	for (int k = 0; k < CAM8_READER_SLOTS; k++) {
		if (cam8_readers[k].pid == pid) {
			return &cam8_readers[k].seq;
		}
		if (cam8_readers[k].pid == 0 && free_i < 0) {
			free_i = k;
		}
		if (cam8_readers[k].seq < cam8_readers[oldest_i].seq) {
			oldest_i = k;
		}
	}
	int slot = free_i >= 0 ? free_i : oldest_i;
	cam8_readers[slot].pid = pid;
	cam8_readers[slot].seq = 0;
	return &cam8_readers[slot].seq;
}

static int
cam8_dev_open(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *p)
{
	lck_mtx_lock(cam8_mtx);
	if (!cam8_want) {
		cam8_want = true;
		cam8_fault = false;
		cam8_gen++;
		wakeup(&cam8_want);
		say("cam8: ios: /dev/hakios-camera opened: starting stream\n");
	}
	lck_mtx_unlock(cam8_mtx);
	return 0;
}

static int
cam8_dev_close(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *p)
{
	lck_mtx_lock(cam8_mtx);
	cam8_want = false;
	cam8_user_ae = false;
	cam8_cmd_exposure.pending = false;
	cam8_ready_idx = -1;
	bzero(cam8_readers, sizeof(cam8_readers));
	wakeup(&cam8_want);
	wakeup(&cam8_ready_seq);
	lck_mtx_unlock(cam8_mtx);
	say("cam8: ios: /dev/hakios-camera closed: stopping stream\n");
	return 0;
}

static int
cam8_dev_read(__unused dev_t dev, struct uio *uio, __unused int ioflag)
{
	bool header_only = (size_t)uio_resid(uio) <= sizeof(struct hakios_camera_frame);
	struct hakios_camera_frame head;
	struct timespec ts = { 1, 0 };
	int i, error = 0, pid = proc_selfpid();
	uint64_t *rseq;

	lck_mtx_lock(cam8_mtx);
	rseq = cam8_reader_seq(pid);
	while (!cam8_fault && !cam8_leaving && (cam8_ready_idx < 0 || (!header_only && cam8_ready_seq == *rseq))) {
		if (msleep(&cam8_ready_seq, cam8_mtx, PCATCH, "hakcam", &ts) != 0) {
			break;
		}
		rseq = cam8_reader_seq(pid);
	}
	if (cam8_fault || cam8_leaving) {
		lck_mtx_unlock(cam8_mtx);
		return EIO;
	}
	rseq = cam8_reader_seq(pid);
	if (cam8_ready_idx < 0 || (!header_only && cam8_ready_seq == *rseq)) {
		lck_mtx_unlock(cam8_mtx);
		return EAGAIN;
	}
	i = cam8_ready_idx;
	head = cam8_buf_meta[i];
	if (!header_only) {
		cam8_buf_readers[i]++;
		cam8_buf_state[i] = CAM8_B_HELD;
		*rseq = cam8_ready_seq;
	}
	lck_mtx_unlock(cam8_mtx);

	{
		size_t want = (size_t)uio_resid(uio);
		error = uiomove((caddr_t)&head, (int)(want < sizeof(head) ? want : sizeof(head)), uio);
	}
	if (!header_only && error == 0) {
		size_t want = (size_t)uio_resid(uio);
		size_t bytes = (size_t)head.stride * head.height;

		flush_dcache64((addr64_t)cam8_buf_va((unsigned)i), (unsigned)bytes, FALSE);
		error = uiomove((caddr_t)cam8_buf_va((unsigned)i), (int)(want < bytes ? want : bytes), uio);
	}
	if (!header_only) {
		lck_mtx_lock(cam8_mtx);
		if (cam8_buf_readers[i] > 0) {
			cam8_buf_readers[i]--;
		}
		if (cam8_buf_readers[i] == 0) {
			cam8_buf_state[i] = (cam8_ready_idx == i) ? CAM8_B_READY : CAM8_B_FREE;
		}
		lck_mtx_unlock(cam8_mtx);
	}
	return error;
}

static int
cam8_dev_write(__unused dev_t dev, struct uio *uio, __unused int ioflag)
{
	struct hakios_camera_command c;
	int error;

	if ((size_t)uio_resid(uio) < sizeof(c)) {
		return EINVAL;
	}
	if ((error = uiomove((caddr_t)&c, sizeof(c), uio)) != 0) {
		return error;
	}
	switch (c.command) {
	case HAKIOS_CAMERA_EXPOSURE:
		lck_mtx_lock(cam8_mtx);
		cam8_cmd_exposure.lines = c.a;
		cam8_cmd_exposure.gain = c.b;
		cam8_cmd_exposure.frame_lines = c.c;
		cam8_cmd_exposure.pending = true;
		if (!cam8_user_ae) {
			cam8_user_ae = true;
			say("cam8: ios: userland AE active (lines=%u gain=0x%x vts=%u)\n", c.a, c.b, c.c);
		}
		lck_mtx_unlock(cam8_mtx);
		break;
	case HAKIOS_CAMERA_SENSOR:
		if (c.a != CAM8_IOS_WIDE_ID && c.a != CAM8_IOS_FRONT_ID) {
			say("cam8: ios: sensor %u requested (only %u IMX882 and %u OV20B40 available)\n",
			    c.a, CAM8_IOS_WIDE_ID, CAM8_IOS_FRONT_ID);
			return ENODEV;
		}
		lck_mtx_lock(cam8_mtx);
		if (cam8_sensor_want != c.a) {
			say("cam8: ios: switching sensor %u -> %u (%s)\n",
			    cam8_sensor_want, c.a, (c.a == CAM8_IOS_WIDE_ID) ? "IMX882 wide" : "OV20B40 front");
			cam8_sensor_want = c.a;
			cam8_user_ae = false;
			cam8_cmd_exposure.pending = false;
			wakeup(&cam8_want);
		}
		lck_mtx_unlock(cam8_mtx);
		break;
	case HAKIOS_CAMERA_FOCUS:
	case HAKIOS_CAMERA_KEEP:
	default:
		break;
	}
	uio_setresid(uio, 0);
	return 0;
}

static const struct cdevsw cam8_dev_cdevsw = {
	.d_open = cam8_dev_open,
	.d_close = cam8_dev_close,
	.d_read = cam8_dev_read,
	.d_write = cam8_dev_write,
	.d_ioctl = eno_ioctl,
	.d_stop = eno_stop,
	.d_reset = eno_reset,
	.d_select = eno_select,
	.d_mmap = eno_mmap,
	.d_strategy = eno_strat,
	.d_type = 0,
};

static bool
cam8_dev_make(void)
{
	if (cam8_mtx == NULL) {
		cam8_lck_grp = lck_grp_alloc_init("hakios.cam8", LCK_GRP_ATTR_NULL);
		cam8_mtx = lck_mtx_alloc_init(cam8_lck_grp, LCK_ATTR_NULL);
	}
	if (cam8_dev_major < 0) {
		cam8_dev_major = cdevsw_add(-1, &cam8_dev_cdevsw);
	}
	if (cam8_dev_major < 0) {
		say("cam8: ios: /dev/hakios-camera: cdevsw_add failed\n");
		return false;
	}
	for (int tries = 0; !cam8_node_made && !cam8_leaving && tries < 60; tries++) {
		if (devfs_make_node(makedev(cam8_dev_major, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666, "hakios-camera") != NULL) {
			cam8_node_made = true;
			say("cam8: ios: /dev/hakios-camera ready (major=%d try=%d)\n", cam8_dev_major, tries + 1);
		} else {
			hakios_wait_ms(500, false);
		}
	}
	if (!cam8_node_made) {
		say("cam8: ios: /dev/hakios-camera: devfs_make_node failed\n");
	}
	return cam8_node_made;
}

static void
cam8_stage6_stream(const struct cam8_sensor_cfg *cfg, struct i2c_gpio *bus, vm_offset_t lite, vm_offset_t phy,
    uint32_t stride, unsigned *thumb_slot)
{
	vm_offset_t wm = lite + IFE_WM0;
	const unsigned nbuf = (cam8_level >= 7) ? SN7_NBUF : SN6_NBUF;
	uint32_t secs = 15, target = 45, frames = 0, frames_sec = 0, ovf = 0, mean = 0;
	uint64_t t0 = mach_absolute_time(), tick, next_sec, last_change, last_done = 0, interval_sum = 0;
	struct cam8_ae ae = { cfg->vts_min, cfg->exp_init, cfg->gain_init };
	uint32_t line_ns = 33333333u / cfg->vts_min, intervals = 0;
	int writing = -1;

	(void)PE_parse_boot_argn("cam8_secs", &secs, sizeof(secs));
	(void)PE_parse_boot_argn("cam8_target", &target, sizeof(target));
	nanoseconds_to_absolutetime(NSEC_PER_SEC, &tick);
	next_sec = t0 + tick;
	last_change = t0;

	if (cam8_mtx != NULL) {
		lck_mtx_lock(cam8_mtx);
	}
	for (unsigned i = 0; i < SN7_NBUF; i++) {
		cam8_buf_state[i] = CAM8_B_FREE;
		cam8_buf_readers[i] = 0;
	}
	cam8_buf_state[0] = CAM8_B_HW;
	cam8_buf_state[1] = CAM8_B_HW;
	cam8_ready_idx = -1;
	if (cam8_mtx != NULL) {
		lck_mtx_unlock(cam8_mtx);
	}

	/* Buffer 0 was armed before STREAM ON; queue buffer 1 into the WM0 FIFO now */
	cam8_wm_queue(lite, cam8_buf_iova8(1));
	say("cam8: stream (%s %ux%u): %s, %u buffers (0x%x..0x%x), target=%u\n",
	    cfg->chip, cfg->w, cfg->h,
	    cam8_level >= 7 ? "while /dev/hakios-camera is open" : "fixed duration",
	    nbuf, cam8_buf_iova8(0), cam8_buf_iova8(nbuf - 1u), target);

	for (;;) {
		uint32_t consumed = rd(wm + WM_ADDR_STATUS_0);
		uint32_t now_ovf = rd(lite + IFE_BUS + IFE_BUS_OVERFLOW);
		uint64_t now = mach_absolute_time();
		int c = -1;

		if (cam8_leaving) {
			break;
		}
		if (cam8_level >= 7
		    ? (!cam8_want || cam8_gen != cam8_run_gen || cam8_sensor_want != cfg->ios_id)
		    : (now - t0 >= (uint64_t)secs * tick)) {
			break;
		}
		if (now_ovf) {
			ovf++;
			wr(lite + IFE_BUS + IFE_BUS_OVERFLOW_CLEAR, now_ovf);
		}
		for (unsigned i = 0; i < nbuf; i++) {
			if (consumed == cam8_buf_iova8(i)) {
				c = (int)i;
			}
		}
		if (c >= 0 && c != writing) {
			if (writing >= 0) {
				unsigned done = (unsigned)writing;
				int next = -1;

				frames++;
				frames_sec++;
				*thumb_slot = done;
				if (frames == 1) {
					uint64_t fns;
					absolutetime_to_nanoseconds(now - t0, &fns);
					say("cam8: stream: FIRST FRAME (%s %ux%u) +%llu ms (slot %u -> %u) meas=0x%x wm_cfg=0x%x\n",
					    cfg->chip, cfg->w, cfg->h,
					    (unsigned long long)(fns / NSEC_PER_MSEC), done, (unsigned)c,
					    rd(lite + CSID_RDI0_FMT_MEASURE0), rd(wm + WM_CFG));
					vm_offset_t bva = cam8_buf_va(done);
					const uint8_t *p0 = (const uint8_t *)bva;
					const uint8_t *p1 = p0 + stride;
					const uint8_t *pm = p0 + (size_t)(cfg->h / 2u) * stride;
					flush_dcache64((addr64_t)p0, 64, FALSE);
					flush_dcache64((addr64_t)p1, 64, FALSE);
					flush_dcache64((addr64_t)pm, 64, FALSE);
					say("cam8: stream: row0=%02x%02x%02x%02x%02x %02x%02x%02x%02x%02x | row1=%02x%02x%02x%02x%02x %02x%02x%02x%02x%02x | mid=%02x%02x%02x%02x%02x %02x%02x%02x%02x%02x\n",
					    p0[0], p0[1], p0[2], p0[3], p0[4], p0[5], p0[6], p0[7], p0[8], p0[9],
					    p1[0], p1[1], p1[2], p1[3], p1[4], p1[5], p1[6], p1[7], p1[8], p1[9],
					    pm[0], pm[1], pm[2], pm[3], pm[4], pm[5], pm[6], pm[7], pm[8], pm[9]);
				}
				if (last_done) {
					uint64_t ns;
					absolutetime_to_nanoseconds(now - last_done, &ns);
					interval_sum += ns;
					if (++intervals == 8u) {
						line_ns = (uint32_t)(interval_sum / 8ull / ae.vts);
						interval_sum = 0;
						intervals = 0;
					}
				}
				last_done = now;

				if (cam8_level >= 7) {
					lck_mtx_lock(cam8_mtx);
					if (cam8_ready_idx >= 0 && cam8_buf_state[cam8_ready_idx] == CAM8_B_READY) {
						cam8_buf_state[cam8_ready_idx] = CAM8_B_FREE;
					}
					cam8_buf_state[done] = CAM8_B_READY;
					cam8_ready_idx = (int)done;
					cam8_ready_seq++;
					{
						struct hakios_camera_frame *m = &cam8_buf_meta[done];

						bzero(m, sizeof(*m));
						memcpy(m->magic, HAKIOS_CAMERA_MAGIC, 8);
						m->header_bytes = sizeof(*m);
						m->width = cfg->w;
						m->height = cfg->h;
						m->stride = stride;
						m->format = 1;
						m->bayer = cfg->bayer;
						m->black = 64;
						m->sequence = cam8_ready_seq;
						m->time = now;
						m->exposure_lines = ae.exposure;
						m->line_ns = line_ns;
						m->gain = ae.gain;
						m->gain_unity = cfg->gain_unity;
						m->gain_max = cfg->gain_max;
						m->frame_lines = ae.vts;
						m->frame_lines_min = cfg->vts_min;
						m->frame_lines_max = cfg->vts_max;
						m->margin = cfg->margin;
						m->sensor = cfg->ios_id;
						m->focus = HAKIOS_CAMERA_NO_FOCUS;
						strlcpy(m->chip, cfg->chip, sizeof(m->chip));
						m->upside_down = cfg->upside_down;
						m->darwin_back = CAM8_IOS_WIDE_ID;
						m->darwin_front = CAM8_IOS_FRONT_ID;
					}
					for (unsigned i = 0; i < nbuf && next < 0; i++) {
						if (cam8_buf_state[i] == CAM8_B_FREE) {
							next = (int)i;
						}
					}
					if (next < 0) {
						next = (int)done;
						if (cam8_ready_idx == (int)done) {
							cam8_ready_idx = -1;
						}
					}
					cam8_buf_state[next] = CAM8_B_HW;
					wakeup(&cam8_ready_seq);
					lck_mtx_unlock(cam8_mtx);
					cam8_wm_queue(lite, cam8_buf_iova8((unsigned)next));

					if (cam8_cmd_exposure.pending) {
						lck_mtx_lock(cam8_mtx);
						ae.vts = cam8_cmd_exposure.frame_lines;
						ae.exposure = cam8_cmd_exposure.lines;
						ae.gain = cam8_cmd_exposure.gain;
						cam8_cmd_exposure.pending = false;
						lck_mtx_unlock(cam8_mtx);
						if (ae.gain < cfg->gain_unity) {
							ae.gain = cfg->gain_unity;
						} else if (ae.gain > cfg->gain_max) {
							ae.gain = cfg->gain_max;
						}
						if (ae.vts < cfg->vts_min || ae.vts < ae.exposure + cfg->margin) {
							ae.vts = (ae.exposure + cfg->margin > cfg->vts_min)
							    ? (ae.exposure + cfg->margin) : cfg->vts_min;
						}
						if (ae.vts > cfg->vts_max) {
							ae.vts = cfg->vts_max;
						}
						if (ae.exposure > ae.vts - cfg->margin) {
							ae.exposure = ae.vts - cfg->margin;
						}
						if (ae.exposure < 8u) {
							ae.exposure = 8u;
						}
						(void)cam8_sensor_ae_write(cfg, bus, &ae);
					} else if (!cam8_user_ae && frames % 2u == 0u) {
						mean = cam8_frame_mean(cfg, cam8_buf_va(done), stride);
						cam8_ae_step(cfg, &ae, mean, target);
						if (!cam8_sensor_ae_write(cfg, bus, &ae)) {
							say("cam8: stream: AE write NACK\n");
						}
					}
				} else {
					/* Stage 6 ping-pong: read brightness before requeueing done slot */
					if (frames % 2u == 0u) {
						mean = cam8_frame_mean(cfg, cam8_buf_va(done), stride);
						cam8_ae_step(cfg, &ae, mean, target);
						if (!cam8_sensor_ae_write(cfg, bus, &ae)) {
							say("cam8: stage6: AE write NACK\n");
						}
					}
					cam8_wm_queue(lite, cam8_buf_iova8(done));
				}
			}
			writing = c;
			last_change = now;
		}
		if (now - last_change > tick * 2u) {
			say("cam8: stream (%s): no new frame for 2 s (frames=%u consumed=0x%x writing=%d) -- stalled (will recover)\n",
			    cfg->chip, frames, consumed, writing);
			cam8_stage5_diag("stream stall", lite, phy);
			break;
		}
		if (now >= next_sec) {
			say("cam8: stream (%s): %u frames (%u/s), exp=%u gain=0x%x vts=%u (%s), mean=%u, line=%u ns, pkts=%u crc=%u, ovf=%u, sz=0x%x\n",
			    cfg->chip, frames, frames_sec, ae.exposure, ae.gain, ae.vts,
			    cam8_user_ae ? "user" : "kern", mean, line_ns,
			    rd(lite + CSID_RX_TOTAL_PKTS), rd(lite + CSID_RX_TOTAL_CRC_ERR),
			    ovf, rd(lite + IFE_BUS + IFE_BUS_SIZE_VIOLATION));
			frames_sec = 0;
			next_sec += tick;
		}
		delay(300);
	}
	say("cam8: stream (%s): end -- %u frames, %u overflows, pkts=%u crc=%u\n",
	    cfg->chip, frames, ovf, rd(lite + CSID_RX_TOTAL_PKTS), rd(lite + CSID_RX_TOTAL_CRC_ERR));
}

static void
cam8_stage5_thumb(const struct cam8_sensor_cfg *cfg, vm_offset_t buf, uint32_t stride)
{
	const uint8_t *b = (const uint8_t *)buf;
	uint32_t changed = 0, sum = 0;
	uint32_t frame_bytes = stride * cfg->h;
	char text[180];

	flush_dcache64((addr64_t)buf, SN5_SLOT_BYTES, FALSE);
	for (uint32_t i = 0; i < frame_bytes; i += 64u) {
		if (b[i] != CAM_IFE_FILL) {
			changed++;
		}
	}
	say("cam8: stage5: frame %u / %u sampled bytes written (1 frame=%u)\n",
	    changed, frame_bytes / 64u, frame_bytes);
	if (changed == 0) {
		return;
	}
	for (uint32_t cy = 0; cy < 48u; cy++) {
		int n = snprintf(text, sizeof(text), "thumb %02u:", cy);
		for (uint32_t cx = 0; cx < 64u; cx++) {
			uint32_t acc = 0;
			for (uint32_t sy = 0; sy < 8u; sy++) {
				uint32_t y = (cy * cfg->h) / 48u + (sy * cfg->h) / 384u;
				const uint8_t *row = b + y * stride;
				for (uint32_t sx = 0; sx < 8u; sx++) {
					uint32_t x = (cx * cfg->w) / 64u + (sx * cfg->w) / 512u;
					acc += row[(x / 4u) * 5u + (x % 4u)];
				}
			}
			uint32_t v = acc / 64u;
			sum += v;
			n += snprintf(text + n, sizeof(text) - (size_t)n, "%02x", v);
		}
		say("cam8: %s\n", text);
	}
	say("cam8: stage5: mean brightness %u (0-255)\n", sum / (64u * 48u));
}

static bool
cam8_stage5_sensor(vm_offset_t rsc, const struct cmd_db_header *hdr, size_t db_sz,
    vm_offset_t gcc, vm_offset_t camcc, vm_offset_t cpas, vm_offset_t lite, uint32_t sensor_id)
{
	const bool is_wide = (sensor_id == CAM8_IOS_WIDE_ID);
	struct cam8_sensor_cfg cfg;
	if (is_wide) {
		cfg = (struct cam8_sensor_cfg){
			.ios_id = CAM8_IOS_WIDE_ID, .name = "IMX882 wide", .chip = "IMX882",
			.w = IMX_W, .h = IMX_H, .line = IMX_LINE, .stride = IMX_STRIDE, .frame = IMX_FRAME,
			.vts_min = IMX882_VTS_MIN, .vts_max = IMX882_VTS_MAX, .margin = IMX882_MARGIN,
			.exp_init = IMX882_EXP_INIT, .gain_unity = IMX882_GAIN_UNITY,
			.gain_init = IMX882_GAIN_INIT, .gain_max = IMX882_GAIN_MAX,
			.bayer = (uint8_t)cam8_wide_bayer, .upside_down = (uint8_t)cam8_wide_flip, .cphy = true,
		};
	} else {
		cfg = (struct cam8_sensor_cfg){
			.ios_id = CAM8_IOS_FRONT_ID, .name = "OV20B40 front", .chip = "OV20B40",
			.w = SN5_W, .h = SN5_H, .line = SN5_LINE, .stride = SN5_STRIDE, .frame = SN5_FRAME,
			.vts_min = OV20B40_VTS_MIN, .vts_max = OV20B40_VTS_MAX, .margin = OV20B40_MARGIN,
			.exp_init = OV20B40_EXP_INIT, .gain_unity = OV20B40_GAIN_UNITY,
			.gain_init = OV20B40_GAIN_INIT, .gain_max = OV20B40_GAIN_MAX,
			.bayer = (uint8_t)cam8_bayer, .upside_down = (uint8_t)cam8_flip, .cphy = false,
		};
	}

	vm_offset_t wm = lite + IFE_WM0;
	uint32_t frame_incr = (cfg.frame + 4095u) & ~4095u;
	bool ok_run = false;

	say("cam8: ---- stage 5: %s (%ux%u RAW10 %s) -> CSIPHY%u -> CSID-lite0 -> IFE-lite0 -> RAM ----\n",
	    cfg.name, cfg.w, cfg.h, cfg.cphy ? "C-PHY 3-trio" : "D-PHY 4-lane", is_wide ? 3u : 4u);
	say("cam8: stage5: IFE_LITE0 top=0x%08x bus=0x%08x\n", rd(lite + IFE_TOP), rd(lite + IFE_BUS));

	/* 1. Enable MCLKCC */
	uint32_t orig_mclk_ahb = rd(gcc + GCC_CAM_BIST_MCLK_AHB);
	bool mclk_ahb_ok = cam8_cbcr_set(gcc, GCC_CAM_BIST_MCLK_AHB, true);
	vm_offset_t mclk = mclk_ahb_ok ? ml_io_map(MCLKCC_PHYS, MCLKCC_SIZE) : 0;
	if (mclk == 0) {
		say("cam8: stage5: MCLKCC map failed\n");
		return false;
	}
	wr(mclk + 0x40f8u, rd(mclk + 0x40f8u) | 1u);

	/* 2. Power up sensor rails + MCLK + RESET and verify ChipID */
	uint32_t a_bob = hakios_cmd_db_address(hdr, db_sz, "bobb1");
	uint32_t a_vana = 0, a_vio = 0, a_vdig = 0;
	bool p_bob = false, p_vana = false, p_vio = false, p_vdig = false;
	uint32_t orig_mclk_cfg = 0, orig_rst_cfg = 0, orig_rst_io = 0;
	uint32_t orig_vana_gpio_cfg = 0, orig_vana_gpio_io = 0;
	struct i2c_gpio bus;

	if (is_wide) {
		a_vio = hakios_cmd_db_address(hdr, db_sz, "ldon4");
		a_vdig = hakios_cmd_db_address(hdr, db_sz, "ldon1");
		orig_vana_gpio_cfg = rd(GPIO_CFG(123));
		orig_vana_gpio_io = rd(GPIO_IO(123));
		orig_mclk_cfg = rd(GPIO_CFG(67));
		orig_rst_cfg = rd(GPIO_CFG(180));
		orig_rst_io = rd(GPIO_IO(180));

		cam8_pin_out(180, false);
		hakios_wait_ms(1, false);
		p_bob = a_bob ? cam8_vrm_set(rsc, a_bob, 3008, false, true) : false;
		hakios_wait_ms(2, false);
		p_vio = a_vio ? cam8_vrm_set(rsc, a_vio, 0, false, true) : false;
		hakios_wait_ms(1, false);
		p_vdig = a_vdig ? cam8_vrm_set(rsc, a_vdig, 1104, false, true) : false;
		hakios_wait_ms(1, false);
		cam8_pin_out(123, true); /* camera_wide_avdd_ldo 2.8V */
		hakios_wait_ms(5, false);
		(void)cam8_mclk_set(mclk, 3, 67, true, orig_mclk_cfg);
		hakios_wait_ms(5, false);
		cam8_pin_out(180, true);
		hakios_wait_ms(20, false);

		bus = (struct i2c_gpio){ .sda = 74, .scl = 75 };
		uint8_t wid[2] = { 0, 0 };
		bool wok = cam8_i2c_read_reg(&bus, 0x10, 0x0016, 2, wid, 2);
		uint16_t wgot = ((uint16_t)wid[0] << 8) | wid[1];
		say("cam8: stage5: IMX882 rails=%d/%d/%d/gpio123=1 ChipID=%s 0x%04x\n",
		    p_bob, p_vio, p_vdig, wok ? "OK" : "NACK", wgot);
		if (!wok || wgot != 0x8202) {
			goto power_down_sensor;
		}
	} else {
		a_vana = hakios_cmd_db_address(hdr, db_sz, "ldon6");
		a_vio = hakios_cmd_db_address(hdr, db_sz, "ldon5");
		a_vdig = hakios_cmd_db_address(hdr, db_sz, "ldon2");
		orig_mclk_cfg = rd(GPIO_CFG(68));
		orig_rst_cfg = rd(GPIO_CFG(3));
		orig_rst_io = rd(GPIO_IO(3));

		cam8_pin_out(3, false);
		hakios_wait_ms(1, false);
		p_bob = a_bob ? cam8_vrm_set(rsc, a_bob, 3008, false, true) : false;
		hakios_wait_ms(2, false);
		p_vana = a_vana ? cam8_vrm_set(rsc, a_vana, 2800, false, true) : false;
		hakios_wait_ms(1, false);
		p_vio = a_vio ? cam8_vrm_set(rsc, a_vio, 1800, false, true) : false;
		hakios_wait_ms(1, false);
		p_vdig = a_vdig ? cam8_vrm_set(rsc, a_vdig, 1250, false, true) : false;
		hakios_wait_ms(5, false);
		(void)cam8_mclk_set(mclk, 4, 68, true, orig_mclk_cfg);
		hakios_wait_ms(5, false);
		cam8_pin_out(3, true);
		hakios_wait_ms(20, false);

		bus = (struct i2c_gpio){ .sda = 0, .scl = 1 };
		uint8_t fid[2] = { 0, 0 };
		bool fok = cam8_i2c_read_reg(&bus, 0x10, 0x300b, 2, fid, 2);
		uint16_t fgot = ((uint16_t)fid[0] << 8) | fid[1];
		say("cam8: stage5: OV20B40 rails=%d/%d/%d/%d ChipID=%s 0x%04x\n",
		    p_bob, p_vana, p_vio, p_vdig, fok ? "OK" : "NACK", fgot);
		if (!fok || fgot != 0x2042) {
			goto power_down_sensor;
		}
	}

	/* 3. Map DMA buffer(s) behind APPS SMMU stream 0x1c00 (64 MiB stage7 / 32 MiB stage6 / 16 MiB stage5) */
	uint32_t dma_bytes = (cam8_level >= 7) ? (SN7_NBUF * SN5_SLOT_BYTES) :
	    (cam8_level >= 6) ? (SN6_NBUF * SN5_SLOT_BYTES) : SN5_SLOT_BYTES;
	unsigned thumb_slot = 0;
	uint32_t active_stride = cfg.stride;
	if (!cam8_smmu_on(dma_bytes)) {
		goto power_down_sensor;
	}
	if (cam8_level >= 6) {
		uint32_t bw = 1;
		(void)PE_parse_boot_argn("cam8_bw", &bw, sizeof(bw));
		if (bw) {
			(void)cam8_bcm_vote(rsc, hdr, db_sz, "MM0", 6000000, 8000000, 64);
			(void)cam8_bcm_vote(rsc, hdr, db_sz, "SH0", 6000000, 8000000, 64);
			(void)cam8_bcm_vote(rsc, hdr, db_sz, "MC0", 6000000, 8000000, 16);
		}
	}

	/* 4. Bring up CSIPHY3 (IMX882 C-PHY 3-trio) or CSIPHY4 (OV20B40 D-PHY 4-lane) */
	uint32_t init_settle = is_wide ? 30u : 22u;
	(void)PE_parse_boot_argn("cam8_settle", &init_settle, sizeof(init_settle));
	vm_offset_t phy = is_wide
	    ? cam8_csiphy3_cphy_on(rsc, hdr, db_sz, camcc, (uint8_t)init_settle)
	    : cam8_csiphy4_on(rsc, hdr, db_sz, camcc, cpas, (uint8_t)init_settle);
	if (phy == 0) {
		goto smmu_off;
	}

	/* 5. Reset & configure CSID-lite0 RX; RDI0 armed after link lock */
	wr(lite + CSID_TOP_IRQ_CLEAR, 0xffffffffu);
	wr(lite + CSID_RX_IRQ_CLEAR, 0x0fffffffu);
	wr(lite + CSID_RDI0_IRQ_CLEAR, 0x7fffu);
	wr(lite + CSID_IRQ_CMD, 1u);
	wr(lite + CSID_TOP_IRQ_MASK, 1u);
	wr(lite + CSID_RESET_CFG, (1u << 4) | 1u);
	wr(lite + CSID_RESET_CMD, 1u);
	for (unsigned i = 0; i < 100 && !(rd(lite + CSID_TOP_IRQ_STATUS) & 1u); i++) {
		delay(10);
	}
	say("cam8: stage5: CSID-lite0 reset: top=0x%x (%s)\n",
	    rd(lite + CSID_TOP_IRQ_STATUS), (rd(lite + CSID_TOP_IRQ_STATUS) & 1u) ? "done" : "NOT DONE");
	wr(lite + CSID_TOP_IRQ_CLEAR, 0xffffffffu);
	wr(lite + CSID_IRQ_CMD, 1u);
	wr(lite + CSID_TOP_IRQ_MASK, 0xffffffffu);
	wr(lite + CSID_RX_IRQ_MASK, 0x0fffffffu);
	wr(lite + CSID_RDI0_IRQ_MASK, 0x7fffu);

	if (is_wide) {
		uint32_t epd = 0u, vcx = 0u;
		(void)PE_parse_boot_argn("cam8_epd", &epd, sizeof(epd));
		(void)PE_parse_boot_argn("cam8_vcx", &vcx, sizeof(vcx));
		/* RX from CSIPHY3: lane_cfg=0x210, 3 trios (2), C-PHY (1<<24), phy_sel=4 (PHY_3) */
		wr(lite + CSID_RX_CFG0, (0x210u << 4) | 2u | (4u << 20) | (1u << 24));
		wr(lite + CSID_RX_CFG1, (1u << 0) | (1u << 6) | (1u << 13) | (vcx ? (1u << 2) : 0u) | (epd ? (1u << 8) : 0u));
		wr(lite + CSID_RX_CAPTURE_CTRL, (1u << 0) | (1u << 1) | (1u << 2) | (SN5_DT << 4) | (SN5_DT << 20));
	} else {
		/* RX from CSIPHY4: lane_cfg=0x3210, 4 lanes (3), D-PHY (0<<24), phy_sel=5 (PHY_4) */
		wr(lite + CSID_RX_CFG0, (0x3210u << 4) | 3u | (5u << 20));
		wr(lite + CSID_RX_CFG1, (1u << 0) | (1u << 6));
		wr(lite + CSID_RX_CAPTURE_CTRL, (1u << 0) | (1u << 1));
	}

	/* 6. Program sensor init + mode tables, then STREAM ON (0x0100=0x01) */
	bool prog_ok = is_wide
	    ? (cam8_i2c_write_table(&bus, 0x10, imx882_wide_init,
	            sizeof(imx882_wide_init) / sizeof(imx882_wide_init[0]), "IMX882 init") &&
	       cam8_i2c_write_table(&bus, 0x10, imx882_wide_4096x3072,
	            sizeof(imx882_wide_4096x3072) / sizeof(imx882_wide_4096x3072[0]), "IMX882 4096x3072"))
	    : (cam8_i2c_write_table(&bus, 0x10, ov20b40_front_init,
	            sizeof(ov20b40_front_init) / sizeof(ov20b40_front_init[0]), "OV20B40 init") &&
	       cam8_i2c_write_table(&bus, 0x10, ov20b40_front_2592x1944,
	            sizeof(ov20b40_front_2592x1944) / sizeof(ov20b40_front_2592x1944[0]), "OV20B40 2592x1944"));

	if (prog_ok) {
		static const uint32_t dphy_lbases[5] = { 0x0e00u, 0x0000u, 0x0400u, 0x0800u, 0x0c00u };
		static const uint32_t cphy_tbases[3] = { 0x0200u, 0x0600u, 0x0a00u };

		for (unsigned i = 0; i < 8u; i++) {
			wr(phy + PHY_IRQ_CLEAR0 + i * 4u, 0xffu);
		}
		wr(phy + PHY_IRQ_CLEAR_CMD, 1u);
		wr(phy + PHY_IRQ_CLEAR_CMD, 0u);

		bool son = cam8_i2c_write_reg16(&bus, 0x10, 0x0100, 0x01);
		if (is_wide) {
			hakios_wait_ms(4, false);
			uint8_t rb_0100 = 0, rb_wh[4] = { 0 };
			(void)cam8_i2c_read_reg(&bus, 0x10, 0x0100, 2, &rb_0100, 1);
			(void)cam8_i2c_read_reg(&bus, 0x10, 0x034c, 2, rb_wh, 4);
			say("cam8: stage5: IMX882 STREAM ON (0x0100=1) -> %s | rb: 0100=%02x wh=%ux%u\n",
			    son ? "OK" : "NACK", rb_0100,
			    ((unsigned)rb_wh[0] << 8) | rb_wh[1], ((unsigned)rb_wh[2] << 8) | rb_wh[3]);
		} else {
			uint8_t rb_0100 = 0, rb_3012 = 0, rb_3016 = 0, rb_3018 = 0, rb_4800 = 0, rb_4837 = 0, rb_wh[4] = { 0 };
			(void)cam8_i2c_read_reg(&bus, 0x10, 0x0100, 2, &rb_0100, 1);
			(void)cam8_i2c_read_reg(&bus, 0x10, 0x3012, 2, &rb_3012, 1);
			(void)cam8_i2c_read_reg(&bus, 0x10, 0x3016, 2, &rb_3016, 1);
			(void)cam8_i2c_read_reg(&bus, 0x10, 0x3018, 2, &rb_3018, 1);
			(void)cam8_i2c_read_reg(&bus, 0x10, 0x3808, 2, rb_wh, 4);
			(void)cam8_i2c_read_reg(&bus, 0x10, 0x4800, 2, &rb_4800, 1);
			(void)cam8_i2c_read_reg(&bus, 0x10, 0x4837, 2, &rb_4837, 1);
			say("cam8: stage5: OV20B40 STREAM ON (0x0100=1) -> %s | rb: 0100=%02x 3012=%02x 3016=%02x 3018=%02x wh=%ux%u 4800=%02x 4837=%02x\n",
			    son ? "OK" : "NACK", rb_0100, rb_3012, rb_3016, rb_3018,
			    ((unsigned)rb_wh[0] << 8) | rb_wh[1], ((unsigned)rb_wh[2] << 8) | rb_wh[3], rb_4800, rb_4837);
		}

		/* Fast settle verification/calibration on live stream before arming RDI0/WM0 */
		uint32_t p0 = rd(lite + CSID_RX_TOTAL_PKTS), c0 = rd(lite + CSID_RX_TOTAL_CRC_ERR);
		hakios_wait_ms(80, false);
		uint32_t dp = rd(lite + CSID_RX_TOTAL_PKTS) - p0;
		uint32_t dc = rd(lite + CSID_RX_TOTAL_CRC_ERR) - c0;
		uint32_t best_settle = init_settle, best_crc = (dp > 1500u) ? dc : 0xffffffffu;
		say("cam8: stage5: settle check %u (0x%x) -> dpkts=%u dcrc=%u\n",
		    init_settle, init_settle, dp, dc);
		if (dp <= 1500u || dc > 0u) {
			static const uint32_t dphy_cands[] = { 20u, 18u, 16u, 14u, 12u, 24u, 26u, 27u, 28u, 29u, 10u };
			static const uint32_t cphy_cands[] = { 28u, 32u, 26u, 34u, 24u, 36u, 22u, 38u, 20u, 40u, 42u };
			const uint32_t *cands = is_wide ? cphy_cands : dphy_cands;
			unsigned ncands = is_wide
			    ? (unsigned)(sizeof(cphy_cands) / sizeof(cphy_cands[0]))
			    : (unsigned)(sizeof(dphy_cands) / sizeof(dphy_cands[0]));

			for (unsigned s = 0; s < ncands; s++) {
				if (is_wide) {
					for (unsigned t = 0; t < 3u; t++) {
						wr(phy + cphy_tbases[t] + 0x0cu, cands[s]);
					}
				} else {
					for (unsigned l = 0; l < 5u; l++) {
						wr(phy + dphy_lbases[l] + 0x08u, cands[s]);
					}
				}
				hakios_wait_ms(10, false);
				p0 = rd(lite + CSID_RX_TOTAL_PKTS);
				c0 = rd(lite + CSID_RX_TOTAL_CRC_ERR);
				hakios_wait_ms(80, false);
				dp = rd(lite + CSID_RX_TOTAL_PKTS) - p0;
				dc = rd(lite + CSID_RX_TOTAL_CRC_ERR) - c0;
				say("cam8: stage5: settle sweep %u (0x%x) -> dpkts=%u dcrc=%u\n",
				    cands[s], cands[s], dp, dc);
				if (dp > 1500u && dc < best_crc) {
					best_crc = dc;
					best_settle = cands[s];
					if (dc == 0u) {
						break;
					}
				}
			}
			if (is_wide) {
				for (unsigned t = 0; t < 3u; t++) {
					wr(phy + cphy_tbases[t] + 0x0cu, best_settle);
				}
			} else {
				for (unsigned l = 0; l < 5u; l++) {
					wr(phy + dphy_lbases[l] + 0x08u, best_settle);
				}
			}
			say("cam8: stage5: selected settle=%u (0x%x, best_dcrc=%u)\n",
			    best_settle, best_settle, best_crc);
		}

		/* 7. Arm RDI0 + IFE-lite0 WM0 cleanly at frame boundary now that MIPI link is locked */
		uint32_t wmmode = 0u;
		(void)PE_parse_boot_argn("cam8_wmmode", &wmmode, sizeof(wmmode));
		active_stride = cfg.stride;
		(void)PE_parse_boot_argn("cam8_stride", &active_stride, sizeof(active_stride));
		say("cam8: stage5: arming WM0 mode=%s (stride=%u, %ux%u)\n",
		    (wmmode == 1u) ? "frame-based" : "line-based", active_stride, cfg.w, cfg.h);
		wr(lite + CSID_RDI0_CFG0, (0u << 22) | (SN5_DT << 16) | (0xfu << 12) | (2u << 8) | (1u << 6) | (1u << 1));
		wr(lite + CSID_RDI0_CFG0, rd(lite + CSID_RDI0_CFG0) | (1u << 31));

		wr(lite + IFE_TOP + IFE_TOP_IRQ_CLEAR0, 0xffffffffu);
		wr(lite + IFE_TOP + IFE_TOP_IRQ_CMD, 1u);
		wr(lite + IFE_TOP + IFE_TOP_IRQ_MASK0, 0x30000u);
		wr(lite + IFE_BUS + IFE_BUS_IRQ_CLEAR0, 0xffffffffu);
		wr(lite + IFE_BUS + IFE_BUS_IRQ_CMD, 1u);
		wr(lite + IFE_BUS + IFE_BUS_IRQ_MASK0, 0xd0000000u | (1u << 16));

		wr(wm + WM_PACKER_CFG, 0u);
		wr(wm + WM_MMU_PREFETCH_CFG, 1u);
		wr(wm + WM_MMU_PREFETCH_MAX, 0xffffffffu);
		if (wmmode == 1u) {
			wr(wm + WM_IMAGE_CFG0, 0x0000ffffu);
			wr(wm + WM_IMAGE_CFG1, 0u);
			wr(wm + WM_IMAGE_CFG2, 0xffffu);
		} else {
			wr(wm + WM_IMAGE_CFG0, ((uint32_t)cfg.h << 16) | ((cfg.line + 15u) / 16u));
			wr(wm + WM_IMAGE_CFG1, 0u);
			wr(wm + WM_IMAGE_CFG2, cfg.stride);
		}
		wr(wm + WM_IRQ_SUBSAMPLE_PERIOD, 0u);
		wr(wm + WM_IRQ_SUBSAMPLE_PATTERN, 1u);
		wr(wm + WM_IMAGE_ADDR, (uint32_t)(CAM_IFE_IOVA >> 8));
		wr(wm + WM_ADDR_CFG, (uint32_t)(CAM_IFE_IOVA & 0xffu));
		wr(wm + WM_FRAME_INCR, frame_incr >> 8);
		wr(wm + WM_CFG, (wmmode == 1u) ? 0x00010001u : 1u);
		cam8_active_lite = lite;

		/* Latch RUP/AUP and resume RDI0 at next frame boundary */
		wr(lite + CSID_RUP_AUP_CMD, CSID_RDI0_RUP_AUP_MASK);
		wr(lite + CSID_RDI0_CTRL, 1u);

		if (cam8_level >= 6) {
			cam8_stage6_stream(&cfg, &bus, lite, phy, active_stride, &thumb_slot);
		} else {
			hakios_wait_ms(500, false);
			cam8_stage5_diag("stage5 +500ms", lite, phy);
		}
		ok_run = !cam8_fault;

		/* STREAM OFF */
		(void)cam8_i2c_write_reg16(&bus, 0x10, 0x0100, 0x00);
		hakios_wait_ms(20, false);
	}

	/* 8. Stop IFE/CSID/CSIPHY and print thumbnail (stages 5..6 only) */
	wr(wm + WM_CFG, 0u);
	wr(lite + CSID_RDI0_CTRL, 0u);
	cam8_active_lite = 0;
	wr(lite + CSID_RDI0_CFG0, rd(lite + CSID_RDI0_CFG0) & ~(1u << 31));
	wr(lite + CSID_RUP_AUP_CMD, CSID_RDI0_RUP_AUP_MASK);
	delay(100);
	wr(lite + CSID_RX_CFG0, 0u);
	wr(lite + CSID_RX_CFG1, 0u);
	wr(phy + PHY_RESET, 0x01u);
	if (is_wide) {
		cam8_cbcr_set(camcc, CAMCC_CSIPHY3_CBCR, false);
		cam8_cbcr_set(camcc, CAMCC_CSI3PHYTIMER_CBCR, false);
	} else {
		cam8_cbcr_set(camcc, CAMCC_CSIPHY4_CBCR, false);
		cam8_cbcr_set(camcc, CAMCC_CSI4PHYTIMER_CBCR, false);
	}
	cam8_cbcr_set(camcc, CAMCC_CSIPHY0_CBCR, false);
	cam8_cbcr_set(camcc, CAMCC_CSI0PHYTIMER_CBCR, false);

	if (cam8_level < 7) {
		cam8_stage5_thumb(&cfg, cam8_buf_va(thumb_slot), active_stride);
	}

smmu_off:
	cam8_smmu_off();
power_down_sensor:
	if (is_wide) {
		(void)cam8_mclk_set(mclk, 3, 67, false, orig_mclk_cfg);
		cam8_pin_out(180, false);
		wr(GPIO_IO(180), orig_rst_io & 2u);
		wr(GPIO_CFG(180), orig_rst_cfg);
		wr(GPIO_IO(123), orig_vana_gpio_io & 2u);
		wr(GPIO_CFG(123), orig_vana_gpio_cfg);
		if (p_vdig) cam8_vrm_set(rsc, a_vdig, 0, false, false);
		if (p_vio)  cam8_vrm_set(rsc, a_vio, 0, false, false);
	} else {
		(void)cam8_mclk_set(mclk, 4, 68, false, orig_mclk_cfg);
		cam8_pin_out(3, false);
		wr(GPIO_IO(3), orig_rst_io & 2u);
		wr(GPIO_CFG(3), orig_rst_cfg);
		if (p_vdig) cam8_vrm_set(rsc, a_vdig, 0, false, false);
		if (p_vio)  cam8_vrm_set(rsc, a_vio, 0, false, false);
		if (p_vana) cam8_vrm_set(rsc, a_vana, 0, false, false);
	}
	wr(gcc + GCC_CAM_BIST_MCLK_AHB, orig_mclk_ahb);
	say("cam8: stage5 (%s): shut down cleanly\n", cfg.name);
	return ok_run;
}

static void
cam8_probe_isp_versions(bool route_front_aon_to_main)
{
	const struct hakios_board *b = hakios_board();
	if (!b->rpmh.rsc || !b->rpmh.cmd_db || !b->rpmh.cmd_db_size) {
		say("cam8: stage3: rpmh not configured\n");
		return;
	}
	vm_offset_t db = ml_io_map_wcomb(b->rpmh.cmd_db, b->rpmh.cmd_db_size);
	vm_offset_t rsc = ml_io_map(b->rpmh.rsc, 0x10000UL);
	vm_offset_t gcc = ml_io_map(GCC_PHYS, 0xb0000UL);
	vm_offset_t camcc = ml_io_map(CAMCC_PHYS, CAMCC_SIZE);
	if (db == 0 || rsc == 0 || gcc == 0 || camcc == 0) {
		say("cam8: stage3: mmio map failed\n");
		return;
	}
	const struct cmd_db_header *hdr = (const struct cmd_db_header *)db;
	if (!hakios_cmd_db_valid(hdr)) {
		say("cam8: stage3: cmd_db invalid\n");
		return;
	}
	say("cam8: ---- stage 3: MMCX/MXC + TITAN_TOP + CAMCC + CPAS/CSID_LITE0/TPG13/CSIPHY ----\n");

	/* Vote MMCX and MXC: NOM (256) for 400 MHz ISP/CSIPHY clocks in stage4+, else SVS (128) */
	uint32_t want_lvl = (cam8_level >= 4) ? 256u : 128u;
	if (!cam8_arc_vote(rsc, hdr, b->rpmh.cmd_db_size, "mmcx.lvl", want_lvl) ||
	    !cam8_arc_vote(rsc, hdr, b->rpmh.cmd_db_size, "mxc.lvl", want_lvl)) {
		say("cam8: stage3: MMCX/MXC vote failed, skipping CAMCC\n");
		return;
	}
	hakios_wait_ms(1, false);

	uint32_t orig_ahb = rd(gcc + GCC_CAMERA_AHB);
	uint32_t orig_xo = rd(gcc + GCC_CAMERA_XO);
	uint32_t orig_hf = rd(gcc + GCC_CAMERA_HF_AXI);
	uint32_t orig_sf = rd(gcc + GCC_CAMERA_SF_AXI);

	bool ok_ahb = cam8_cbcr_set(gcc, GCC_CAMERA_AHB, true);
	bool ok_xo = cam8_cbcr_set(gcc, GCC_CAMERA_XO, true);
	bool ok_hf = cam8_cbcr_set(gcc, GCC_CAMERA_HF_AXI, true);
	bool ok_sf = cam8_cbcr_set(gcc, GCC_CAMERA_SF_AXI, true);
	say("cam8: stage3: gcc ahb=%d xo=%d hf=%d sf=%d\n", ok_ahb, ok_xo, ok_hf, ok_sf);
	if (!ok_ahb || !ok_xo) {
		goto restore_gcc;
	}

	/* Enable always-on CAMCC branches from cam_cc_tuna_probe */
	(void)cam8_cbcr_set(camcc, CAMCC_DRV_AHB, true);
	(void)cam8_cbcr_set(camcc, CAMCC_DRV_XO, true);
	(void)cam8_cbcr_set(camcc, CAMCC_GDSC_CLK, true);
	(void)cam8_cbcr_set(camcc, CAMCC_SLEEP_CLK, true);

	/* Enable TITAN_TOP_GDSC (qcom,support-cfg-gdscr: poll CFG_GDSCR bit 16, or GDSCR bit 31) */
	uint32_t orig_gdsc = rd(camcc + CAMCC_TITAN_TOP_GDSCR);
	uint32_t orig_cfg = rd(camcc + CAMCC_TITAN_TOP_CFG);
	bool gdsc_ok = (orig_cfg & (1u << 16)) != 0;
	if (!gdsc_ok) {
		uint32_t v = (orig_gdsc & ~(0xfffu << 12)) | (2u << 20) | (2u << 16) | (0xfu << 12) | (1u << 11);
		wr(camcc + CAMCC_TITAN_TOP_GDSCR, v);
		wr(camcc + CAMCC_TITAN_TOP_GDSCR, v & ~1u);
		for (unsigned i = 0; i < 500; i++) {
			if ((rd(camcc + CAMCC_TITAN_TOP_CFG) & (1u << 16)) ||
			    (rd(camcc + CAMCC_TITAN_TOP_GDSCR) & 0x80000000u)) {
				gdsc_ok = true;
				break;
			}
			delay(10);
		}
	}
	say("cam8: stage3: titan_top_gdsc=%d gdscr=0x%08x->0x%08x cfg=0x%08x->0x%08x\n",
	    gdsc_ok, orig_gdsc, rd(camcc + CAMCC_TITAN_TOP_GDSCR),
	    orig_cfg, rd(camcc + CAMCC_TITAN_TOP_CFG));
	if (!gdsc_ok) {
		wr(camcc + CAMCC_TITAN_TOP_GDSCR, orig_gdsc);
		goto restore_gcc;
	}

	/* Enable top AHB + CAMNOC + IFE-lite + CSIPHY clocks */
	if (cam8_level >= 4 && cam8_pll0_on(camcc)) {
		(void)cam8_rcg_set(camcc, CAMCC_SLOW_AHB_RCG, 1u, 14u, "slow_ahb");
		(void)cam8_rcg_set(camcc, CAMCC_FAST_AHB_RCG, 1u, 3u, "fast_ahb");
		(void)cam8_rcg_set(camcc, CAMCC_CAMNOC_RT_RCG, 1u, 3u, "camnoc_rt_axi");
		(void)cam8_rcg_set(camcc, CAMCC_CPHY_RX_RCG, 2u, 5u, "cphy_rx");
		(void)cam8_rcg_set(camcc, CAMCC_IFE_LITE_RCG, 2u, 5u, "ife_lite");
		(void)cam8_rcg_set(camcc, CAMCC_IFE_LITE_CSID_RCG, 2u, 5u, "ife_lite_csid");
	} else {
		(void)cam8_rcg_xo(camcc, CAMCC_SLOW_AHB_RCG);
		(void)cam8_rcg_xo(camcc, CAMCC_FAST_AHB_RCG);
		(void)cam8_rcg_xo(camcc, CAMCC_CAMNOC_RT_RCG);
		(void)cam8_rcg_xo(camcc, CAMCC_CPHY_RX_RCG);
		(void)cam8_rcg_xo(camcc, CAMCC_IFE_LITE_RCG);
		(void)cam8_rcg_xo(camcc, CAMCC_IFE_LITE_CSID_RCG);
	}

	bool c_core = cam8_cbcr_set(camcc, CAMCC_CORE_AHB, true);
	bool c_top = cam8_cbcr_set(camcc, CAMCC_TOP_AHB, true);
	bool c_ftop = cam8_cbcr_set(camcc, CAMCC_TOP_FAST_AHB, true);
	bool c_rt = cam8_cbcr_set(camcc, CAMCC_CAMNOC_RT_AXI, true);
	bool c_nrt = cam8_cbcr_set(camcc, CAMCC_CAMNOC_NRT_AXI, true);
	bool c_xo = cam8_cbcr_set(camcc, CAMCC_CAMNOC_DCD_XO, true);
	bool c_qdss = (cam8_level >= 4) ? cam8_cbcr_set(camcc, CAMCC_QDSS_DEBUG_XO, true) : false;
	bool c_il_ahb = cam8_cbcr_set(camcc, CAMCC_IFE_LITE_AHB, true);
	bool c_il = cam8_cbcr_set(camcc, CAMCC_IFE_LITE_CBCR, true);
	bool c_il_rt = cam8_cbcr_set(camcc, CAMCC_IFE_LITE_RT_NOC, true);
	bool c_il_csid = cam8_cbcr_set(camcc, CAMCC_IFE_LITE_CSID, true);
	bool c_il_rx = cam8_cbcr_set(camcc, CAMCC_IFE_LITE_CPHY_RX, true);
	bool c_rx = cam8_cbcr_set(camcc, CAMCC_CSID_CSIPHY_RX, true);
	bool c_phy2 = cam8_cbcr_set(camcc, CAMCC_CSIPHY2_CBCR, true);
	bool c_phy3 = cam8_cbcr_set(camcc, CAMCC_CSIPHY3_CBCR, true);
	bool c_phy4 = cam8_cbcr_set(camcc, CAMCC_CSIPHY4_CBCR, true);

	say("cam8: stage3: clks core=%d top=%d ftop=%d rt=%d nrt=%d xo=%d ife_lite=%d/%d/%d/%d/%d rx=%d phy2/3/4=%d/%d/%d\n",
	    c_core, c_top, c_ftop, c_rt, c_nrt, c_xo, c_il_ahb, c_il, c_il_rt, c_il_csid, c_il_rx, c_rx,
	    c_phy2, c_phy3, c_phy4);

	vm_offset_t cpas = 0, csid = 0, tpg = 0;
	if (c_core && c_top) {
		cpas = ml_io_map(CPAS_PHYS, 0x1000UL);
		if (cpas != 0) {
			uint32_t aon = rd(cpas + CPAS_AON_CAM_SEL0);
			say("cam8: stage3: CPAS TITAN=0x%08x CPAS=0x%08x AON_SEL0(0x1e0)=0x%08x\n",
			    rd(cpas + 0x0), rd(cpas + 0x4), aon);
			if (route_front_aon_to_main && (aon & ((1u << 0) | (1u << 8)))) {
				wr(cpas + CPAS_AON_CAM_SEL0, aon & ~((1u << 0) | (1u << 8)));
				say("cam8: stage3: CPAS AON_SEL0 routed to main: 0x%08x -> 0x%08x\n",
				    aon, rd(cpas + CPAS_AON_CAM_SEL0));
			}
		}
	}
	if (c_il_ahb && c_il_csid && c_il) {
		csid = ml_io_map(CSID_LITE0_PHYS, CSID_LITE0_SIZE);
		if (csid != 0) {
			say("cam8: stage3: CSID_LITE0 HW_VERSION=0x%08x\n", rd(csid + 0x0));
		}
	}
	if (c_rx && c_top) {
		tpg = ml_io_map(TPG13_PHYS, 0x1000UL);
		if (tpg != 0) {
			say("cam8: stage3: TPG13 HW_VERSION=0x%08x STATUS=0x%08x\n", rd(tpg + 0x0), rd(tpg + 0x4));
		}
	}
	if (c_phy2 && c_phy3 && c_phy4) {
		vm_offset_t phy = ml_io_map(CSIPHY0_PHYS, 0xa000UL);
		if (phy != 0) {
			say("cam8: stage3: CSIPHY2 +0=0x%08x +1028=0x%08x | CSIPHY3 +0=0x%08x +1028=0x%08x | CSIPHY4 +0=0x%08x +1028=0x%08x\n",
			    rd(phy + 0x4000u), rd(phy + 0x5028u),
			    rd(phy + 0x6000u), rd(phy + 0x7028u),
			    rd(phy + 0x8000u), rd(phy + 0x9028u));
		}
	}

	if (cam8_level >= 4 && cpas != 0 && csid != 0 && tpg != 0 && c_il_rt && c_il_rx) {
		(void)cam8_bcm_vote(rsc, hdr, b->rpmh.cmd_db_size, "MM1", 1000000, 2000000, 32);
		cam8_cpas_qchannels(cpas);
		if (cam8_level >= 7) {
			while (cam8_want && cam8_gen == cam8_run_gen && !cam8_leaving) {
				uint32_t sid = cam8_sensor_want;
				cam8_sensor_cur = sid;
				if (!cam8_stage5_sensor(rsc, hdr, b->rpmh.cmd_db_size, gcc, camcc, cpas, csid, sid)) {
					break;
				}
				if (cam8_sensor_want == sid) {
					break;
				}
			}
		} else if (cam8_level >= 5) {
			(void)cam8_stage5_sensor(rsc, hdr, b->rpmh.cmd_db_size, gcc, camcc, cpas, csid, cam8_default_cam);
		} else {
			cam8_stage4_tpg(camcc, csid, tpg);
		}
	}

	/* Clean shutdown of stage3/4 clocks (keep TITAN_TOP_GDSC / MMCX on if routing front AON) */
	if (c_qdss) {
		cam8_cbcr_set(camcc, CAMCC_QDSS_DEBUG_XO, false);
	}
	cam8_cbcr_set(camcc, CAMCC_CSIPHY4_CBCR, false);
	cam8_cbcr_set(camcc, CAMCC_CSIPHY3_CBCR, false);
	cam8_cbcr_set(camcc, CAMCC_CSIPHY2_CBCR, false);
	cam8_cbcr_set(camcc, CAMCC_CSID_CSIPHY_RX, false);
	cam8_cbcr_set(camcc, CAMCC_IFE_LITE_CPHY_RX, false);
	cam8_cbcr_set(camcc, CAMCC_IFE_LITE_CSID, false);
	cam8_cbcr_set(camcc, CAMCC_IFE_LITE_RT_NOC, false);
	cam8_cbcr_set(camcc, CAMCC_IFE_LITE_CBCR, false);
	cam8_cbcr_set(camcc, CAMCC_IFE_LITE_AHB, false);
	cam8_cbcr_set(camcc, CAMCC_CAMNOC_DCD_XO, false);
	cam8_cbcr_set(camcc, CAMCC_CAMNOC_NRT_AXI, false);
	cam8_cbcr_set(camcc, CAMCC_CAMNOC_RT_AXI, false);
	cam8_cbcr_set(camcc, CAMCC_TOP_FAST_AHB, false);
	cam8_cbcr_set(camcc, CAMCC_TOP_AHB, false);
	cam8_cbcr_set(camcc, CAMCC_CORE_AHB, false);
	if (!route_front_aon_to_main) {
		wr(camcc + CAMCC_TITAN_TOP_GDSCR, orig_gdsc);
	}

restore_gcc:
	wr(gcc + GCC_CAMERA_SF_AXI, orig_sf);
	wr(gcc + GCC_CAMERA_HF_AXI, orig_hf);
	wr(gcc + GCC_CAMERA_XO, orig_xo);
	wr(gcc + GCC_CAMERA_AHB, orig_ahb);
	say("cam8: stage3: shut down cleanly\n");
}

static void
cam8_thread(__unused void *param, __unused wait_result_t wr)
{
	if (cam8_level >= 7) {
		/* Create /dev/hakios-camera immediately so libhakios-capture in cameracaptured sees it at boot */
		if (!cam8_dev_make()) {
			thread_terminate(current_thread());
		}
		tlmm_base = ml_io_map(TLMM_PHYS, 0x100000UL);
		if (tlmm_base == 0) {
			say("cam8: tlmm map failed\n");
			thread_terminate(current_thread());
		}
		say("cam8: SM8735 camera service ready (cam8=%u bayer=%u flip=%u)\n",
		    cam8_level, cam8_bayer, cam8_flip);
		unsigned failed_runs = 0;
		while (failed_runs < 6u && !cam8_leaving) {
			lck_mtx_lock(cam8_mtx);
			while (!cam8_want && !cam8_leaving) {
				(void)msleep(&cam8_want, cam8_mtx, 0, "hakcamw", NULL);
			}
			uint32_t my_gen = cam8_gen;
			cam8_run_gen = my_gen;
			cam8_fault = false;
			lck_mtx_unlock(cam8_mtx);
			if (cam8_leaving) {
				break;
			}
			uint64_t t_start = mach_absolute_time();
			cam8_probe_isp_versions(true);
			uint64_t elapsed_ns = 0;
			absolutetime_to_nanoseconds(mach_absolute_time() - t_start, &elapsed_ns);
			if (elapsed_ns / NSEC_PER_MSEC >= 5000ull) {
				failed_runs = 0;
			}
			lck_mtx_lock(cam8_mtx);
			if (cam8_want && cam8_gen == my_gen && !cam8_leaving) {
				failed_runs++;
				if (failed_runs < 3u) {
					say("cam8: ios: stream stalled (%u/3): restarting sensor transparently\n", failed_runs);
					lck_mtx_unlock(cam8_mtx);
					hakios_wait_ms(100, false);
					continue;
				}
				say("cam8: ios: stream ended unexpectedly (%u/6): reads fail until close\n", failed_runs);
				cam8_fault = true;
				wakeup(&cam8_ready_seq);
				while (cam8_want && cam8_gen == my_gen && !cam8_leaving) {
					(void)msleep(&cam8_want, cam8_mtx, 0, "hakcamf", NULL);
				}
			}
			lck_mtx_unlock(cam8_mtx);
		}
		say("cam8: ios: service stopped (failed_runs=%u leaving=%d)\n", failed_runs, cam8_leaving);
		thread_terminate(current_thread());
	}

	if (cam8_delay_s > 0) {
		hakios_wait_ms(cam8_delay_s * 1000u, false);
	}
	say("cam8: SM8735 camera probe (cam8=%u delay=%us only=0x%x)\n", cam8_level, cam8_delay_s, cam8_only);
	tlmm_base = ml_io_map(TLMM_PHYS, 0x100000UL);
	if (tlmm_base == 0) {
		say("cam8: tlmm map failed\n");
		thread_terminate(current_thread());
	}
	cam8_probe_pins_base();
	cam8_probe_pins_extra();
	cam8_probe_supplies();
	cam8_probe_clocks_base();
	cam8_probe_clocks_extra();
	if (cam8_level >= 3) {
		/* Run stage 3+ first so CPAS AON_SEL0 routes front MCLK4/CSIPHY4 to main before slot1 probe */
		cam8_probe_isp_versions(true);
	}
	if (cam8_level >= 2 && cam8_level <= 4) {
		cam8_probe_all_sensors();
	}
	say("cam8: probe complete\n");
	thread_terminate(current_thread());
}

void
hakios_camera_sm8735_quiesce(void)
{
	cam8_leaving = true;
	vm_offset_t lite = cam8_active_lite;
	if (lite != 0) {
		wr(lite + IFE_WM0 + WM_CFG, 0u);
		wr(lite + CSID_RDI0_CTRL, 0u);
		cam8_active_lite = 0;
	}
}

void
hakios_camera_sm8735_init(void)
{
	uint32_t cam = 0;
	bool by_cam8 = PE_parse_boot_argn("cam8", &cam8_level, sizeof(cam8_level));

	if (!hakios_board_has(HAKIOS_HAS_CAMERA_SM8735)) {
		return;
	}
	if (!by_cam8 && PE_parse_boot_argn("cam", &cam, sizeof(cam)) && cam == 5u) {
		cam8_level = 7u;
	}
	if (cam8_level == 0) {
		return;
	}
	PE_parse_boot_argn("cam8_delay", &cam8_delay_s, sizeof(cam8_delay_s));
	PE_parse_boot_argn("cam8_only", &cam8_only, sizeof(cam8_only));
	PE_parse_boot_argn("cam8_bayer", &cam8_bayer, sizeof(cam8_bayer));
	PE_parse_boot_argn("cam8_flip", &cam8_flip, sizeof(cam8_flip));
	PE_parse_boot_argn("cam8_wide_bayer", &cam8_wide_bayer, sizeof(cam8_wide_bayer));
	PE_parse_boot_argn("cam8_wide_flip", &cam8_wide_flip, sizeof(cam8_wide_flip));
	if (PE_parse_boot_argn("cam8_cam", &cam8_default_cam, sizeof(cam8_default_cam))) {
		cam8_sensor_want = (cam8_default_cam == CAM8_IOS_FRONT_ID) ? CAM8_IOS_FRONT_ID : CAM8_IOS_WIDE_ID;
	}
	thread_t th = NULL;
	if (kernel_thread_start(cam8_thread, NULL, &th) == KERN_SUCCESS) {
		thread_deallocate(th);
	}
}
