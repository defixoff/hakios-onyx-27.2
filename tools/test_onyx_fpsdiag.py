import unittest
from tools.onyx_fpsdiag import parse_fpsdiag_log


SAMPLE_LOG = """
MiniIOMobileFramebuffer: 576 frames in 5011 ms (114 a second), 13 us each in the driver, after 3841 us waiting for the GPU and, 0 of them, 0 us for the next refresh; 0 swaps waited for the frame before, 0 gave up; 51 swaps came a refresh late themselves (direct=576, dsids=3, same=0, smmu=1/0)
MiniIOMobileFramebuffer: flipping: 576 frames shown by address, 576 of them the window server's surfaces as they are (scanout); 0 flushes not taken in 25 ms; 0 underruns
MiniIOMobileFramebuffer: from one frame to the next: 479 times under 10 ms, 91 under 18, 5 under 26, 0 under 35, 1 longer (the longest 43 ms); half under 9 ms, 95 in 100 under 14 ms; 0 pauses
hakios: frame_timing (548 f): per=9050 begin=38 enc=1610 fin=3730 ren=0/0 idle=3672 us (max enc=14200 fin=21500 ren=0 idle=9800)
HakiosMetal[backboardd 34]: metal2vulkan: timing sub=585(avg=136us) enc_run=2625ms/1728 drain=613(3228us) wsched=613(390us) wcomp=0(0us) rp=4120 drw=61715(42.5us/d) pipe=0 blit=12 disp=0 prof[qwait=120ms cpu=2100ms wall=2625ms]
HakiosMetal[backboardd 34]: metal2vulkan: xray cfail=0 prob=0 tex_ref=0 surf=44/0 giveup=0 rskip=12
HakiosMetal[backboardd 34]: stderr: turnip: rp_mode total=108000 gmem=3506(ld=1[c=1(d1=0,d3=0,sub=0),ds=0],st=3506,ud=0) sysmem_auto=78069(small=73774,bw=4295) sysmem_fb=26425 sysmem_dis=0 avg_area=610098 avg_draws=3.8 overdraw=7.44 full=108000 ubwc=0/92789/lin=95 ib_m=22807/31115
HakiosGPU: 862 submissions in 5004 ms: 1023 command buffers and 38988 buffers named, 223 KB [s:216 cS:6 cL:0 o:0] out of the cache in 19 us a submission; the GPU worked 3182 us on each of 862 (0 under 0.1 ms, 0 under 0.25, 10 under 0.5, 36 under 1, 37 under 2, 105 under 4, 0 longer; 2742 ms in all); 87 waits of 1788 us, 0 over before they began; 44 IOSurfaces taken as buffers in 230 us each; 50 buffers, 243 MB; 0 submissions waited for the display's copy of a surface they draw into
adreno: gov: 30s worked 12284ms votes=0 frame_up=0(0us) cap=OPP11 MHz:ms 1150:30000
thermal: 39 of 39 sensors read; hottest sensor 2 at 72.4 C
onyx-touch: 38764 reads in 38764 polls, 3487 pts, irq=0 (ok=12534 same=26226 win=928 crc_bad=0 hdr_bad=4 max_v=1272 spi=4890us moves_slow=3/400 seq=0x42)
""".strip().splitlines()


class TestOnyxFpsDiag(unittest.TestCase):
    def test_parses_all_6_layers_and_invariants_pass(self):
        rep = parse_fpsdiag_log(SAMPLE_LOG)
        self.assertTrue(rep["invariants_ok"])
        self.assertEqual(rep["layer1_fb"]["fps"]["avg"], 114.0)
        self.assertEqual(rep["layer1_fb"]["dsids_max"], 3)
        self.assertEqual(rep["layer1_fb"]["direct_ratio_pct"], 100.0)
        self.assertEqual(rep["layer2_frame_timing"]["enc_us"]["avg"], 1610.0)
        self.assertEqual(rep["layer2_frame_timing"]["tot_us"]["avg"], 38 + 1610 + 3730)
        self.assertEqual(rep["layer3_m2v"]["us_per_draw"]["avg"], 42.5)
        self.assertEqual(rep["layer3_m2v"]["phase_prof"]["cpu_ms"]["avg"], 2100.0)
        self.assertEqual(rep["layer3_m2v"]["xray_totals"]["surf"], 44)
        self.assertEqual(rep["layer4_turnip"]["total"], 108000)
        self.assertEqual(rep["layer5_gpu"]["gpu_work_us"]["avg"], 3182.0)
        self.assertEqual(rep["layer5_gpu"]["flush_breakdown_kb"]["surf"]["avg"], 216.0)
        self.assertEqual(rep["layer5_gpu"]["gov_windows"][0]["cap_opp"], 11)
        self.assertEqual(rep["layer5_thermal"]["sensors_read"], "39/39")
        self.assertEqual(rep["layer6_touch"]["spi_max_us"], 4890)
        self.assertEqual(rep["layer6_touch"]["moves_slow_total"], 3)

    def test_guardrail_failure_detected(self):
        bad = SAMPLE_LOG + ["HakiosGPU: spare >4M miss size=65536 KB (asked=1, pool=256/256 MB)"]
        rep = parse_fpsdiag_log(bad)
        self.assertFalse(rep["invariants_ok"])
        self.assertEqual(rep["guards"]["spare_miss_4m"], 1)


if __name__ == "__main__":
    unittest.main()
