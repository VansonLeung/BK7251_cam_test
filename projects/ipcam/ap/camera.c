#include <string.h>
#include <os/os.h>
#include <os/mem.h>
#include <components/log.h>
#include <components/system.h>
#include <components/bk_camera_ctlr.h>
#include <soc/soc.h>
#include <driver/jpeg_enc.h>
#include <driver/h264.h>
#include <driver/gpio.h>
#include "gpio_driver.h"
#include <bk_private/bk_cli.h>
#include <stdlib.h>
#include "sys_driver.h"
#include "frame_buffer.h"
#include "dvp_frame_list.h"
#include "ipcam.h"
#include "h264_low_delay.h"

static bk_camera_ctlr_handle_t camera;
static beken_mutex_t image_lock;
static uint8_t *latest;
static uint32_t latest_length, latest_sequence, frames, invalid_frames;
static int camera_error = BK_FAIL;
static image_format_t capture_format = IMAGE_MJPEG;
static frame_buffer_t *history[IPCAM_H264_HISTORY];
static uint32_t history_seq[IPCAM_H264_HISTORY], history_time[IPCAM_H264_HISTORY];
static bool history_key[IPCAM_H264_HISTORY];
static uint32_t fps_x10;
static frame_buffer_t *clip;
static unsigned clip_count, clip_target, clip_length;
static uint32_t last_key_request;

void ipcam_request_keyframe(void)
{
    uint32_t now = rtos_get_time();
    if (camera && capture_format == IMAGE_H264 && camera_error == BK_OK &&
        (!last_key_request || now-last_key_request >= 250)) {
        last_key_request = now;
        bk_camera_ioctl(camera, DVP_IOCTL_CMD_H264_IDR_RESET, NULL);
    }
}

unsigned ipcam_measured_fps_x10(void)
{
    if (!image_lock) return 0;
    rtos_lock_mutex(&image_lock);
    unsigned value = fps_x10;
    rtos_unlock_mutex(&image_lock);
    return value;
}

static frame_fps_t sensor_fps(unsigned fps)
{
    switch (fps) {
    case 10: return FPS20; /* Safe 15 MHz / PLL84 profile measures ~10 FPS. */
    case 15: return FPS30; /* Same safe clocks, shorter vertical blanking. */
    case 20: return FPS30; /* 16 MHz clock scales 30 FPS to ~20. */
    case 25: return FPS30; /* 20 MHz clock scales 30 FPS to ~25. */
    default: return FPS30;
    }
}

int __real_dvp_camera_i2c_write_uint8(uint8_t addr, uint8_t reg, uint8_t value);
int __wrap_dvp_camera_i2c_write_uint8(uint8_t addr, uint8_t reg, uint8_t value)
{
    int rc = __real_dvp_camera_i2c_write_uint8(addr, reg, value);
    if (rc != BK_OK)
        BK_LOGW("ipcam", "Sensor write failed: reg=%02x value=%02x rc=%d\n", reg, value, rc);
    return rc;
}

static int set_camera_clock(unsigned mhz)
{
    if (!(mhz == 24 || mhz == 20 || mhz == 16 || mhz == 15)) return BK_ERR_PARAM;
    unsigned divider = 480 / mhz - 1;
    if (divider > 31) return BK_ERR_PARAM;
    return sys_drv_set_auxs_cis(3, divider);
}

static void log_dvp_inputs(void)
{
    /* GPIO input-monitor bit 7 exposes the pad while its peripheral mux stays
     * active. The public GPIO getter instead returns an error for these pins
     * because their GPIO input-enable bits are off. Restore monitor bits after
     * sampling; never change mux, direction, pull-ups or output levels here.
     * Transition counts are a connectivity hint, not a frequency measurement. */
    const uint8_t pins[] = {29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39};
    volatile uint32_t *gpio = (volatile uint32_t *)SOC_AON_GPIO_REG_BASE;
    const uint32_t monitor = 1u << 7;
    uint32_t saved_monitor[sizeof(pins)];
    uint32_t highs[sizeof(pins)] = {0}, transitions[sizeof(pins)] = {0};
    bool previous[sizeof(pins)] = {0};
    for (unsigned i = 0; i < sizeof(pins); ++i) {
        saved_monitor[i] = gpio[pins[i]] & monitor;
        gpio[pins[i]] |= monitor;
    }
    for (unsigned batch = 0; batch < 32; ++batch) {
        for (unsigned sample = 0; sample < 5000; ++sample) {
            for (unsigned i = 0; i < sizeof(pins); ++i) {
                bool value = (gpio[pins[i]] & 1u) != 0;
                highs[i] += value;
                if ((batch || sample) && value != previous[i]) ++transitions[i];
                previous[i] = value;
            }
        }
        rtos_delay_milliseconds(2);
    }
    for (unsigned i = 0; i < sizeof(pins); ++i) {
        gpio[pins[i]] = (gpio[pins[i]] & ~monitor) | saved_monitor[i];
        BK_LOGI("ipcam", "DVP P%u: high=%u/160000 transitions=%u\n",
                pins[i], (unsigned)highs[i], (unsigned)transitions[i]);
    }
}

static void log_sensor_registers(void)
{
    /* Page zero contains the chip ID, output format and crop dimensions. */
    dvp_sensor_reg_val_t page = {.reg = 0xfe, .val = 0};
    bk_camera_ioctl(camera, DVP_IOCTL_CMD_SENSOR_WRITE_REGISTER, &page);
    const uint8_t registers[] = {0xf0, 0xf1, 0xf8, 0x84, 0x86, 0x90,
                               0x95, 0x96, 0x97, 0x98, 0xf2};
    for (unsigned i = 0; i < sizeof(registers); ++i) {
        dvp_sensor_reg_val_t value = {.reg = registers[i], .val = 0};
        int rc = bk_camera_ioctl(camera, DVP_IOCTL_CMD_SENSOR_READ_REGISTER, &value);
        BK_LOGI("ipcam", "Sensor reg %02x=%02x rc=%d\n",
                registers[i], (unsigned)value.val, rc);
    }
}

static void camera_diagnostic_command(char *out, int out_size, int argc, char **argv)
{
    (void)out;
    (void)out_size;
    if (!camera || camera_error != BK_OK) return;
    if (argc == 2) {
        char *end;
        unsigned long sync = strtoul(argv[1], &end, 16);
        if (!*argv[1] || *end || sync > 0xff) return;
        dvp_sensor_reg_val_t page = {.reg = 0xfe, .val = 0};
        dvp_sensor_reg_val_t value = {.reg = 0x86, .val = sync};
        bk_camera_ioctl(camera, DVP_IOCTL_CMD_SENSOR_WRITE_REGISTER, &page);
        bk_camera_ioctl(camera, DVP_IOCTL_CMD_SENSOR_WRITE_REGISTER, &value);
    }
    log_sensor_registers();
    volatile uint32_t *yuv = (volatile uint32_t *)SOC_YUV_BUF_REG_BASE;
    volatile uint32_t *jpeg = (volatile uint32_t *)SOC_JPEG_REG_BASE;
    BK_LOGI("ipcam", "HW yuv_ctrl=%08x pixel=%08x int=%08x jpeg_count=%u y_count=%08x line=%u\n",
            (unsigned)yuv[4], (unsigned)yuv[5], (unsigned)yuv[10],
            (unsigned)jpeg[7], (unsigned)jpeg[9], (unsigned)jpeg[10]);
    BK_LOGI("ipcam", "Mode: %s target=%u fps_x10=%u\n", ipcam_codec_name(), ipcam_config()->fps, ipcam_measured_fps_x10());
    BK_LOGI("ipcam", "Capture totals: frames=%u invalid=%u\n",
            (unsigned)frames, (unsigned)invalid_frames);
    ipcam_rtp_status_t rtp;
    ipcam_rtp_status(&rtp);
    BK_LOGI("ipcam", "RTP: active=%u frames=%u packets=%u octets=%u dropped=%u age_ms=%u max_age_ms=%u\n",
            rtp.active, rtp.frames, rtp.packets, rtp.octets, rtp.dropped, rtp.last_age_ms, rtp.max_age_ms);
    BK_LOGI("ipcam", "RTP send errors=%u deadline_drops=%u last_errno=%d\n",
            rtp.send_errors, rtp.age_drops, rtp.last_send_errno);
    BK_LOGI("ipcam", "RTP retries=%u recovered_packets=%u\n", rtp.send_retries, rtp.recovered_packets);
}

static void camera_dump_command(char *out, int out_size, int argc, char **argv)
{
    (void)out; (void)out_size; (void)argc; (void)argv;
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint8_t *copy = psram_malloc(IPCAM_FRAME_CAPACITY);
    uint32_t length = 0, sequence = 0;
    if (!copy) return;
    if (!ipcam_copy_frame(copy, &length, &sequence)) {
        psram_free(copy);
        BK_LOGW("ipcam", "JPEG dump: no frame\n");
        return;
    }
    BK_LOGI("ipcam", "JBEGIN %u %u\n", (unsigned)sequence, (unsigned)length);
    for (uint32_t offset = 0; offset < length; offset += 48) {
        unsigned n = length-offset < 48 ? length-offset : 48;
        char encoded[65];
        unsigned k = 0;
        for (unsigned j = 0; j < n; j += 3) {
            uint32_t v = (uint32_t)copy[offset+j] << 16;
            if (j+1 < n) v |= (uint32_t)copy[offset+j+1] << 8;
            if (j+2 < n) v |= copy[offset+j+2];
            encoded[k++] = alphabet[(v >> 18) & 63];
            encoded[k++] = alphabet[(v >> 12) & 63];
            encoded[k++] = j+1 < n ? alphabet[(v >> 6) & 63] : '=';
            encoded[k++] = j+2 < n ? alphabet[v & 63] : '=';
        }
        encoded[k] = 0;
        BK_LOGI("ipcam", "J64 %u %s\n", (unsigned)offset, encoded);
        rtos_delay_milliseconds(12); /* Keep the USB serial log queue bounded. */
    }
    BK_LOGI("ipcam", "JEND %u\n", (unsigned)length);
    psram_free(copy);
}

static void camera_clock_command(char *out, int out_size, int argc, char **argv)
{
    (void)out; (void)out_size;
    if (!camera || camera_error != BK_OK || argc != 2) return;
    char *end;
    unsigned long mhz = strtoul(argv[1], &end, 10);
    if (*end || !(mhz == 24 || mhz == 20 || mhz == 16 || mhz == 15)) return;
    /* The legacy JPEG helper requests CLK_AUXS on P27. BK7258 uses
     * CLK_AUXS_CIS there, already selected by bk_dvp_open(). Change only
     * the CIS divider through the SDK's shared SYS driver. */
    int rc = set_camera_clock(mhz);
    BK_LOGI("ipcam", "Camera master clock: %u MHz rc=%d (reset restores %u MHz)\n",
            (unsigned)mhz, rc, ipcam_config()->mclk);
}

static void camera_sensor_command(char *out, int out_size, int argc, char **argv)
{
    (void)out; (void)out_size;
    if (!camera || camera_error != BK_OK || argc < 2 || argc > 3) return;
    char *end;
    unsigned long reg = strtoul(argv[1], &end, 16);
    if (!*argv[1] || *end || reg > 255) return;
    dvp_sensor_reg_val_t page = {.reg = 0xfe, .val = 0};
    bk_camera_ioctl(camera, DVP_IOCTL_CMD_SENSOR_WRITE_REGISTER, &page);
    dvp_sensor_reg_val_t value = {.reg = reg, .val = 0};
    if (argc == 3) {
        unsigned long data = strtoul(argv[2], &end, 16);
        if (!*argv[2] || *end || data > 255) return;
        /* Limit writes to reversible timing, pad drive, format and test pattern. */
        if (!(reg == 0x24 || reg == 0x84 || reg == 0x86 || reg == 0x8c || reg == 0xf8)) return;
        value.val = data;
        bk_camera_ioctl(camera, DVP_IOCTL_CMD_SENSOR_WRITE_REGISTER, &value);
    }
    bk_camera_ioctl(camera, DVP_IOCTL_CMD_SENSOR_READ_REGISTER, &value);
    BK_LOGI("ipcam", "Sensor P0 %02x=%02x\n", (unsigned)reg, (unsigned)value.val);
}

static void camera_pins_command(char *out, int out_size, int argc, char **argv)
{
    (void)out; (void)out_size; (void)argc; (void)argv;
    if (camera && camera_error == BK_OK) log_dvp_inputs();
}

static void camera_engine_command(char *out, int out_size, int argc, char **argv)
{
    (void)out; (void)out_size;
    if (argc != 2) return;
    char *end;
    unsigned mhz = strtoul(argv[1], &end, 10);
    if (*end || (mhz != 120 && mhz != 240 && mhz != 480)) return;
    sys_drv_set_jpeg_clk_sel(1);
    int rc = sys_drv_set_clk_div_mode1_clkdiv_jpeg(480/mhz-1);
    BK_LOGI("ipcam", "Capture engine clock %u MHz rc=%d\n", mhz, rc);
}

static void camera_config_command(char *out, int out_size, int argc, char **argv)
{
    (void)out; (void)out_size;
    if (argc != 3 && argc != 6) return;
    if (strcmp(argv[1], "mjpeg") && strcmp(argv[1], "h264")) return;
    char *end;
    unsigned fps = strtoul(argv[2], &end, 10);
    if (!*argv[2] || *end) return;
    ipcam_config_t c = ipcam_config_preset(!strcmp(argv[1], "h264"), fps);
    if (argc == 6) {
        c.mclk = strtoul(argv[3], &end, 10); if (!*argv[3] || *end) return;
        c.pll = strtoul(argv[4], &end, 16); if (!*argv[4] || *end) return;
        c.sync = strtoul(argv[5], &end, 16); if (!*argv[5] || *end) return;
    }
    int rc = ipcam_config_save(&c);
    if (rc == BK_OK) rc = ipcam_schedule_reboot();
    BK_LOGI("ipcam", "Configuration %s target=%u mclk=%u pll=%02x sync=%02x rc=%d; reboot if OK\n",
            argv[1], fps, c.mclk, c.pll, c.sync, rc);
}

static void camera_clip_command(char *out, int out_size, int argc, char **argv)
{
    (void)out; (void)out_size;
    if (camera_error != BK_OK || capture_format != IMAGE_H264 || argc != 2) {
        BK_LOGW("ipcam", "VERROR not-h264\n"); return;
    }
    char *end;
    unsigned count = strtoul(argv[1], &end, 10);
    if (!*argv[1] || *end || count < 2 || count > 100) return;
    frame_buffer_t *buffer = frame_buffer_encode_malloc(256*1024);
    if (!buffer) { BK_LOGW("ipcam", "VERROR no-memory\n"); return; }
    rtos_lock_mutex(&image_lock);
    clip_count = clip_length = 0;
    clip_target = count;
    clip = buffer;
    rtos_unlock_mutex(&image_lock);
    ipcam_request_keyframe();
    for (unsigned i = 0; i < 200; ++i) {
        rtos_delay_milliseconds(50);
        rtos_lock_mutex(&image_lock);
        bool done = clip_count >= count || clip_length+IPCAM_H264_CAPACITY > buffer->size;
        rtos_unlock_mutex(&image_lock);
        if (done) break;
    }
    rtos_lock_mutex(&image_lock);
    clip = NULL;
    unsigned length = clip_length, captured = clip_count;
    rtos_unlock_mutex(&image_lock);
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    BK_LOGI("ipcam", "VBEGIN %u %u\n", captured, length);
    for (unsigned offset = 0; offset < length; offset += 48) {
        unsigned n = length-offset < 48 ? length-offset : 48, k = 0;
        char encoded[65];
        for (unsigned j = 0; j < n; j += 3) {
            uint32_t v = (uint32_t)buffer->frame[offset+j] << 16;
            if (j+1 < n) v |= (uint32_t)buffer->frame[offset+j+1] << 8;
            if (j+2 < n) v |= buffer->frame[offset+j+2];
            encoded[k++] = alphabet[(v >> 18) & 63];
            encoded[k++] = alphabet[(v >> 12) & 63];
            encoded[k++] = j+1 < n ? alphabet[(v >> 6) & 63] : '=';
            encoded[k++] = j+2 < n ? alphabet[v & 63] : '=';
        }
        encoded[k] = 0;
        BK_LOGI("ipcam", "V64 %u %s\n", offset, encoded);
        rtos_delay_milliseconds(12);
    }
    BK_LOGI("ipcam", "VEND %u\n", length);
    frame_buffer_encode_free(buffer);
}

static const struct cli_command camera_commands[] = {
    {"cam_rtp_test", "Receive four H.264 frames through local RTSP/RTP, export Q64 over USB", ipcam_rtp_probe_command},
    {"cam_engine", "cam_engine 120|240|480; temporary shared video clock", camera_engine_command},
    {"cam_config", "cam_config mjpeg|h264 10|15|20|25|30 [mclk pll-hex sync-hex]; save and reboot", camera_config_command},
    {"cam_clip", "cam_clip frame-count; record a bounded H264 clip and export over USB", camera_clip_command},
    {"cam_diag", "cam_diag [sync-register-hex]; USB diagnostics, reset restores defaults",
     camera_diagnostic_command},
    {"cam_dump", "Export the latest JPEG over USB serial for image validation", camera_dump_command},
    {"cam_clock", "cam_clock 24|20|16|15; temporary master-clock test", camera_clock_command},
    {"cam_reg", "cam_reg reg-hex [value-hex]; page-zero sensor diagnostics", camera_sensor_command},
    {"cam_pins", "Sample existing DVP input pads without changing mux or direction", camera_pins_command},
};

static frame_buffer_t *allocate_frame(image_format_t format, uint32_t size)
{
    return dvp_frame_queue_malloc(format, size);
}

static void complete_frame(image_format_t format, frame_buffer_t *frame, int result)
{
    if (!frame) return;
    if (result == AVDK_ERR_OK) dvp_frame_queue_complete(format, frame);
    else dvp_frame_queue_free(format, frame);
}

static const bk_dvp_callback_t callbacks = {
    .malloc = allocate_frame,
    .complete = complete_frame,
};

/* Annex-B access units from the hardware encoder. */
static bool h264_access_unit(const uint8_t *data, unsigned length, bool *key)
{
    bool slice = false;
    *key = false;
    for (unsigned i = 0; i+4 < length; ++i) {
        unsigned start = 0;
        if (data[i] == 0 && data[i+1] == 0) {
            if (data[i+2] == 1) start = i+3;
            else if (data[i+2] == 0 && data[i+3] == 1) start = i+4;
        }
        if (start) {
            unsigned type = data[start] & 31;
            if (type == 1 || type == 5) slice = true;
            if (type == 5) *key = true;
        }
    }
    return slice;
}

static void capture_task(void *arg)
{
    (void)arg;
    uint32_t measured_at = rtos_get_time(), measured_count = 0;
    uint32_t driver_sequence = 0;
    bool waiting_key = true;
    for (;;) {
        frame_buffer_t *frame = dvp_frame_queue_get_frame(capture_format, 1000);
        if (!frame) {
            rtos_lock_mutex(&image_lock);
            fps_x10 = 0;
            rtos_unlock_mutex(&image_lock);
            continue;
        }
        uint32_t n = frame->length;
        bool valid = n <= frame->size, key = false;
        if (capture_format == IMAGE_MJPEG) {
            if (valid && n <= IPCAM_FRAME_CAPACITY) {
                while (n >= 2 && !(frame->frame[n-2] == 0xff && frame->frame[n-1] == 0xd9)) --n;
            } else n = 0;
            valid = n >= 4 && frame->frame[0] == 0xff && frame->frame[1] == 0xd8;
        } else {
            valid = valid && n <= IPCAM_H264_CAPACITY && h264_access_unit(frame->frame, n, &key);
            if (valid && ipcam_h264_low_delay(frame->frame, &n,
                    frame->size < IPCAM_H264_CAPACITY ? frame->size : IPCAM_H264_CAPACITY) < 0) {
                static unsigned sps_errors;
                if (!sps_errors++) BK_LOGE("ipcam", "Unsupported H264 SPS; refusing incorrect reorder limits\n");
                valid = false;
            }
            if (driver_sequence && frame->sequence != driver_sequence+1) waiting_key = true;
            driver_sequence = frame->sequence;
            if (!valid) waiting_key = true;
            else if (key) waiting_key = false;
            if (!valid) waiting_key = true;
            if (waiting_key) valid = false;
        }
        uint32_t now = rtos_get_time();
        rtos_lock_mutex(&image_lock);
        if (valid) {
            uint32_t sequence = ++frames;
            if (capture_format == IMAGE_MJPEG) {
                memcpy(latest, frame->frame, n);
                latest_length = n;
                latest_sequence = sequence;
            } else {
                unsigned slot = sequence % IPCAM_H264_HISTORY;
                memcpy(history[slot]->frame, frame->frame, n);
                history[slot]->length = n;
                history_seq[slot] = sequence;
                history_time[slot] = now;
                history_key[slot] = key;
                if (clip && clip_count < clip_target && (clip_count || key) &&
                    clip_length+n <= clip->size) {
                    memcpy(clip->frame+clip_length, frame->frame, n);
                    clip_length += n;
                    ++clip_count;
                }
            }
        } else ++invalid_frames;
        if (now-measured_at >= 2000) {
            fps_x10 = (frames-measured_count)*10000u/(now-measured_at);
            measured_count = frames;
            measured_at = now;
        }
        uint32_t sequence = frames;
        rtos_unlock_mutex(&image_lock);
        if (valid && (sequence == 1 || sequence % 200 == 0))
            BK_LOGI("ipcam", "Captured %s: seq=%u bytes=%u size=%ux%u fps_x10=%u\n",
                    capture_format == IMAGE_MJPEG ? "JPEG" : "H264", (unsigned)sequence,
                    (unsigned)n, (unsigned)frame->width, (unsigned)frame->height, (unsigned)fps_x10);
        /* The SDK's resolution-error recovery reinitializes the encoder and
         * restores its default VUI rate. Refresh it after recovery so the next
         * IDR advertises the selected rate, including USB/raw-stream clips. */
        if (valid && capture_format == IMAGE_H264)
            bk_h264_updata_encode_fps(ipcam_config()->fps);
        if (!valid && capture_format == IMAGE_H264) ipcam_request_keyframe();
        dvp_frame_queue_free(capture_format, frame);
    }
}

int ipcam_camera_start(void)
{
    cli_register_commands(camera_commands, sizeof(camera_commands)/sizeof(camera_commands[0]));
    int rc = rtos_init_mutex(&image_lock);
    if (rc != BK_OK) return camera_error = rc;
    const ipcam_config_t *options = ipcam_config();
    capture_format = options->codec ? IMAGE_H264 : IMAGE_MJPEG;
    if (!options->codec) {
        latest = psram_malloc(IPCAM_FRAME_CAPACITY);
        if (!latest) return camera_error = BK_FAIL;
    }
    rc = dvp_frame_queue_init(capture_format);
    if (rc != BK_OK) return camera_error = rc;
    bk_dvp_ctlr_config_t cfg = {
        .config = BK_DVP_864X480_30FPS_MJPEG_CONFIG(),
        .cbs = &callbacks,
    };
    cfg.config.width = IPCAM_WIDTH;
    cfg.config.height = IPCAM_HEIGHT;
    cfg.config.img_format = capture_format;
    cfg.config.fps = sensor_fps(options->fps); /* Enum is a bit flag. */
    /* Keep the sensor and capture engine on the same clock throughout boot. */
    cfg.config.clk_source = options->mclk == 24 ? MCLK_24M :
        options->mclk == 20 ? MCLK_20M : options->mclk == 16 ? MCLK_16M : MCLK_15M;
    cfg.config.i2c_config.id = 2; /* SDK simulated I2C; pins also set in Kconfig. */
    cfg.config.i2c_config.sda_pin = IPCAM_SDA_PIN;
    cfg.config.i2c_config.scl_pin = IPCAM_SCL_PIN;
    cfg.config.reset_pin = IPCAM_RESET_PIN;
    cfg.config.pwdn_pin = IPCAM_PWDN_PIN;
    /* The driver otherwise prints on every resolution-error interrupt. */
    bk_disable_mod_printf("yuv_buf", 1);
    /* External sensor rails stay powered across MCU resets. The SDK's own
     * RESETB toggle has no delay between low and high; provide a real pulse. */
    gpio_dev_unmap(IPCAM_RESET_PIN);
    bk_gpio_enable_output(IPCAM_RESET_PIN);
    bk_gpio_set_output_low(IPCAM_RESET_PIN);
    rtos_delay_milliseconds(10);
    bk_gpio_set_output_high(IPCAM_RESET_PIN);
    rtos_delay_milliseconds(20);
    if (options->fps >= 20) {
        sys_drv_set_jpeg_clk_sel(1);
        sys_drv_set_clk_div_mode1_clkdiv_jpeg(1);
    }
    rc = bk_camera_dvp_ctlr_new(&camera, &cfg);
    if (rc == AVDK_ERR_OK) rc = bk_camera_open(camera);
    if (rc != AVDK_ERR_OK) {
        if (camera) { bk_camera_delete(camera); camera = NULL; }
        return camera_error = rc;
    }
    /* bk_camera_open initializes the media encode heap. Allocate history only
     * after that initialization; allocation before open asserts in the SDK. */
    if (options->codec) {
        for (unsigned i = 0; i < IPCAM_H264_HISTORY; ++i) {
            history[i] = frame_buffer_encode_malloc(IPCAM_H264_CAPACITY);
            if (!history[i]) {
                bk_camera_close(camera);
                bk_camera_delete(camera);
                camera = NULL;
                return camera_error = BK_FAIL;
            }
        }
    }
    /* Let the vendor initialization settle, then lower the sensor's internal
     * clock as well. The FPS20 table writes F8=85; F8=84 recovered a stalled
     * stream immediately on the connected Dupont wiring, at about 10 FPS. */
    rtos_delay_milliseconds(2200);
    rc = set_camera_clock(options->mclk);
    /* JPEG/YUV and H.264 share the video clock source. Use the same 240 MHz
     * setting as the SDK H.264 driver, rather than the reset default. */
    if (options->fps >= 20) {
        sys_drv_set_jpeg_clk_sel(1);
        sys_drv_set_clk_div_mode1_clkdiv_jpeg(1);
    }
    dvp_sensor_reg_val_t page = {.reg = 0xfe, .val = 0};
    dvp_sensor_reg_val_t pll = {.reg = 0xf8, .val = options->pll};
    if (rc == BK_OK) rc = bk_camera_ioctl(camera, DVP_IOCTL_CMD_SENSOR_WRITE_REGISTER, &page);
    if (rc == BK_OK) rc = bk_camera_ioctl(camera, DVP_IOCTL_CMD_SENSOR_WRITE_REGISTER, &pll);
    rtos_delay_milliseconds(20);
    pll.val = 0;
    if (rc == BK_OK) rc = bk_camera_ioctl(camera, DVP_IOCTL_CMD_SENSOR_READ_REGISTER, &pll);
    if (rc == BK_OK && pll.val != options->pll) rc = BK_FAIL;
    if (rc != BK_OK) {
        bk_camera_close(camera);
        bk_camera_delete(camera);
        camera = NULL;
        return camera_error = rc;
    }
    dvp_sensor_reg_val_t sync = {.reg = 0x86, .val = options->sync};
    bk_camera_ioctl(camera, DVP_IOCTL_CMD_SENSOR_WRITE_REGISTER, &sync);
    if (options->codec) bk_h264_updata_encode_fps(options->fps);
    log_sensor_registers();
    beken_thread_t thread = NULL;
    rc = rtos_create_thread(&thread, 5, "capture", capture_task, 4096, NULL);
    if (rc != BK_OK) {
        bk_camera_close(camera);
        bk_camera_delete(camera);
        camera = NULL;
    }
    camera_error = rc;
    BK_LOGI("ipcam", "Camera open result: %d (%s %dx%d target=%u FPS MCLK=%u MHz PLL=%02x sync=%02x)\n",
            rc, ipcam_codec_name(), IPCAM_WIDTH, IPCAM_HEIGHT, options->fps, options->mclk, options->pll, options->sync);
    return rc;
}

bool ipcam_copy_frame(uint8_t *dst, uint32_t *length, uint32_t *sequence)
{
    if (!image_lock || !latest) return false;
    rtos_lock_mutex(&image_lock);
    bool fresh = latest_length > 0 && latest_sequence != *sequence;
    if (fresh) {
        memcpy(dst, latest, latest_length);
        *length = latest_length;
        *sequence = latest_sequence;
    }
    rtos_unlock_mutex(&image_lock);
    return fresh;
}

void ipcam_camera_status(uint32_t *count, uint32_t *invalid, int *error)
{
    if (image_lock) rtos_lock_mutex(&image_lock);
    *count = frames;
    *invalid = invalid_frames;
    *error = camera_error;
    if (image_lock) rtos_unlock_mutex(&image_lock);
}

bool ipcam_copy_h264(uint8_t *dst, uint32_t *length, uint32_t *sequence,
                     uint32_t *timestamp, bool *keyframe)
{
    if (!image_lock || capture_format != IMAGE_H264) return false;
    rtos_lock_mutex(&image_lock);
    uint32_t next = *sequence+1;
    uint32_t now = rtos_get_time();
    /* A late viewer must start at a recent IDR, never replay old prediction
     * frames to catch up. Capacity alone does not create a playback delay. */
    bool resync = !*sequence || (next <= frames &&
        (frames-next >= IPCAM_H264_HISTORY || now-history_time[next % IPCAM_H264_HISTORY] > IPCAM_LIVE_MAX_AGE_MS));
    if (resync) {
        next = frames;
        unsigned remaining = frames < IPCAM_H264_HISTORY ? frames : IPCAM_H264_HISTORY;
        while (remaining && !(history_seq[next % IPCAM_H264_HISTORY] == next &&
            history_key[next % IPCAM_H264_HISTORY] &&
            now-history_time[next % IPCAM_H264_HISTORY] <= IPCAM_LIVE_MAX_AGE_MS)) {
            --next; --remaining;
        }
        if (!remaining) next = frames+1;
    }
    unsigned slot = next % IPCAM_H264_HISTORY;
    bool found = next <= frames && history_seq[slot] == next;
    if (found) {
        *length = history[slot]->length;
        memcpy(dst, history[slot]->frame, *length);
        *sequence = next;
        *timestamp = history_time[slot];
        *keyframe = history_key[slot];
    }
    rtos_unlock_mutex(&image_lock);
    if (resync && !found) ipcam_request_keyframe();
    return found;
}
