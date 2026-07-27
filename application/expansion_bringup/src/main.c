#include <stdio.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/display/cfb.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/drivers/regulator.h>
#include <zephyr/drivers/rtc.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/drivers/sensor/npm13xx_charger.h>
#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/disk_access.h>

#if defined(CONFIG_FAT_FILESYSTEM_ELM)
#include <ff.h>
#endif

#include "fuel_gauge.h"

LOG_MODULE_REGISTER(bringup, LOG_LEVEL_INF);

#define SW1_NODE     DT_ALIAS(sw1)
#define BUZZER_NODE  DT_ALIAS(buzzer)
#define RTC_NODE     DT_ALIAS(rtc)
#define IMU_NODE     DT_ALIAS(imu0)
#define CHARGER_NODE DT_NODELABEL(pmic_charger)

#define LOOP_MS           50
#define IMU_PERIOD_MS     5000
#define IMU_LOOP_DIV      (IMU_PERIOD_MS / LOOP_MS)
#define BATT_LOOP_DIV     (1000 / LOOP_MS)
#define BTN_LONG_MS       400

enum oled_page {
	PAGE_STATUS = 0,
	PAGE_ACCEL,
	PAGE_GYRO,
	PAGE_COUNT,
};

#if !DT_NODE_HAS_STATUS(SW1_NODE, okay)
#error "sw1 alias missing — Expansion Base user button (D1)"
#endif
#if !DT_NODE_HAS_STATUS(BUZZER_NODE, okay)
#error "buzzer alias missing — Expansion Base buzzer (D3)"
#endif
#if !DT_NODE_HAS_STATUS(RTC_NODE, okay)
#error "rtc alias missing — Expansion Base PCF8563"
#endif

#define BUZZER_FREQ_HZ 1000
#define BUZZER_PERIOD_NS (NSEC_PER_SEC / BUZZER_FREQ_HZ)
#define BUZZER_PULSE_NS  (BUZZER_PERIOD_NS / 2)

#define DISK_DRIVE_NAME "SD"
#define DISK_MOUNT_PT   "/" DISK_DRIVE_NAME ":"

#define NPM13XX_CHG_STATUS_COMPLETE_MASK BIT(1)
#define NPM13XX_CHG_STATUS_TRICKLE_MASK  BIT(2)
#define NPM13XX_CHG_STATUS_CC_MASK       BIT(3)
#define NPM13XX_CHG_STATUS_CV_MASK       BIT(4)

static const struct gpio_dt_spec button = GPIO_DT_SPEC_GET(SW1_NODE, gpios);
static const struct pwm_dt_spec buzzer = PWM_DT_SPEC_GET(BUZZER_NODE);
static const struct device *rtc_dev = DEVICE_DT_GET(RTC_NODE);
static const struct device *charger = DEVICE_DT_GET(CHARGER_NODE);
static const struct device *imu_dev = DEVICE_DT_GET(IMU_NODE);

#if DT_NODE_EXISTS(DT_NODELABEL(power_en))
static const struct device *const power_en_dev = DEVICE_DT_GET(DT_NODELABEL(power_en));
#endif
#if DT_NODE_EXISTS(DT_NODELABEL(imu_vdd))
static const struct device *const imu_vdd_dev = DEVICE_DT_GET(DT_NODELABEL(imu_vdd));
#endif

#if defined(CONFIG_FAT_FILESYSTEM_ELM)
static FATFS fat_fs;
static struct fs_mount_t mp = {
	.type = FS_FATFS,
	.fs_data = &fat_fs,
	.mnt_point = DISK_MOUNT_PT,
};
#endif

struct bringup_flags {
	bool oled;
	bool rtc;
	bool buzzer;
	bool button;
	bool sd;
	bool batt;
	bool imu;
};

struct imu_sample {
	double ax, ay, az;
	double gx, gy, gz;
	bool valid;
};

static const struct device *display_dev;
static uint8_t font_w;
static uint8_t font_h;
static uint8_t oled_rows;
static uint8_t oled_cols;
static char sd_status[24] = "SD: ?";
static uint8_t ui_page = PAGE_STATUS;

static bool vbus_present(const struct device *dev)
{
	struct sensor_value val;

	if (sensor_attr_get(dev, SENSOR_CHAN_CURRENT, SENSOR_ATTR_UPPER_THRESH, &val) < 0) {
		return false;
	}

	return (val.val1 != 0) || (val.val2 != 0);
}

static const char *chg_mode_str(int32_t chg_status)
{
	if (chg_status & NPM13XX_CHG_STATUS_COMPLETE_MASK) {
		return "full";
	}
	if (chg_status & NPM13XX_CHG_STATUS_TRICKLE_MASK) {
		return "trk";
	}
	if (chg_status & NPM13XX_CHG_STATUS_CC_MASK) {
		return "CC";
	}
	if (chg_status & NPM13XX_CHG_STATUS_CV_MASK) {
		return "CV";
	}
	return "idle";
}

static int buzzer_set(uint32_t freq_hz, bool on)
{
	uint32_t period = NSEC_PER_SEC / freq_hz;
	uint32_t pulse = on ? (period / 2) : 0;

	return pwm_set_dt(&buzzer, period, pulse);
}

static int buzzer_beep(uint32_t freq_hz, int duration_ms)
{
	int ret = buzzer_set(freq_hz, true);

	if (ret) {
		return ret;
	}
	k_msleep(duration_ms);
	return buzzer_set(freq_hz, false);
}

static int oled_init(void)
{
	display_dev = DEVICE_DT_GET(DT_CHOSEN(zephyr_display));
	if (!device_is_ready(display_dev)) {
		LOG_ERR("OLED not ready");
		return -ENODEV;
	}

	if (display_set_pixel_format(display_dev, PIXEL_FORMAT_MONO10) &&
	    display_set_pixel_format(display_dev, PIXEL_FORMAT_MONO01)) {
		LOG_ERR("OLED pixel format");
		return -EINVAL;
	}

	if (cfb_framebuffer_init(display_dev)) {
		LOG_ERR("CFB init failed");
		return -EIO;
	}
	cfb_framebuffer_clear(display_dev, true);
	display_blanking_off(display_dev);

	font_w = 0;
	font_h = 0;
	for (int idx = 0; idx < 42; idx++) {
		uint8_t w, h;

		if (cfb_get_font_size(display_dev, idx, &w, &h) != 0) {
			break;
		}
		if (w == 8 && h == 8) {
			cfb_framebuffer_set_font(display_dev, idx);
			font_w = w;
			font_h = h;
			break;
		}
		if (font_w == 0 && w > 0 && h > 0) {
			cfb_framebuffer_set_font(display_dev, idx);
			font_w = w;
			font_h = h;
		}
	}
	if (font_w == 0) {
		LOG_ERR("No CFB font");
		return -ENOENT;
	}

	cfb_set_kerning(display_dev, 0);
	/* Default Zephyr CFB fonts are 10x16 / 15x24 / 20x32 — typically 4 rows on 64px OLED */
	oled_rows = (font_h > 0) ? (uint8_t)(64 / font_h) : 4;
	oled_cols = (font_w > 0) ? (uint8_t)(128 / font_w) : 12;
	if (oled_rows < 2) {
		oled_rows = 2;
	}
	LOG_INF("OLED ready (%ux%u font, %u cols x %u rows)", font_w, font_h, oled_cols,
		oled_rows);
	return 0;
}

static void oled_print(int row, int col, const char *text)
{
	if (!display_dev || !text || row < 0 || row >= oled_rows) {
		return;
	}
	cfb_print(display_dev, text, col * font_w, row * font_h);
}

static void oled_render(const struct bringup_flags *f, const struct rtc_time *tm, bool btn,
			const struct fuel_gauge_sample *batt, const struct imu_sample *imu)
{
	char line[22];

	if (!display_dev) {
		return;
	}

	cfb_framebuffer_clear(display_dev, false);

	switch (ui_page) {
	case PAGE_STATUS:
		oled_print(0, 0, "nRF54 Expand");
		if (f->rtc && tm) {
			snprintk(line, sizeof(line), "%02d:%02d:%02d",
				 tm->tm_hour, tm->tm_min, tm->tm_sec);
			oled_print(1, 0, line);
		} else {
			oled_print(1, 0, "--:--:--");
		}
		if (f->batt && batt) {
			int mv = (int)(batt->voltage * 1000.f + 0.5f);
			int soc = (int)(batt->soc + 0.5f);

			snprintk(line, sizeof(line), "%d.%02dV %3d%%",
				 mv / 1000, (mv % 1000) / 10, soc);
			oled_print(2, 0, line);
			if (oled_rows >= 4) {
				snprintk(line, sizeof(line), "%s %s",
					 batt->vbus ? "USB" : "BAT",
					 chg_mode_str(batt->chg_status));
				oled_print(3, 0, line);
			}
		} else {
			oled_print(2, 0, "Batt: ----");
			if (oled_rows >= 4) {
				oled_print(3, 0, "tap> Accel");
			}
		}
		break;

	case PAGE_ACCEL:
		oled_print(0, 0, "Accel m/s2");
		if (f->imu && imu && imu->valid) {
			snprintk(line, sizeof(line), "X%+6.2f", imu->ax);
			oled_print(1, 0, line);
			snprintk(line, sizeof(line), "Y%+6.2f", imu->ay);
			oled_print(2, 0, line);
			if (oled_rows >= 4) {
				snprintk(line, sizeof(line), "Z%+6.2f", imu->az);
				oled_print(3, 0, line);
			}
		} else {
			oled_print(1, 0, "X ----");
			oled_print(2, 0, "Y ----");
			if (oled_rows >= 4) {
				oled_print(3, 0, "Z ----");
			}
		}
		break;

	case PAGE_GYRO:
		oled_print(0, 0, "Gyro rad/s");
		if (f->imu && imu && imu->valid) {
			snprintk(line, sizeof(line), "X%+6.2f", imu->gx);
			oled_print(1, 0, line);
			snprintk(line, sizeof(line), "Y%+6.2f", imu->gy);
			oled_print(2, 0, line);
			if (oled_rows >= 4) {
				snprintk(line, sizeof(line), "Z%+6.2f", imu->gz);
				oled_print(3, 0, line);
			}
		} else {
			oled_print(1, 0, "X ----");
			oled_print(2, 0, "Y ----");
			if (oled_rows >= 4) {
				oled_print(3, 0, "Z ----");
			}
		}
		break;

	default:
		break;
	}

	ARG_UNUSED(btn);
	cfb_framebuffer_finalize(display_dev);
}

static int enable_sensor_power(void)
{
	int ret = 0;

#if DT_NODE_EXISTS(DT_NODELABEL(power_en))
	if (!device_is_ready(power_en_dev)) {
		LOG_ERR("power_en not ready");
		return -ENODEV;
	}
	ret = regulator_enable(power_en_dev);
	if (ret < 0 && ret != -EALREADY) {
		LOG_ERR("power_en enable failed: %d", ret);
		return ret;
	}
#endif

#if DT_NODE_EXISTS(DT_NODELABEL(imu_vdd))
	if (!device_is_ready(imu_vdd_dev)) {
		LOG_ERR("imu_vdd not ready");
		return -ENODEV;
	}
	ret = regulator_enable(imu_vdd_dev);
	if (ret < 0 && ret != -EALREADY) {
		LOG_ERR("imu_vdd enable failed: %d", ret);
		return ret;
	}
#endif

	k_msleep(20);
	return 0;
}

static int init_imu(void)
{
	int ret;

	if (!device_is_ready(imu_dev)) {
		LOG_ERR("IMU not ready");
		return -ENODEV;
	}

	ret = device_init(imu_dev);
	if (ret < 0 && ret != -EALREADY) {
		LOG_ERR("IMU init failed: %d", ret);
		return ret;
	}

	LOG_INF("IMU ready (sample every %d s)", IMU_PERIOD_MS / 1000);
	return 0;
}

static void read_imu(struct imu_sample *out)
{
	struct sensor_value accel[3];
	struct sensor_value gyro[3];
	int ret;

	out->valid = false;

	ret = sensor_sample_fetch(imu_dev);
	if (ret) {
		LOG_WRN("IMU fetch failed (%d)", ret);
		return;
	}

	if (sensor_channel_get(imu_dev, SENSOR_CHAN_ACCEL_XYZ, accel) ||
	    sensor_channel_get(imu_dev, SENSOR_CHAN_GYRO_XYZ, gyro)) {
		LOG_WRN("IMU channel get failed");
		return;
	}

	out->ax = sensor_value_to_double(&accel[0]);
	out->ay = sensor_value_to_double(&accel[1]);
	out->az = sensor_value_to_double(&accel[2]);
	out->gx = sensor_value_to_double(&gyro[0]);
	out->gy = sensor_value_to_double(&gyro[1]);
	out->gz = sensor_value_to_double(&gyro[2]);
	out->valid = true;

	LOG_INF("IMU a[%.2f %.2f %.2f] g[%.2f %.2f %.2f]",
		out->ax, out->ay, out->az, out->gx, out->gy, out->gz);
}

static int rtc_init_time(void)
{
	struct rtc_time tm;
	int ret;

	if (!device_is_ready(rtc_dev)) {
		LOG_ERR("RTC not ready");
		return -ENODEV;
	}

	ret = rtc_get_time(rtc_dev, &tm);
	if (ret != 0 || tm.tm_year < 120) {
		LOG_WRN("RTC unset; loading default 2026-07-26 18:00:00");
		memset(&tm, 0, sizeof(tm));
		tm.tm_year = 2026 - 1900;
		tm.tm_mon = 7 - 1;
		tm.tm_mday = 26;
		tm.tm_hour = 18;
		tm.tm_min = 0;
		tm.tm_sec = 0;
		ret = rtc_set_time(rtc_dev, &tm);
		if (ret) {
			LOG_ERR("RTC set failed (%d)", ret);
			return ret;
		}
	}

	LOG_INF("RTC ready");
	return 0;
}

static int sd_smoke_test(void)
{
	static const char *disk_pdrv = DISK_DRIVE_NAME;
	uint64_t memory_size_mb;
	uint32_t block_count;
	uint32_t block_size;
	struct fs_file_t file;
	char buf[64];
	int ret;

	ret = disk_access_init(disk_pdrv);
	if (ret) {
		snprintk(sd_status, sizeof(sd_status), "SD: no card");
		LOG_WRN("SD init failed (%d) — insert FAT card", ret);
		return ret;
	}

	ret = disk_access_ioctl(disk_pdrv, DISK_IOCTL_GET_SECTOR_COUNT, &block_count);
	if (ret) {
		snprintk(sd_status, sizeof(sd_status), "SD: ioctl fail");
		return ret;
	}
	ret = disk_access_ioctl(disk_pdrv, DISK_IOCTL_GET_SECTOR_SIZE, &block_size);
	if (ret) {
		snprintk(sd_status, sizeof(sd_status), "SD: size fail");
		return ret;
	}
	memory_size_mb = (uint64_t)block_count * block_size / (1024U * 1024U);
	LOG_INF("SD: %u blocks x %u B (~%llu MiB)", block_count, block_size,
		(unsigned long long)memory_size_mb);

#if defined(CONFIG_FAT_FILESYSTEM_ELM)
	ret = fs_mount(&mp);
	if (ret) {
		snprintk(sd_status, sizeof(sd_status), "SD: mount fail");
		LOG_WRN("SD mount failed (%d)", ret);
		return ret;
	}

	fs_file_t_init(&file);
	ret = fs_open(&file, DISK_MOUNT_PT "/bringup.txt", FS_O_CREATE | FS_O_WRITE);
	if (ret) {
		snprintk(sd_status, sizeof(sd_status), "SD: write fail");
		return ret;
	}
	fs_write(&file, "xiao-expansion ok\n", sizeof("xiao-expansion ok\n") - 1);
	fs_close(&file);

	fs_file_t_init(&file);
	ret = fs_open(&file, DISK_MOUNT_PT "/bringup.txt", FS_O_READ);
	if (ret) {
		snprintk(sd_status, sizeof(sd_status), "SD: read fail");
		return ret;
	}
	memset(buf, 0, sizeof(buf));
	fs_read(&file, buf, sizeof(buf) - 1);
	fs_close(&file);

	if (strstr(buf, "xiao-expansion ok") == NULL) {
		snprintk(sd_status, sizeof(sd_status), "SD: mismatch");
		return -EIO;
	}
#endif

	snprintk(sd_status, sizeof(sd_status), "SD: OK");
	LOG_INF("SD smoke test passed");
	return 0;
}

int main(void)
{
	struct bringup_flags flags = {0};
	struct fuel_gauge_sample batt = {0};
	struct imu_sample imu = {0};
	bool buzz_on = false;
	int batt_div = 0;
	int imu_div = 0;

	LOG_INF("XIAO nRF54LM20A Expansion Base bring-up");

	flags.oled = (oled_init() == 0);
	flags.rtc = (rtc_init_time() == 0);

	flags.button = gpio_is_ready_dt(&button) &&
		       (gpio_pin_configure_dt(&button, GPIO_INPUT) == 0);
	flags.buzzer = pwm_is_ready_dt(&buzzer);
	if (!flags.button) {
		LOG_ERR("Button (D1) not ready");
	}
	if (!flags.buzzer) {
		LOG_ERR("Buzzer (D3) PWM not ready");
	}

	if (device_is_ready(charger) && fuel_gauge_init(charger) == 0) {
		flags.batt = true;
		(void)fuel_gauge_update(charger, vbus_present(charger), &batt);
	} else {
		LOG_ERR("nPM1300 fuel gauge not ready");
	}

	if (enable_sensor_power() == 0 && init_imu() == 0) {
		flags.imu = true;
		read_imu(&imu);
	} else {
		LOG_WRN("IMU unavailable");
	}

	flags.sd = (sd_smoke_test() == 0);

	if (flags.oled) {
		oled_render(&flags, NULL, false, flags.batt ? &batt : NULL, &imu);
	}

	if (flags.buzzer) {
		buzzer_beep(1000, 120);
		k_msleep(80);
		buzzer_beep(1500, 120);
	}

	LOG_INF("Self-test: OLED=%d RTC=%d BUZ=%d BTN=%d SD=%d BATT=%d IMU=%d",
		flags.oled, flags.rtc, flags.buzzer, flags.button, flags.sd, flags.batt,
		flags.imu);
	LOG_INF("UI: short-press user button = next page (Status/Accel/Gyro); hold = buzzer");

	while (1) {
		struct rtc_time tm = {0};
		bool pressed = false;
		static bool prev_pressed;
		static int64_t press_start_ms;

		if (flags.rtc) {
			rtc_get_time(rtc_dev, &tm);
		}
		if (flags.button) {
			pressed = gpio_pin_get_dt(&button) != 0;
		}

		/* Short press → next OLED page; hold → buzzer */
		if (pressed && !prev_pressed) {
			press_start_ms = k_uptime_get();
		}
		if (pressed && flags.buzzer && !buzz_on &&
		    (k_uptime_get() - press_start_ms) >= BTN_LONG_MS) {
			(void)buzzer_set(2000, true);
			buzz_on = true;
		}
		if (!pressed && prev_pressed) {
			int64_t held = k_uptime_get() - press_start_ms;

			if (buzz_on) {
				if (flags.buzzer) {
					(void)buzzer_set(2000, false);
				}
				buzz_on = false;
			} else if (held < BTN_LONG_MS) {
				ui_page = (ui_page + 1) % PAGE_COUNT;
				LOG_INF("OLED page %u", ui_page);
			}
		}
		prev_pressed = pressed;

		/* Fuel gauge ~1 Hz */
		if (flags.batt && (batt_div++ % BATT_LOOP_DIV) == 0) {
			(void)fuel_gauge_update(charger, vbus_present(charger), &batt);
		}

		/* Accel/gyro every 5 s */
		if (flags.imu && (imu_div++ % IMU_LOOP_DIV) == 0) {
			read_imu(&imu);
		}

		if (flags.oled) {
			oled_render(&flags, flags.rtc ? &tm : NULL, pressed,
				    flags.batt ? &batt : NULL, &imu);
		}

		k_msleep(LOOP_MS);
	}

	return 0;
}
