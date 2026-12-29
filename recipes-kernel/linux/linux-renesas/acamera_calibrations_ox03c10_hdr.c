// SPDX-License-Identifier: GPL-2.0
/*
 * ISP calibration for the OX03C10 HDR3 mode (WDR_MODE_NATIVE).
 *
 * All tables come from the linear mode, except the ones below.
 */
#include <linux/string.h>
#include "acamera_command_api.h"
#include "acamera_sensor_api.h"
#include "acamera_firmware_settings.h"

/*
 * Decompander 1: 12-bit PWL data of the sensor (registers 0x5E01-0x5E84) to
 * 20-bit ISP data, one node every 16 codes.
 * Black level 64 of the sensor -> 200 << 8 (black level of the linear mode).
 * Gain 128 up to 40 % of the output range, then a logarithmic roll-off, so that
 * the 20-bit range of the sensor fits.
 */
static uint32_t ox03c10_hdr_decompander1[] = {
    43008, 45056, 47104, 49152, 51200, 53248, 55296, 57344,
    59392, 61440, 63488, 65536, 67584, 69632, 71680, 73728,
    75776, 92420, 109064, 125708, 143360, 176128, 208896, 241664,
    276480, 342016, 407552, 470339, 511818, 557282, 586189, 607429,
    624229, 638127, 649980, 660313, 669472, 677697, 685161, 691993,
    698291, 704133, 709581, 714684, 719484, 724014, 728304, 732376,
    736490, 743707, 750331, 756452, 762027, 765614, 769048, 772342,
    775507, 778553, 781487, 784319, 787055, 789701, 792263, 794746,
    797155, 799495, 801768, 803979, 806131, 808228, 810271, 812263,
    814208, 816107, 817963, 819776, 821550, 823286, 824985, 826649,
    828279, 829877, 831445, 832982, 834490, 835971, 837425, 838854,
    840258, 841637, 842994, 844328, 845640, 846931, 848242, 850111,
    851937, 853723, 855471, 857181, 858856, 860497, 862105, 863682,
    865229, 866746, 868236, 869698, 871135, 872546, 873933, 875297,
    876638, 877957, 879255, 880532, 881790, 883028, 884247, 885448,
    886632, 887799, 888949, 890082, 891201, 892303, 893391, 894465,
    895524, 896570, 897602, 898621, 899628, 900622, 901604, 902574,
    903533, 904481, 905417, 906343, 907258, 908163, 909058, 909943,
    910819, 911685, 912542, 913390, 914229, 915059, 915921, 917361,
    918777, 920167, 921534, 922879, 924201, 925502, 926783, 928043,
    929284, 930506, 931710, 932896, 934066, 935218, 936354, 937475,
    938596, 939947, 941276, 942583, 943869, 945135, 946382, 947609,
    948819, 950010, 951184, 952341, 953482, 954607, 955716, 956811,
    957890, 958956, 960008, 961046, 962071, 963083, 964082, 965070,
    966045, 967009, 967961, 968902, 969833, 970783, 972166, 973526,
    974864, 976180, 977475, 978749, 980003, 981239, 982455, 983654,
    984835, 985999, 987147, 988278, 989394, 990494, 991580, 992651,
    993747, 995392, 997005, 998586, 1000137, 1001658, 1003151, 1004618,
    1006057, 1007472, 1008863, 1010229, 1011573, 1012896, 1014196, 1015476,
    1016737, 1017977, 1019199, 1020403, 1021589, 1022758, 1023910, 1025046,
    1026201, 1027852, 1029470, 1031056, 1032612, 1034138, 1035636, 1037106,
    1038550, 1039969, 1041363, 1042734, 1044082, 1045407, 1046712, 1047995,
    1048575,
};

/*
 * R, Gr, Gb, B. The sensor already applies R 2.04x and B 1.89x in HDR mode:
 * linear mode values {456, 256, 256, 563} divided by these gains.
 */
static uint16_t ox03c10_hdr_static_wb[] = {223, 256, 256, 298};

#define OX03C10_CMOS_CONTROL_MAX_ISP_DG 10
static uint32_t ox03c10_hdr_cmos_control[32];

static LookupTable lut_decompander1 = {.ptr = ox03c10_hdr_decompander1, .rows = 1, .cols = sizeof( ox03c10_hdr_decompander1 ) / sizeof( ox03c10_hdr_decompander1[0] ), .width = sizeof( ox03c10_hdr_decompander1[0] )};
static LookupTable lut_static_wb = {.ptr = ox03c10_hdr_static_wb, .rows = 1, .cols = sizeof( ox03c10_hdr_static_wb ) / sizeof( ox03c10_hdr_static_wb[0] ), .width = sizeof( ox03c10_hdr_static_wb[0] )};
static LookupTable lut_cmos_control = {.ptr = ox03c10_hdr_cmos_control, .rows = 1, .cols = 0, .width = sizeof( ox03c10_hdr_cmos_control[0] )};

/* Call after the linear mode tables are set in c */
void ox03c10_hdr_calibrations( ACameraCalibrations *c )
{
    const LookupTable *cmos = c->calibrations[CALIBRATION_CMOS_CONTROL];

    c->calibrations[CALIBRATION_DECOMPANDER1_MEM] = &lut_decompander1;
    c->calibrations[CALIBRATION_STATIC_WB] = &lut_static_wb;

    /* The HDR data uses less of the ISP range: allow 31x ISP digital gain */
    if ( cmos->cols > OX03C10_CMOS_CONTROL_MAX_ISP_DG &&
         cmos->cols <= sizeof( ox03c10_hdr_cmos_control ) / sizeof( ox03c10_hdr_cmos_control[0] ) ) {
        memcpy( ox03c10_hdr_cmos_control, cmos->ptr, cmos->cols * sizeof( ox03c10_hdr_cmos_control[0] ) );
        ox03c10_hdr_cmos_control[OX03C10_CMOS_CONTROL_MAX_ISP_DG] = 159; /* log2(gain) * 32 */
        lut_cmos_control.cols = cmos->cols;
        c->calibrations[CALIBRATION_CMOS_CONTROL] = &lut_cmos_control;
    }
}
