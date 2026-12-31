# meta-ox03c10 (SDK 6.0 / scarthgap / kernel 6.1)

Camera layer for the **OmniVision OX03C10 module** on `onekiwi-rzv2h-4gb` and
`onekiwi-rzv2h-8gb`, and on the Renesas RZ/V2H Evaluation Board Kit (`rzv2h-evk`,
connector CN7). Only the camera differences live here; the board BSP stays
in `meta-renesas` (OneKiwiEmbedded/renesas-rz-meta-4, branch
`feature/sdk60-onekiwi`). Same structure as `meta-imx412`.

**Two modes in one build, chosen on the board:**

```sh
/root/v4l2-init.sh        # normal
/root/v4l2-init.sh hdr    # HDR
```

**Status (2026-12-29), 8GB board:**

| | |
|---|---|
| Normal mode (RAW10) | tested: 30 fps, photo, H.264, H.265 |
| HDR mode (RAW12) | tested with the kernel, dtb and `v4l2-init.sh` of this layer: 30 fps, photo, H.264, switching between both modes |
| HDR compared with normal, same window view at dusk | outside and room visible in both; noise in dark parts 0.3 (HDR) and 2.7 (normal); the HDR sky is paler |
| Complete `core-image-weston` image, HDMI output, 4GB board | not tested yet |
| Renesas kit `rzv2h-evk` (Ver 1), CN7 | chip ID read over I2C; kernel build and pictures not tested yet |

**Using the camera (ISP photo, video, HDMI): [docs/TEST_GUIDE.md](docs/TEST_GUIDE.md),
Vietnamese: [docs/TEST_GUIDE_VI.md](docs/TEST_GUIDE_VI.md).**

**2 data lanes, not 4:** only D0 and D1 of our module reach the board. With 4
lanes the CSI-2 receiver gets malformed packets and no frames, for any lane order
or polarity. 2 lanes are enough for 1080p30.

OX03C10 module: 24 MHz XVCLK, I2C `0x36`, one camera on CSI20, 2 lanes, BGGR,
1920x1080 30 fps. The driver keeps the IMX415 names (`imx415.c`, `IMX415_*`,
entity `imx415 ...`) so the Renesas ISP software accepts it.

| Format | Sensor mode | Mbps/lane | Use |
|---|---|---|---|
| `SBGGR10_1X10` (`BG10`) | linear, HCG capture | 996 | ISP, `/dev/video0fr` |
| `SBGGR12_1X12` (`BG12`) | HDR3 combined, 12-bit PWL | 600 | ISP HDR mode, `/dev/video0fr` |

## Contents

| File | Changes |
|---|---|
| `imx415.c` | OX03C10 sensor driver -> `drivers/media/i2c/imx415.c` |
| `IMX415_drv.c`, `IMX415_seq.h`, `IMX415_config.h` | ISP sensor wrapper (preset 0/1 = RAW10, 2/3 = HDR RAW12, exposure and analog gain 1x..15.5x) |
| `acamera_calibrations_ox03c10_hdr.c` | ISP tables of the HDR mode: decompander, static white balance, maximum ISP gain |
| `0001-*-4gb-*.patch`, `0002-*-8gb-*.patch` | camera nodes of the board dts |
| `0007-rzv2h-evk-*.patch` | camera nodes of the Renesas kit dts |
| `0003-rzv2h-isp-min-capture-buffers.patch` | ISP reports 6 capture buffers (GStreamer frame rate) |
| `0004-v4l2-async-fix-null-fwnode-deref.patch` | `match_fwnode()` checks `sd->fwnode` |
| `0005-rzv2h-isp-10bit-input.patch` | ISP core input 10-bit (stock: 12-bit) |
| `0006-rzv2h-isp-ox03c10-hdr-calibration.patch` | ISP native WDR mode uses the linear tables + the HDR ones above |
| `recipes-app/v2h-isp-scripts` | OX03C10 `v4l2-init.sh` in `/root` |

dts change: 2 data lanes (sensor and CSI20 side), `clk_ext_camera` 24 MHz, `imx415a@36` on `i2c6_csi0`, no
`reset-gpios`; P3_1 (camera power) and P3_0 (camera reset) are held high by
gpio-hogs, `lens` and `sensor` enabled. The ISP nodes come from `meta-onekiwi`.

All kernel changes are done at the end of `do_patch` (`ox03c10_apply`), after
the meta-rz-isp kernel patches.

The register tables come from the Rockchip OX03C10 driver (GPL-2.0), with a
10 ms wait after the soft reset, `0x3820 = 0x20` (BGGR) and `0x4317 = 0x08` (no
embedded rows) added.

## Renesas RZ/V2H kit (`rzv2h-evk`)

Connect the module to **CN7** (CSI-2 CH0), power off first. Check that pin 1 (GND)
of the cable is on pin 1 at both ends: a reversed cable puts 3.3 V on GND.

| | Kit, CN7 |
|---|---|
| CSI / I2C | CSI20 / `i2c-0` |
| Camera power (pin 17) | PB2, high |
| Camera reset (pin 18) | P6_4, held high by a gpio-hog |

- The kit uses one camera with this layer (stock meta-rz-isp: two IMX415).
- dtb: `r9a09g057h44-rzv2h-evk.dtb` (Ver 1), `r9a09g057h44-rzv2h-evk-ver2.dtb` (Ver 2).
- Kernel, U-Boot and TF-A come from the Renesas repositories. Do not flash a OneKiwi
  bootloader on the kit, the DDR setting is different.

## HDR mode

The sensor takes three captures per frame (HCG, LCG, very short) and combines them
to 20 bits, sent as 12-bit PWL data. The ISP expands the data with decompander 1
(`WDR_MODE_NATIVE`), then its tone mapping makes the 8-bit picture.

- The analog gain is the same for the three captures, the ISP exposure control
  sets it.
- In HDR mode the sensor applies part of the white balance (`0x5280`, `0x5480`,
  `0x5880`). These registers and `ox03c10_hdr_static_wb` belong together.
- The first 40 % of the ISP range is linear, brighter parts are compressed. In
  very dark scenes HDR mode may show more noise than normal mode (not measured).

Renesas supports only linear and 2-exposure HDR in the ISP package; the native
mode used here is in the driver but not on the Renesas support list.

## Build

Layers next to `poky`: `meta-renesas`, `meta-rz-features/meta-rz-isp`,
`meta-ox03c10`.
```
cp meta-ox03c10/docs/template/conf/onekiwi-rzv2h-8gb/*.conf build/conf/   # or onekiwi-rzv2h-4gb, rzv2h-evk
MACHINE=onekiwi-rzv2h-8gb bitbake linux-renesas -c cleansstate
MACHINE=onekiwi-rzv2h-8gb bitbake core-image-weston
```
For the Renesas kit use `MACHINE=rzv2h-evk`.

Or replace the camera layer line in your own `bblayers.conf`. Do not combine
with another camera layer (`meta-imx412`, `meta-imx415-arducam`).

## Board test

1. Chip ID, works with any image (our module: `0x58 0x03 0x43`):
```
i2ctransfer -y 12 w2@0x36 0x30 0x0a r3     # OneKiwi 8GB
i2ctransfer -y 0 w2@0x36 0x30 0x0a r3      # Renesas kit, CN7
```

2. New `Image` + dtb, then the driver:
```
dmesg | grep -i -E 'ox03c10|imx415'      # OX03C10 chip ID 58 ..
media-ctl -p -d /dev/media0
```

3. Raw capture without the ISP. Do it after a reboot, before `v4l2-init.sh`:
once the ISP has streamed, the CRU keeps the 996 Mbps setting.
```
M=/dev/media0
ent() { media-ctl -p -d $M | sed -n "s/^- entity [0-9]*: \($1.*\) (.*$/\1/p" | head -1; }
S=$(ent imx415); C=$(ent rzg2l_csi2); V=$(ent CRU)
F="fmt:SBGGR12_1X12/1920x1080 field:none"
media-ctl -d $M -r
media-ctl -d $M -V "'$C':1 [$F]"
media-ctl -d $M -V "'$S':0 [$F]"
media-ctl -d $M -l "'$C':1 -> '$V':0 [1]"
media-ctl -d $M -l "'$S':0 -> '$C':0 [1]"
v4l2-ctl -d $(media-ctl -d $M -e "$S") -c test_pattern=1      # colour bars, 0 = off
v4l2-ctl -d $(media-ctl -d $M -e "$V") --set-fmt-video=width=1920,height=1080,pixelformat=BG12 \
    --stream-mmap --stream-count=60 --stream-to=/tmp/ox_raw12.raw
```
For the 996 Mbps link use `SBGGR10_1X10` and `BG10`.

4. ISP:
```
cd /root && ./v4l2-init.sh        # or: ./v4l2-init.sh hdr
v4l2-ctl -d /dev/video0fr --stream-mmap --stream-count=300 --stream-to=/dev/null
```
Photo, video and HDMI commands: [docs/TEST_GUIDE.md](docs/TEST_GUIDE.md).

Purple dark areas mean a wrong black level (`0x4027`, 0x32 in the RAW10 table).

If the ISP colours are wrong (red and blue swapped, or green/purple), try the
Bayer order without a rebuild. Default 3 = B first, 0 = R, 1 = Gr, 2 = Gb:
```
echo 0 > $(find /sys/module -name ox_rggb_start)
v4l2-ctl -d /dev/video0fr -c isp_sensor_preset=1
v4l2-ctl -d /dev/video0fr -c isp_sensor_preset=0
```

## Not done yet

- ISP tuning: the ISP calibration is still the Renesas IMX415 one, so colour and
  noise are not final. The sensor black level is set to match it.
- HDR mode: colour of very bright areas (the sky turns pale), test in direct
  sunlight and in dark scenes.
- HDR mode: green edges can appear on bright objects while the camera moves.
