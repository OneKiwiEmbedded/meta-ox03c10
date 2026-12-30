/*
*
* SPDX-License-Identifier: GPL-2.0
*
* Copyright (C) 2016-2022 ARM or its affiliates
*
* This program is free software; you can redistribute it and/or modify
* it under the terms of the GNU General Public License as published by
* the Free Software Foundation; version 2.
* This program is distributed in the hope that it will be useful, but
* WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
* or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License
* for more details.
* You should have received a copy of the GNU General Public License along
* with this program; if not, write to the Free Software Foundation, Inc.,
* 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
*
*/

#ifdef CONFIG_VIDEO_RZV2H_ISP_IMX415_DRV_SENSOR_CTX_DEBUG
#include <linux/slab.h>
#include <linux/debugfs.h>
#endif
#include <linux/module.h>
#include "acamera_types.h"
#include "sensor_init.h"
#include "acamera_logger.h"
#include "acamera_math.h"
#include "acamera_command_api.h"
#include "acamera_sbus_api.h"
#include "system_sensor.h"
#include "acamera_sensor_api.h"
#include "system_timer.h"
#include "IMX415_seq.h"
#include "IMX415_config.h"
#include "sensor_bus_config.h"

/*
 * OX03C10 1920x1080 30 fps, 2 lanes.
 * Linear HCG mode: RAW10, 996 Mbps/lane.
 * HDR3 mode: three captures (HCG, LCG, VS) combined by the sensor, 12-bit PWL,
 * 600 Mbps/lane. The ISP expands the PWL data (WDR_MODE_NATIVE).
 * File and function names stay IMX415 for the Renesas ISP software.
 *
 * Exposure and frame length registers count in units of 2 rows:
 * SCLK 90 MHz, HTS 4350, VTS 686 -> 20689 units/s, 30.16 fps.
 */
#define PIXEL_CLOCK 90000000
#define LANE_MBPS 996
#define LANE_MBPS_HDR 600
#define OX03C10_HTS 4350
#define OX03C10_VTS 686
#define OX03C10_INT_MIN 4
#define OX03C10_INT_MAX 670 // VTS - 12 - VS exposure

#define AGAIN_PRECISION 4         // register unit: real gain * 16
#define AGAIN_REG_MIN 16          // 1x
#define AGAIN_REG_MAX 248         // 15.5x
#define AGAIN_LOG2_MAX ( 1036569 ) // log2(15.5) << LOG2_GAIN_SHIFT (18)

// Frames between two forced writes of exposure and gain (see sensor_update)
#define REFRESH_FRAMES 30

// Camera detection before the register table is written
#define OX03C10_CHIP_ID_H 0x58
#define DETECT_TRIES 3
#define DETECT_WAIT_US 20000

#define PIXEL_AREA_1920x1080 {.horizontal = {0, 0, 0, 1920, 0, 0, 0}, .vertical = {0, 0, 0, 1080, 0, 0, 1}}

static void sensor_get_lines_per_second( void *ctx );
static void start_streaming( void *ctx );
static void stop_streaming( void *ctx );

// Linear: preset 0 = camera 0, preset 1 = camera 1 (v4l2-init.sh adds the camera
// number). HDR: preset 2 = camera 0, preset 3 = camera 1.
static sensor_mode_t supported_modes[] = {
    {
        .wdr_mode = WDR_MODE_LINEAR,
        .fps = 30 * 256,
        .resolution.width = 1920,
        .resolution.height = 1080,
        .bits = 10,
        .exposures = 1,
        .seq_table_index = 0,
        .sensor_settings = {
            .pixel_area = PIXEL_AREA_1920x1080,
            .mbps = LANE_MBPS,
        }
    },
    {
        .wdr_mode = WDR_MODE_LINEAR,
        .fps = 30 * 256,
        .resolution.width = 1920,
        .resolution.height = 1080,
        .bits = 10,
        .exposures = 1,
        .seq_table_index = 0,
        .sensor_settings = {
            .pixel_area = PIXEL_AREA_1920x1080,
            .mbps = LANE_MBPS,
        }
    },
    {
        .wdr_mode = WDR_MODE_NATIVE,
        .fps = 30 * 256,
        .resolution.width = 1920,
        .resolution.height = 1080,
        .bits = 12,
        .exposures = 1, // one combined image on the link
        .seq_table_index = 1,
        .sensor_settings = {
            .pixel_area = PIXEL_AREA_1920x1080,
            .mbps = LANE_MBPS_HDR,
        }
    },
    {
        .wdr_mode = WDR_MODE_NATIVE,
        .fps = 30 * 256,
        .resolution.width = 1920,
        .resolution.height = 1080,
        .bits = 12,
        .exposures = 1, // one combined image on the link
        .seq_table_index = 1,
        .sensor_settings = {
            .pixel_area = PIXEL_AREA_1920x1080,
            .mbps = LANE_MBPS_HDR,
        }
    },
};

typedef struct _sensor_context_t {
    uint8_t address; // Sensor address for direct write (not used currently)
    uint8_t seq_width;
    uint8_t streaming_flg;
    uint8_t present; // the sensor answered in the last sensor_set_mode()
    uint16_t again;
    uint16_t int_time;
    uint16_t last_written_again;
    uint16_t last_written_int_time;
    uint32_t frames;
    uint32_t wdr_mode;
    acamera_sbus_t sbus;
    sensor_param_t param;
} sensor_context_t;

static sensor_context_t s_ctx[FIRMWARE_CONTEXT_NUMBER];
static int ctx_counter = 0;
static uint32_t reset_state = 0;

static const acam_reg_t **p_sensor_data = seq_table;

// First pixel of the sensor image for the ISP: 0:R 1:Gr 2:Gb 3:B (OX03C10 is BGGR).
// Can be changed on the board to check a colour problem, then set the preset again.
static int ox_rggb_start = 3;
module_param( ox_rggb_start, int, 0644 );

//--------------------RESET------------------------------------------------------------
static void sensor_hw_reset_enable( void )
{
    reset_state &= ~( 1 << ( 2 * ( ctx_counter - 1 ) ) );
    system_reset_sensor( reset_state );
    system_timer_usleep( 10000 );
}

static void sensor_hw_reset_disable( void )
{
    reset_state |= 1 << ( 2 * ( ctx_counter - 1 ) );
    system_reset_sensor( reset_state );
    system_timer_usleep( 10000 );
}

static int32_t sensor_alloc_analog_gain( void *ctx, int32_t gain )
{
    sensor_context_t *p_ctx = ctx;
    uint32_t again;

    if ( gain < 0 ) gain = 0;
    if ( gain > AGAIN_LOG2_MAX ) gain = AGAIN_LOG2_MAX;

    again = acamera_math_exp2( gain, LOG2_GAIN_SHIFT, AGAIN_PRECISION );
    // The gain step is 1/16, 1/8 (from 2x), 1/4 (from 4x), 1/2 (from 8x)
    if ( again >= 128 )
        again &= ~7;
    else if ( again >= 64 )
        again &= ~3;
    else if ( again >= 32 )
        again &= ~1;
    if ( again < AGAIN_REG_MIN ) again = AGAIN_REG_MIN;
    if ( again > AGAIN_REG_MAX ) again = AGAIN_REG_MAX;

    p_ctx->again = again;

    return acamera_log2_fixed_to_fixed( again, AGAIN_PRECISION, LOG2_GAIN_SHIFT );
}

// Sensor digital gain stays at 1x, the ISP applies the digital gain
static int32_t sensor_alloc_digital_gain( void *ctx, int32_t gain )
{
    return 0;
}

static void sensor_alloc_integration_time( void *ctx, uint16_t *int_time_S, uint16_t *int_time_M, uint16_t *int_time_L )
{
    sensor_context_t *p_ctx = ctx;

    if ( *int_time_S > OX03C10_INT_MAX ) *int_time_S = OX03C10_INT_MAX;
    if ( *int_time_S < OX03C10_INT_MIN ) *int_time_S = OX03C10_INT_MIN;
    p_ctx->int_time = *int_time_S;
}

// Without a camera every register write fails and prints 6 lines, more than 6000
// lines and 27 s at boot. A connected sensor answers at once, so ask for the chip
// ID a few times and skip all writes when there is no answer.
static uint8_t sensor_detect( sensor_context_t *p_ctx )
{
    int i;

    for ( i = 0; i < DETECT_TRIES; i++ ) {
        if ( i )
            system_timer_usleep( DETECT_WAIT_US );
        if ( acamera_sbus_read_u8( &p_ctx->sbus, 0x300A ) == OX03C10_CHIP_ID_H )
            return 1;
    }
    LOG( LOG_ERR, "OX03C10: no camera at I2C address 0x36, check the cable (power off first)" );
    return 0;
}

static void sensor_update( void *ctx )
{
    sensor_context_t *p_ctx = ctx;
    acamera_sbus_ptr_t p_sbus = &p_ctx->sbus;
    uint16_t again_reg = p_ctx->again << 4;

    if ( !p_ctx->present )
        return;

    // imx415.c loads the sensor registers again at stream start, after
    // sensor_set_mode(). Write the values from time to time even when they do
    // not change, so that the sensor cannot stay with other values.
    if ( p_ctx->again == p_ctx->last_written_again &&
         p_ctx->int_time == p_ctx->last_written_int_time &&
         ++p_ctx->frames < REFRESH_FRAMES )
        return;
    p_ctx->frames = 0;

    // Group 0: exposure and gain take effect in the same frame
    acamera_sbus_write_u8( p_sbus, 0x3208, 0x00 );
    acamera_sbus_write_u8( p_sbus, 0x3501, ( uint8_t )( p_ctx->int_time >> 8 ) );
    acamera_sbus_write_u8( p_sbus, 0x3502, ( uint8_t )( p_ctx->int_time & 0xFF ) );
    acamera_sbus_write_u8( p_sbus, 0x3508, ( uint8_t )( again_reg >> 8 ) );
    acamera_sbus_write_u8( p_sbus, 0x3509, ( uint8_t )( again_reg & 0xFF ) );
    if ( p_ctx->wdr_mode == WDR_MODE_NATIVE ) {
        // HDR: same gain for the LCG and VS captures, so that the combined
        // image stays linear. HCG and LCG share the exposure time.
        acamera_sbus_write_u8( p_sbus, 0x3588, ( uint8_t )( again_reg >> 8 ) );
        acamera_sbus_write_u8( p_sbus, 0x3589, ( uint8_t )( again_reg & 0xFF ) );
        acamera_sbus_write_u8( p_sbus, 0x35C8, ( uint8_t )( again_reg >> 8 ) );
        acamera_sbus_write_u8( p_sbus, 0x35C9, ( uint8_t )( again_reg & 0xFF ) );
    }
    acamera_sbus_write_u8( p_sbus, 0x3208, 0x10 );
    acamera_sbus_write_u8( p_sbus, 0x3208, 0xA0 );

    p_ctx->last_written_again = p_ctx->again;
    p_ctx->last_written_int_time = p_ctx->int_time;
}

static uint16_t sensor_get_id( void *ctx )
{
    sensor_context_t *p_ctx = ctx;
    acamera_sbus_ptr_t p_sbus = &p_ctx->sbus;

    uint16_t sensor_id1 = acamera_sbus_read_u8( p_sbus, 0x300A );
    uint16_t sensor_id2 = acamera_sbus_read_u8( p_sbus, 0x300B );
    return ( ( sensor_id1 << 8 ) | ( sensor_id2 ) );
}

static void sensor_set_mode( void *ctx, uint8_t mode )
{
    sensor_context_t *p_ctx = ctx;
    sensor_param_t *param = &p_ctx->param;
    acamera_sbus_ptr_t p_sbus = &p_ctx->sbus;

    if ( mode >= array_num( supported_modes ) ) {
        LOG( LOG_CRIT, "invalid mode %d\n", mode );
        mode = 0;
    }
    p_ctx->present = sensor_detect( p_ctx );
    if ( p_ctx->present )
        sensor_load_sequence( p_sbus, p_ctx->seq_width, p_sensor_data, supported_modes[mode].seq_table_index );

    p_ctx->wdr_mode = supported_modes[mode].wdr_mode;
    p_ctx->last_written_again = 0;
    p_ctx->last_written_int_time = 0;

    if ( p_ctx->streaming_flg )
        start_streaming( ctx );
    else
        stop_streaming( ctx );

    param->active.width = param->modes_table[mode].resolution.width;
    param->active.height = param->modes_table[mode].resolution.height;
    param->sensor_exp_number = param->modes_table[mode].exposures;
    param->rggb_start = ox_rggb_start & 3;

    param->total.width = OX03C10_HTS;
    param->total.height = OX03C10_VTS;
    param->pixels_per_line = param->total.width;
    param->mode = mode;
    sensor_get_lines_per_second( ctx );
    param->integration_time_min = OX03C10_INT_MIN;
    param->integration_time_limit = OX03C10_INT_MAX;
    param->integration_time_max = OX03C10_INT_MAX;
    param->integration_time_long_max = OX03C10_INT_MAX;
    param->integration_time_apply_delay = 2;

    LOG( LOG_NOTICE, "RES:%dx%d\n", (int)param->active.width, (int)param->active.height );
}

static const sensor_param_t *sensor_get_parameters( void *ctx )
{
    sensor_context_t *p_ctx = ctx;
    return (const sensor_param_t *)&p_ctx->param;
}

static void sensor_disable_isp( void *ctx )
{
}

static void sensor_get_lines_per_second( void *ctx )
{
    sensor_context_t *p_ctx = ctx;
    sensor_param_t *param = &p_ctx->param;

    param->lines_per_second = PIXEL_CLOCK / OX03C10_HTS;
}

static uint32_t read_register( void *ctx, uint32_t address )
{
    system_timer_usleep( 10 );
    sensor_context_t *p_ctx = ctx;
    acamera_sbus_ptr_t p_sbus = &p_ctx->sbus;
    uint32_t val = acamera_sbus_read_u8( p_sbus, address );
    return val;
}

static void write_register( void *ctx, uint32_t address, uint32_t data )
{
    system_timer_usleep( 10 );
    sensor_context_t *p_ctx = ctx;
    acamera_sbus_ptr_t p_sbus = &p_ctx->sbus;
    if ( p_ctx->present )
        acamera_sbus_write_u8( p_sbus, address, data );
}

static void stop_streaming( void *ctx )
{
    sensor_context_t *p_ctx = ctx;
    acamera_sbus_ptr_t p_sbus = &p_ctx->sbus;
    p_ctx->streaming_flg = 0;
    if ( p_ctx->present )
        acamera_sbus_write_u8( p_sbus, 0x0100, 0x00 ); // Standby mode
}

static void start_streaming( void *ctx )
{
    sensor_context_t *p_ctx = ctx;
    acamera_sbus_ptr_t p_sbus = &p_ctx->sbus;
    p_ctx->streaming_flg = 1;
    if ( p_ctx->present )
        acamera_sbus_write_u8( p_sbus, 0x0100, 0x01 ); // Streaming mode
}

void sensor_deinit_imx415( void *ctx )
{
    if ( ctx ) {
        sensor_context_t *p_ctx = ctx;
        acamera_sbus_deinit( &p_ctx->sbus, sbus_i2c );

        if ( --ctx_counter < 0 )
            LOG( LOG_ERR, "Sensor context pointer is negative %d", ctx_counter );

        if ( ctx_counter <= 0 ) {
            reset_state = 0;
            ctx_counter = 0;
            reset_sensor_bus_counter();
        }
    }
}

//--------------------Initialization------------------------------------------------------------
void sensor_init_imx415( void **ctx, sensor_control_t *ctrl )
{
    if ( ctx_counter < FIRMWARE_CONTEXT_NUMBER ) {
        sensor_context_t *p_ctx = &s_ctx[ctx_counter];
#ifdef CONFIG_VIDEO_RZV2H_ISP_IMX415_DRV_SENSOR_CTX_DEBUG
        {
            char *dbgname = kzalloc(256, GFP_KERNEL);
            struct debugfs_blob_wrapper *desc_blob = kzalloc(sizeof(*desc_blob), GFP_KERNEL);
		    if (dbgname && desc_blob) {
        		desc_blob->data = p_ctx;
		        desc_blob->size = sizeof(*p_ctx);
                snprintf(dbgname, 256, "sensor_imx415-%d", ctx_counter);
		        debugfs_create_blob(dbgname, 0400, NULL, desc_blob);
            } else {
                printk("%s: kzalloc err\n", __func__);
            }
        }
#endif
        ctx_counter++;

        p_ctx->sbus.bus = get_next_sensor_bus_address();
        p_ctx->sbus.device = SENSOR_DEV_ADDRESS;
        p_ctx->sbus.mask = SBUS_MASK_SAMPLE_8BITS | SBUS_MASK_ADDR_16BITS | SBUS_MASK_ADDR_SWAP_BYTES | SBUS_MASK_NO_STOP;

        acamera_sbus_init( &p_ctx->sbus, sbus_i2c );

        // Initial local parameters
        p_ctx->address = SENSOR_DEV_ADDRESS;
        p_ctx->seq_width = 1;
        p_ctx->streaming_flg = 0;
        p_ctx->present = 0;
        p_ctx->again = AGAIN_REG_MIN;
        p_ctx->int_time = OX03C10_INT_MAX / 2;
        p_ctx->wdr_mode = WDR_MODE_LINEAR;

        p_ctx->param.rggb_start = ox_rggb_start & 3;
        p_ctx->param.sensor_exp_number = 1;
        p_ctx->param.again_log2_max = AGAIN_LOG2_MAX;
        p_ctx->param.dgain_log2_max = 0;
        p_ctx->param.integration_time_apply_delay = 2;
        p_ctx->param.isp_exposure_channel_delay = 0;
        p_ctx->param.modes_table = supported_modes;
        p_ctx->param.modes_num = array_num( supported_modes );
        p_ctx->param.sensor_ctx = p_ctx;
        ctrl->alloc_analog_gain = sensor_alloc_analog_gain;
        ctrl->alloc_digital_gain = sensor_alloc_digital_gain;
        ctrl->alloc_integration_time = sensor_alloc_integration_time;
        ctrl->sensor_update = sensor_update;
        ctrl->set_mode = sensor_set_mode;
        ctrl->get_id = sensor_get_id;
        ctrl->get_parameters = sensor_get_parameters;
        ctrl->disable_sensor_isp = sensor_disable_isp;
        ctrl->read_sensor_register = read_register;
        ctrl->write_sensor_register = write_register;
        ctrl->start_streaming = start_streaming;
        ctrl->stop_streaming = stop_streaming;

        // Reset sensor
        sensor_hw_reset_enable();
        sensor_hw_reset_disable();

        *ctx = p_ctx;
    } else {
        LOG( LOG_ERR, "Attempt to initialize more sensor instances than was configured. Sensor initialization failed." );
        *ctx = NULL;
    }
}
