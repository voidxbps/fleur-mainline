# fleur display: DSC + DSI register reference (verified on hardware)

Working configuration, boot `usb460`, 2026-12-18. Every value below was read
back from the live phone and matches the loader's (LK's) own register dump
byte for byte.

Panel: `dsi_panel_k7s_38_0c_0a_video` — DSC-only, 1080x2400 @ 60 Hz, 4 lanes.
SoC: MT6781 (Helio G96). Display path:

```
OVL0_2L -> RDMA0 -> COLOR0 -> CCORR0 -> AAL0 -> GAMMA0 ->
POSTMASK0 -> DITHER0 -> DSC_WRAP0 -> DSI0
```

---

## 1. MMSYS routing (base 0x14000000)

MT6781 does **not** use the MT6785 routing map. The MT6785 offsets
(0xF44 RDMA0_SOUT_SEL, 0xF74 RDMA0_SEL_IN, 0xF8C DSI0_SEL_IN, ...) read 0
and are unwritable here. MT6781 uses the MT8186-class DISP map:

| Offset | Name | Working value | Meaning |
|--------|------|---------------|---------|
| 0xF04 | MMSYS_OVL_CON | 0x4 (mask 0xC) | OVL0_2L_GO_BLEND |
| 0xF0C | RDMA0_SOUT_SEL | 1 | RDMA0 -> COLOR0 (0 = DSI0) |
| 0xF14 | OVL0_2L_MOUT_EN | 1 | OVL0_2L -> RDMA0 |
| 0xF18 | OVL0_MOUT_EN | 0 | OVL0 unused |
| 0xF1C | RSZ0_MOUT_EN | 0 | RSZ0 unused |
| 0xF20 | DITHER0_MOUT_EN | 4 | DITHER0 -> DSC_WRAP0 (BIT2) |
| 0xF28 | RDMA0_SEL_IN | 2 | RDMA0 <- OVL0_2L (0=OVL0, 1=RSZ0, 2=OVL0_2L) |
| 0xF30 | DSI0_SEL_IN | 2 | DSI0 <- DSC_WRAP0 (0=RDMA0, 1=DITHER0, 2=DSC) |
| 0xF38 | DSC_WRAP0_MOUT_EN | 2 | DSC_WRAP0 -> DSI0 (BIT1) |

Note 0xF34 is **WDMA0_SEL_IN**, not a WCG selector.

The PQ blocks between COLOR0 and DITHER0 have no muxes — they are wired in a
fixed order, so only the entry, the DITHER0->DSC hop and the DSC->DSI hop need
routing registers. This matches the vendor's
`mtk_ddp_mout_en_MT6781()` / `mtk_ddp_sel_in_MT6781()` /
`mtk_ddp_sout_sel_MT6781()` tables exactly.

## 2. DSI (base 0x14013000)

| Offset | Name | Working value | Decode |
|--------|------|---------------|--------|
| 0x14 | MODE_CTRL | 3 | burst video mode |
| 0x18 | TXRX_CTRL | 0x0001003c | LANE_NUM 0xf, HSTX_CKLP_EN |
| 0x1C | PSCTRL | 0x2c050438 | see below |
| 0x20 | VSA_NL | 2 | |
| 0x24 | VBP_NL | 10 | |
| 0x28 | VFP_NL | 1236 | |
| 0x2C | VACT_NL | 2400 | |
| 0x38 | SIZE_CON | 0x09600168 | height 2400, width 360 |
| 0x50 | HSA_WC | 0xEC = 236 | |
| 0x54 | HBP_WC | 0x26C = 620 | |
| 0x58 | HFP_WC | 0x21C = 540 | |

### PSCTRL 0x2c050438 decode

| Bits | Field | Value |
|------|-------|-------|
| 14:0 | PS_WC | 0x438 = **1080** |
| 18:16 | PS_SEL | **5** = DSC compressed |
| 31:26 | CUSTOM_HEADER | 0xB |

`PS_SEL` is **three bits** on MT6781 (`FLD_DSI_PS_SEL = REG_FLD_MSB_LSB(18,16)`
in the vendor `ddp_reg_dsi.h`). Mainline's `GENMASK(17,16)` cannot express 5.

### SIZE_CON width is not hactive

With DSC, `SIZE_CON` carries `ps_wc / 3` = 1080/3 = **360**, not 1080. This is
the vendor `mtk_dsi_ps_control_vact()` DSC branch:

```
ps_wc  = ((chunk_size + 2) / 3) * 3;   // 540 -> 540
if (slice_mode == 1) ps_wc *= 2;       // -> 1080
PS_SEL = 5;
size   = (height << 16) + (ps_wc / 3); // 0x09600168
```

### DSC porch formula — no d-phy cycle subtraction

The porches convert with the **uncompressed** 3 bytes/pixel and no phy-cycle
adjustment (the vendor does not apply one in the DSC path):

```
HSA_WC = hsa * 3 - 4        = 80  * 3 - 4  = 236
HBP_WC = (hbp + hsa) * 3 - 10 = 210 * 3 - 10 = 620
HFP_WC = hfp * 3 - 12       = 184 * 3 - 12 = 540
```

The non-DSC path uses `mtk_dsi_config_vdo_timing_per_frame_lp()` instead, which
does subtract the phy cycles. Do not mix the two.

### PHY timcons (data rate dependent)

| Offset | Value |
|--------|-------|
| 0x110 | 0x0c11090b |
| 0x114 | 0x1637102c |
| 0x118 | 0x0e320103 |
| 0x11C | 0x0016120b |

### Link rate is FIXED at 1100 Mbps/lane

Do **not** use `pixelclock * bpp / lanes`. That yields ~1.9 Gbps/lane for this
mode and overruns the panel. The vendor `ext_params.data_rate = DATA_RATE` is a
literal 1100 (Mbps), and the panel's DSC decoder expects exactly that.

## 3. DSC_WRAP0 (base 0x14012000)

| Offset | Name | Working value |
|--------|------|---------------|
| 0x00 | CON | 0x00014001 (DSC_EN \| UFOE_SEL) |
| 0x18 | PIC_W | 0x01670438 (pic_group_width-1 = 0x167, w = 0x438) |
| 0x1C | PIC_H | 0x095f095f (height_ext-1 = 0x95f, h-1 = 0x95f) |
| 0x20 | SLICE_W | 0x00b3021c (slice_group_width-1 = 0xb3, slice_w = 0x21c=540) |
| 0x24 | SLICE_H | 0x003b0027 |
| 0x28 | CHUNK_SIZE | 0x21c = 540 |
| 0x2C | BUF_SIZE | 0x5460 |
| 0x30 | MODE | 0x00010201 (slice_mode, init_delay_height << 8) |
| 0x34 | CFG | 0x22 |
| 0x70 | OBUF | 0x800002c2 |
| 0x200 | SHADOW | 0x20 (mask 0x60) |

### PPS0..PPS19 at 0x80..0xCC

Read from the live DSC block; these are the compressed stream's picture
parameter set, packed two 16-bit fields per word:

```
0x80 000c8089   0x84 020e0200   0x88 03dd0020   0x8c 000c0007
0x90 028b0277   0x94 10f01800   0x98 20000c03   0x9c 330b0b06
0xa0 382a1c0e   0xa4 69625446   0xa8 7b797770   0xac 00007e7d
0xb0 00800880   0xb4 f8c100a1   0xb8 e8e3f0e3   0xbc e103e0e3
0xc0 d943e123   0xc4 d185d965   0xc8 d1a7d1a5   0xcc 0000d1ed
```

Decode of the first words against the vendor `mtk_dsc_config()`:
- PPS0 = line_buf_depth 9 | bpc 8<<4 | bpp 128<<8 | rct_on<<18 | bp_en<<19
- PPS1 = xmit_delay 512 | dec_delay 526<<16
- PPS2 = scale_value 32 | increment_interval 989<<16
- PPS3 = decrement_interval 7 | line_bpg_offset 12<<16
- PPS4 = nfl_bpg_offset 631 | slice_bpg_offset 651<<16
- PPS5 = initial_offset 6144 | final_offset 4336<<16
- PPS6 = flatness_min_qp 3 | flatness_max_qp 12<<8 | rc_model_size 8192<<16,
  then **overwritten with the literal 0x20000c03** (vendor does this too, and
  the loader's register shows the literal)
- PPS7..PPS19 are fixed RC range table / target offset constants

`mtk_dsc_start()` additionally sets DSC_EN, `EMPTY_FLAG_SEL` 0x4000 and
`OBUF` 0x800002c2 ("output buffer as FHD+").

## 4. Panel init: the DSC part

The sequence that matters for decoding (full table in
`drivers/gpu/drm/panel/panel-novatek-nt35695.c`):

```c
{ 0x9d, 1, { 0x01 } },     /* DSC on */
{ 0x9e, 89, { 0x11, 0x00, 0x00, 0x89, 0x30, 0x80, 0x09, 0x60,
              0x04, 0x38, 0x00, 0x28, 0x02, 0x1C, 0x02, 0x1C,
              0x02, 0x00, 0x02, 0x0E, 0x00, 0x20, 0x03, 0xDD,
              0x00, 0x07, 0x00, 0x0C, 0x02, 0x77, 0x02, 0x8B,
              0x18, 0x00, 0x10, 0xF0, 0x03, 0x0C, 0x20, 0x00,
              0x06, 0x0B, 0x0B, 0x33, 0x0E, 0x1C, 0x2A, 0x38,
              0x46, 0x54, 0x62, 0x69, 0x70, 0x77, 0x79, 0x7B,
              0x7D, 0x7E, 0x01, 0x02, 0x01, 0x00, 0x09, 0x40,
              0x09, 0xBE, 0x19, 0xFC, 0x19, 0xFA, 0x19, 0xF8,
              0x1A, 0x38, 0x1A, 0x78, 0x1A, 0xB6, 0x2A, 0xF6,
              0x2B, 0x34, 0x2B, 0x74, 0x3B, 0x74, 0x6B, 0xF4,
              0x00 } },
```

Sending `0x9D 0x00` instead (DSC off) is what produced the "panel lit but
showing static/snow" state: the panel is powered and scanning but cannot
decode an uncompressed stream.

## 5. Symptom → cause table

| Symptom | Cause |
|---------|-------|
| Screen black, no backlight | panel never initialised (wrong LCM table) |
| Panel lit, static/snow, fb writes do nothing | DSC off at the panel, or no DSC encoder in the path |
| Garbled / shifted / colour-rotated text | DSC encoder/panel PPS mismatch |
| Image but wrong colours | PS_SEL or CUSTOM_HEADER wrong |
| Panel lights then goes dark | link rate wrong (panel's DSC decoder loses sync) |
| RDMA FIFO full, OVL never completes a frame | routing wrong: RDMA feeding a block nobody reads (the original usb447 deadlock) |
| DSI BUFFER_UNDERRUN | DSI starved: upstream not producing, or SIZE_CON/PS_WC wrong |
