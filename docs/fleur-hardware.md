# fleur Hardware Survey

Device: POCO M4 Pro 4G / Redmi Note 11S 4G (codename `fleur`, variants `fleur_p`, `miel`, `miel_p`)
SoC: MediaTek Helio G96 (**MT6781**)
Stock kernel: 4.19 (Android S / MIUI 13)
Bootloader: unlocked, A/B slots, secure boot off

## SoC: MT6781 vs MT6785 (rosemary)

| Feature | MT6781 (fleur) | MT6785 (rosemary) | Mainline status |
|---------|---------------|-------------------|-----------------|
| CPU cluster 0 | 6x Cortex-A55 @ 2.0 GHz | 6x Cortex-A55 @ 2.0 GHz | Same |
| CPU cluster 1 | 2x Cortex-A75 @ 2.05 GHz | 2x Cortex-A75 @ 2.05 GHz | Same |
| GPU | Mali-G57 MC2 (Valhall) | Mali-G76 MC4 (Bifrost) | Panfrost supports both |
| Display pipeline | MTK DSI + OVL + **DSC_WRAP0** | MTK DSI + OVL | **Different routing map** (MT8186-class) and DSC required |
| ISP | MT6781 ISP | MT6785 ISP | Unknown compatibility |
| USB | MTU3 (USB 2.0) | MTU3 (USB 2.0) | Same |
| UFS | UFS HCI + PHY | UFS HCI + PHY | Same addresses |
| PMIC | **MT6358** (main) + **MT6370** (sub: charger/fuel gauge/DSV/BLED) | **MT6359** + MT6360 sub-PMIC | **Different!** |
| Connectivity | CONSYS gen4m | CONSYS gen4m | Same driver |

**Key risk**: MT6781 uses **MT6358** as the main PMIC (regulators, RTC, keys, AUXADC — 52 references in the stock DTS) with **MT6370** as the sub-PMIC (charger, fuel gauge, Type-C PD, DSV, backlight/RGB LED), while rosemary uses **MT6359** + separate **MT6360**. The mainline kernel has drivers for all three, but the board file cannot reuse rosemary's PMIC nodes directly.

### Known register-map differences (verified on hardware / vendor source)

- **Topckgen mux map is NOT MT6785's.** MT6781 `CK_CFG_0` is at `0x40`
  (MT6785: `0x20`), and the `0x004` CFG_UPDATE bit numbers differ:
  MT6781 MFG mux = `CK_CFG_0` bits 16-17 with update bit **2**
  (MT6785 driver currently writes `0x50` / bit 14 = vendor `CK_CFG_1`
  CAMTG1..4 and MSDC30_1 update). Vendor ground truth:
  `work/vendor-fleur/drivers/clk/mediatek/clk-mt6781.c`.
  MT6781 `mfg_parents = clk26m, mfgpll_ck, mainpll_d3, mainpll_d5`
  (MT6785 driver has `univpll_d3` at index 2). No MFG mux notifier on MT6781.
  Current live state: `CK_CFG_0 = 0x01010001` -> mfg_sel=1 (mfgpll),
  MFGPLL_CON1 `0x031713b1` -> pcw 0x1713b1, postdiv 8 = 300 MHz.
- **PMIC INT is EINT 144 = GPIO202** (EINT-only pin). GPIO144 is I2C0 SCL
  (touch bitbang) with `NO_EINT_SUPPORT`. `main_pmic` DT:
  `interrupts = <0x90 0x04>` + `pmic_keys` as a **direct child**
  (`compatible = "mediatek,mt6358-keys"`).
- **Display MMSYS** is MT8186-class (`0xf04/0xf0c/0xf14/...`) and the panel is
  DSC-only — see `docs/fleur-display-dsc.md`.
- **PSCI**: a `psci` node (`compatible = "arm,psci-1.0"; method = "smc";`) is
  required for 8 CPUs; without it only 1 CPU boots. (The old Dec-08
  "PSCI crashes the secure world" finding does not apply to the current
  kernel 7.3.4 + firmware combination.)

## PMIC: MT6358 (main) + MT6370 (sub)

- **MT6358** — main PMIC, the MT6359/MT6362 family sibling driven by
  `mt6397-core.c` + `mt6358-regulator`/`mt6358-rtc`/`mt6358-keys`/`mt6358-auxadc`.
  All board rails (`vproc11/vproc12/vemc/vmch/vmc/...`) come from here.
- **MT6370** — sub-PMIC on the same PMIC wrapper (I2C):
  - **Interrupt**: GPIO3 (direct GPIO number)
- **Charger**: Integrated primary charger (`mediatek,mt6370_pmu_charger`)
  - ICHG: 2A, AICR: 0.5A, CV: 4.35V
  - MIVR: 4.4V, IEOC: 150mA
- **Type-C PD**: MT6370 PD controller (Richtek TCPC)
  - VID: 0x29CF, PID: 0x5081
  - Interrupt: GPIO24
  - Role: Try.SNK (default)
  - Source PDO: 5V, 1.5A
  - Sink PDO: 5V, 2A
- **Fuel gauge**: `mediatek,bat_gm30` (embedded, R_sense = 5 mΩ)
- **Flash LED**: Dual FLED (FLED1: 300mA torch / 1.2A strobe, FLED2: 200mA torch / 1.0A strobe)
- **Backlight LED**: 4-channel BLED, PWM mode, 11-bit resolution
- **RGB LED**: 4-channel constant current
- **DC servo**: Negative/positive voltage generation

**No separate MT6360-class sub-PMIC**: unlike rosemary (MT6359 + MT6360), fleur
splits the work as MT6358 (main rails) + MT6370 (charger/gauge/DSV/LEDs).

## Display

**The panel is a DSC-only part, not the NT35695 LCM.** The stock DTBO node
`dsi_panel_k7s_38_0c_0a_video` maps to the vendor driver
`drivers/gpu/drm/panel/dsi_panel_k7s_38_0c_0a_video.c` (variants `0a` / `0b`),
which uses a different IC: `0xF1 0x5A/A5` unlock pairs, `0xB0` page offsets,
`0x9D 0x01` + an 89-byte `0x9E` PPS for DSC, `0xB2` dimming, `0x53 0x30`,
msleep 140, `0x29`. The earlier "NT35695 AMOLED, cmd mode" entry below was
wrong (taken from the wrong vendor LCM driver).

- **Panel variant**: `dsi_panel_k7s_38_0c_0a_video` (007/008 boards)
- **Resolution**: 1080x2400 @ 60 Hz
- **Interface**: DSI **video mode, burst**, 4 lanes, DSC compressed
  (1.1, 8 bpp, two 540x40 slices, chunk 540, pic 1080x2400)
- **Data rate**: fixed **1100 Mbps/lane** (not pixelclock*bpp/lanes)
- **Link timing (MODE0)**: HFP 184, HSA 80, HBP 130, VFP 1236, VSA 2, VBP 10,
  pixel clock 322629 kHz
- **Framebuffer**: 0x7e605000, 1080x2400, 32 bpp (VRAM 0x017e8000 = 25 MB)
- **Display chain** (MT6781, loader-native):
  `OVL0_2L -> RDMA0 -> COLOR0 -> CCORR0 -> AAL0 -> GAMMA0 -> POSTMASK0 ->
  DITHER0 -> DSC_WRAP0 -> DSI0`
- **DSC register block**: `disp_dsc_wrap@14012000`, compatible
  `mediatek,mt6781-disp-dsc`
- **Power rails**: VDDI 1.8 V (GPIO), VCI / AVDD-ELVDD (GPIO), plus DSV
  pos/neg from the MT6370 sub-PMIC
- **ESD read**: DCS `0x0A` returns `0x9D` (the panel's own ESD table)

### Relationship to rosemary
Rosemary uses `dsi_panel_k7_38_0c_0a_fhdp_video` (video mode, 90 Hz family),
which is a *different* panel driver. The MT6781 display pipeline is NOT the
MT6785 map: it uses the MT8186-class DISP routing registers and a separate
DSC block that must be programmed for any output to decode. See
`docs/boot-debug-status.md` Dec-18 addendum for the full DSC bring-up.

---

### Historical (incorrect) notes from the first hardware survey

- Panel: NT35695 AMOLED, 1080x2400, DSI command mode
- Vendor: Truly (variants `0a` / `0b`)
- Panel name: `nt35695_fhd_dsi_cmd_truly_rt5081_drv`
- Resolution: 1080x2400 @ 60 Hz
- VRAM size: 0x017e8000 (25 MB)
- Framebuffer base: 0x7e605000
- Interface: DSI command mode (not video mode)

## Touch

- **IC**: FocalTech FT3518 compatible
- **Interface**: I2C0 @ 0x38 (bitbang i2c-0, SCL=GPIO144 / SDA per board)
- **Interrupt**: GPIO15 (edge falling) = EINT 15, irq 30
- **Reset**: GPIO16
- **Resolution**: 1080x2400
- **Max touch points**: 10
- **Button keys**: 3 virtual keys (local codes 139, 172, 158)

**Working driver**: `drivers/input/touchscreen/focaltech-ft3418.c`
(`ft3418_ts`, `event1`). Verified on hardware since usb465; KWin/libinput
receives events. Lift frame `4a f8 0a f8 00 00` -> UP with x=y=0x0af8
(handled before the range check).

**Bus-wedge gotcha**: unbinding the touch driver on a live panel wedges the
bitbang bus (SDA/SCL stay low). MTK paris `mtk_gpio_set_config()` only
implements `PIN_CONFIG_INPUT_DEBOUNCE`, so open-drain emulation fails and the
9-clock recovery does not work — **only a reboot recovers**. Never
`echo unbind` this driver on a running panel.

**Difference from rosemary**: Different touch IC. Mainline has `focaltech_fts` driver.

## Fingerprint

- **IC**: FPC (Fingerprint Cards) capacitive side-mounted sensor
- **Interface**: SPI0 @ 0 (CS0)
- **Reset**: GPIO7
- **Power**: GPIO56
- **SPI frequency**: 10 MHz
- **Wakeup**: Enabled
- **Netlink event**: 31

**Difference from rosemary**: Rosemary uses Goodix oswego_m (GF3626ZS1/GF3626HM). Mainline has `fpc1020` driver for FPC sensors.

## Audio

- **Audio devices**: SIA81xx (Siasun) on I2C6
- **Smart PA**: Four-Semi FS16XX (stereo) on I2C6
- **Headset detect**: MT6370 ACCDET (PMIC-integrated)
- **Speaker**: Two FS16XX amplifiers (left/right)

**Difference from rosemary**: Rosemary has its own audio setup. Fleur uses SIA81xx + Four-Semi FS16XX.

## Cameras

Multiple sensor variants (batch-dependent):

| Position | Sensor | Resolution | Notes |
|----------|--------|------------|-------|
| Main | OV64B40 | 64 MP | Or S5KHMSD 108 MP |
| Ultrawide | IMX355 | 8 MP | |
| Front | IMX471 | 16 MP | |
| Macro | GC02M1 | 2 MP | |
| Depth | Variant | — | Depth sensor |

**Camera GPIOs**:
- cam0_rst: GPIO20
- cam1_rst: GPIO18
- cam2_rst: GPIO22
- cam3_rst: GPIO26
- cam4_rst: GPIO24
- cam0 DCDC: GPIO29
- cam0 VCAMD: GPIO167
- cam0 VCAMA: GPIO3
- cam0 VCAMIO: GPIO8

## Storage

- **UFS**: UFS HCI @ 0x11270000, PHY @ 0x11fa0000 (same as rosemary)
- **microSD**: mmc1, card detect GPIO8
- **eMMC**: mmc0 (disabled, not present)

## USB

- **Type-C**: MT6370 PD controller
- **USB role**: OTG (dual role)
- **Speed**: High-speed (USB 2.0)

## Connectivity

- **Wi-Fi/BT**: CONSYS gen4m (same driver as rosemary)
- **GPS**: L1/L5 LNA control via GPIO 172/173
- **NFC**: **Not present** on fleur (rosemary has ST21NFCD)

## Haptics

- **IC**: AW8622 (from defconfig)
- **Interface**: Likely I2C (standard for AW8622)

**Note**: Rosemary has both `regulator-haptic` and `aw8622` nodes. Fleur likely uses AW8622.

## Battery

- **Type**: Embedded lithium-ion
- **Fuel gauge**: MT6370 integrated (`bat_gm30`)
- **R_sense**: 5 mΩ
- **Capacity**: ~5000 mAh (design, verify from stock ROM)
- **Voltage range**: 3.35V (0%) to 4.4V (100%)

## Key Differences Summary (fleur vs rosemary)

| Component | fleur | rosemary | Impact |
|-----------|-------|----------|--------|
| **PMIC** | MT6370 (integrated) | MT6359 + MT6360 | **Major** — different board file needed |
| **SoC** | MT6781 | MT6785 | **Major** — different dtsi base |
| **Display** | k7s_38_0c_0a (DSC, video mode) | dsi_panel_k7_38_0c_0a (video mode) | **Major** — MT8186-class routing + DSC block required; **DONE (usb460)** |
| **Touch** | FocalTech FT3518 | Unknown | **Low** — mainline driver exists |
| **Fingerprint** | FPC (SPI0) | Goodix oswego_m | **Low** — likely no mainline driver |
| **Audio** | SIA81xx + FS16XX | Unknown | **Medium** — audio DSP firmware |
| **NFC** | Not present | ST21NFCD | **None** — skip |
| **Charge pump** | BQ2597X (I2C5) | LN8000 (I2C7) | **Low** — may not need |
| **GPU** | Mali-G57 MC2 | Mali-G76 MC4 | **Low** — Panfrost supports both |

## SoC-Level Risk List

1. **PMIC difference (MT6370 vs MT6359)**: The board file cannot reuse rosemary's PMIC nodes. MT6370 has integrated charger and fuel gauge. Mainline has `mt6370-pmic` driver, but the board file needs to be written from scratch for the PMIC section.

2. **Display pipeline**: MT6781's display pipeline is **not** the MT6785 map — it uses the MT8186-class DISP routing registers (0xF04/0xF0C/0xF14/0xF20/0xF28/0xF30/0xF38) plus a separate DSC_WRAP0 encoder at 0x14012000. The panel (`dsi_panel_k7s_38_0c_0a_video`) is a DSC-only part in video mode. Both the routing and a full DSC encoder port were required; **working since usb460** (see `docs/boot-debug-status.md`).

3. **ISP compatibility**: Unknown. The MT6781 ISP may differ from MT6785. Camera bring-up is deprioritized.

4. **Audio DSP**: The SIA81xx audio devices may require firmware. Rosemary's audio DSP firmware stalls — may be the same issue.

5. **Modem**: Upstream in-progress. Calls/SMS/data are long-term and uncertain.

## Phase 3 Plan

1. Create `arch/arm64/boot/dts/mediatek/mt6781-xiaomi-fleur.dts` based on:
   - Stock `fleur.dts` for board-specific nodes
   - Rosemary's `mt6785-xiaomi-rosemary.dts` for structure/layout
   - MT6370 PMIC nodes from stock DTS
   - Display/touch/fingerprint/audio nodes from stock DTS

2. Create `configs/mt6781-fleur.config` from `configs/mt6785-rosemary.config`, adjusted for:
   - MT6370 PMIC drivers
   - Panel driver for `dsi_panel_k7s_38_0c_0a_video` (DSC)
   - FocalTech touch driver
   - FPC fingerprint driver
   - SIA81xx audio drivers
   - AW8622 haptics driver

3. Build: `make ARCH=arm64 LLVM=1 olddefconfig && make ARCH=arm64 LLVM=1 -j Image dtbs modules`