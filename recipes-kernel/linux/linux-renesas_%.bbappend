# OmniVision OX03C10 camera for OneKiwi RZ/V2H 4GB/8GB and the Renesas kit (rzv2h-evk, CN7)
# (SDK 6.0, scarthgap, Linux 6.1 + meta-rz-isp):
# 24 MHz XVCLK, I2C 0x36, one camera on CSI20, 2 lanes, 1920x1080 30 fps,
# linear RAW10 996 Mbps/lane or HDR PWL RAW12 600 Mbps/lane, both through the ISP.
#
# The OX03C10 driver keeps the IMX415 names (imx415.c, IMX415_*), so the
# Renesas ISP library accepts it. Its files replace the IMX415 files that the
# meta-rz-isp kernel patches add, so everything is done at the end of
# do_patch, after all SRC_URI patches (the patch order between layers is
# not guaranteed):
#   1. dts patch for the board (camera nodes) + ISP patches
#   2. copy the OX03C10 sensor/ISP files over the IMX415 ones
FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

OX03C10_PATCHES ?= ""
OX03C10_PATCHES:onekiwi-rzv2h-4gb = " \
    0001-onekiwi-rzv2h-4gb-ox03c10-dts.patch \
    0003-rzv2h-isp-min-capture-buffers.patch \
    0004-v4l2-async-fix-null-fwnode-deref.patch \
    0005-rzv2h-isp-10bit-input.patch \
    0006-rzv2h-isp-ox03c10-hdr-calibration.patch \
"
OX03C10_PATCHES:onekiwi-rzv2h-8gb = " \
    0002-onekiwi-rzv2h-8gb-ox03c10-dts.patch \
    0003-rzv2h-isp-min-capture-buffers.patch \
    0004-v4l2-async-fix-null-fwnode-deref.patch \
    0005-rzv2h-isp-10bit-input.patch \
    0006-rzv2h-isp-ox03c10-hdr-calibration.patch \
"
OX03C10_PATCHES:rzv2h-evk = " \
    0007-rzv2h-evk-ox03c10-dts.patch \
    0003-rzv2h-isp-min-capture-buffers.patch \
    0004-v4l2-async-fix-null-fwnode-deref.patch \
    0005-rzv2h-isp-10bit-input.patch \
    0006-rzv2h-isp-ox03c10-hdr-calibration.patch \
"

OX03C10_FILES = "imx415.c IMX415_drv.c IMX415_seq.h IMX415_config.h acamera_calibrations_ox03c10_hdr.c"

SRC_URI:append:onekiwi-rzv2h-4gb = " ${@' '.join('file://%s;apply=no' % p for p in d.getVar('OX03C10_PATCHES').split())} ${@' '.join('file://%s' % f for f in d.getVar('OX03C10_FILES').split())}"
SRC_URI:append:onekiwi-rzv2h-8gb = " ${@' '.join('file://%s;apply=no' % p for p in d.getVar('OX03C10_PATCHES').split())} ${@' '.join('file://%s' % f for f in d.getVar('OX03C10_FILES').split())}"
SRC_URI:append:rzv2h-evk = " ${@' '.join('file://%s;apply=no' % p for p in d.getVar('OX03C10_PATCHES').split())} ${@' '.join('file://%s' % f for f in d.getVar('OX03C10_FILES').split())}"

do_patch[postfuncs] += "ox03c10_apply"
ox03c10_apply() {
    [ -n "${OX03C10_PATCHES}" ] || return 0

    for p in ${OX03C10_PATCHES}; do
        if patch -p1 -R --dry-run -s -d ${S} < ${WORKDIR}/$p >/dev/null 2>&1; then
            bbnote "ox03c10: $p already applied"
        else
            bbnote "ox03c10: applying $p"
            patch -p1 -d ${S} < ${WORKDIR}/$p || bbfatal "ox03c10: $p failed to apply"
        fi
    done

    # OX03C10 sensor driver (kept as imx415.c)
    install -m 0644 ${WORKDIR}/imx415.c ${S}/drivers/media/i2c/imx415.c

    # ISP sensor wrapper for OX03C10 (1920x1080, linear and HDR)
    ISP_SENSOR_DIR=${S}/drivers/media/platform/renesas/rzv2h-isp/subdev/sensor/src/driver/sensor
    [ -d $ISP_SENSOR_DIR ] || bbfatal "ox03c10: $ISP_SENSOR_DIR not found (meta-rz-isp kernel patches missing?)"
    install -m 0644 ${WORKDIR}/IMX415_drv.c ${WORKDIR}/IMX415_seq.h ${WORKDIR}/IMX415_config.h $ISP_SENSOR_DIR/

    # ISP calibration of the HDR mode (the Makefile takes every .c in this directory)
    ISP_CALIB_DIR=${S}/drivers/media/platform/renesas/rzv2h-isp/subdev/iq/src/calibration
    [ -d $ISP_CALIB_DIR ] || bbfatal "ox03c10: $ISP_CALIB_DIR not found"
    install -m 0644 ${WORKDIR}/acamera_calibrations_ox03c10_hdr.c $ISP_CALIB_DIR/
}
