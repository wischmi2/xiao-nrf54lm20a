#include <stdio.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/display/cfb.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/pwm.h>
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
#define CHARGER_NODE DT_NODELABEL(pmic_charger)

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
};

static const struct device *display_dev;
static uint8_t font_w;
static uint8_t font_h;
static char sd_status[24] = "SD: ?";

static const char *passfail(bool ok)
{
	return ok ? "OK" : "FAIL";
}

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
	LOG_INF("OLED ready (%ux%u font)", font_w, font_h);
	return 0;
}

static void oled_print(int row, int col, const char *text)
{
	if (!display_dev || !text) {
		return;
	}
	cfb_print(display_dev, text, col * font_w, row * font_h);
}

static void format_tte_ttf(char *buf, size_t len, float seconds)
{
	if (seconds < 0.f || seconds > (100.f * 3600.f)) {
		snprintk(buf, len, "--");
		return;
	}
	int mins = (int)(seconds / 60.f);

	if (mins >= 60) {
		snprintk(buf, len, "%dh%02d", mins / 60, mins % 60);
	} else {
		snprintk(buf, len, "%dm", mins);
	}
}

static void oled_render(const struct bringup_flags *f, const struct rtc_time *tm, bool btn,
			const struct fuel_gauge_sample *batt)
{
	char line[22];
	char tte[8];
	char ttf[8];

	if (!display_dev) {
		return;
	}

	cfb_framebuffer_clear(display_dev, false);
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
		int ma = (int)(batt->current * 1000.f);
		int tc = (int)(batt->temp_c + (batt->temp_c >= 0 ? 0.5f : -0.5f));
		bool ibat_near_zero = (ma > -5) && (ma < 5);

		snprintk(line, sizeof(line), "%d.%02dV %3d%%", mv / 1000, (mv % 1000) / 10, soc);
		oled_print(2, 0, line);

		if (batt->vbus && ibat_near_zero) {
			/* On VBUS, IBAT is often ~0 — not a dead cell */
			snprintk(line, sizeof(line), "VBUS pwr %dC", tc);
		} else if (!batt->vbus && ibat_near_zero) {
			/* No USB and no IBAT → cell likely not on XIAO BAT pads */
			snprintk(line, sizeof(line), "no IBAT %dC", tc);
		} else {
			snprintk(line, sizeof(line), "%+dmA %dC", ma, tc);
		}
		oled_print(3, 0, line);

		format_tte_ttf(tte, sizeof(tte), batt->tte_s);
		format_tte_ttf(ttf, sizeof(ttf), batt->ttf_s);
		snprintk(line, sizeof(line), "%s %s E%s F%s",
			 batt->vbus ? "USB" : "BAT", chg_mode_str(batt->chg_status), tte, ttf);
		oled_print(4, 0, line);
	} else {
		oled_print(2, 0, "Batt: ----");
		oled_print(3, 0, "use XIAO BAT");
		oled_print(4, 0, "");
	}

	oled_print(5, 0, sd_status);
	snprintk(line, sizeof(line), "O%s R%s B%s",
		 passfail(f->oled), passfail(f->rtc), passfail(f->buzzer));
	oled_print(6, 0, line);
	snprintk(line, sizeof(line), "Btn=%s", btn ? "BUZZ" : "hold");
	oled_print(7, 0, line);
	cfb_framebuffer_finalize(display_dev);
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
	bool buzz_on = false;
	int batt_div = 0;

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

	flags.sd = (sd_smoke_test() == 0);

	if (flags.oled) {
		oled_render(&flags, NULL, false, flags.batt ? &batt : NULL);
	}

	if (flags.buzzer) {
		buzzer_beep(1000, 120);
		k_msleep(80);
		buzzer_beep(1500, 120);
	}

	LOG_INF("Self-test: OLED=%d RTC=%d BUZ=%d BTN=%d SD=%d BATT=%d",
		flags.oled, flags.rtc, flags.buzzer, flags.button, flags.sd, flags.batt);

	while (1) {
		struct rtc_time tm = {0};
		bool pressed = false;

		if (flags.rtc) {
			rtc_get_time(rtc_dev, &tm);
		}
		if (flags.button) {
			pressed = gpio_pin_get_dt(&button) != 0;
		}
		/* Hold user button → continuous buzzer; release → off */
		if (flags.buzzer) {
			if (pressed && !buzz_on) {
				(void)buzzer_set(2000, true);
				buzz_on = true;
			} else if (!pressed && buzz_on) {
				(void)buzzer_set(2000, false);
				buzz_on = false;
			}
		}

		/* Fuel gauge ~1 Hz; UI refresh ~5 Hz */
		if (flags.batt && (batt_div++ % 5) == 0) {
			(void)fuel_gauge_update(charger, vbus_present(charger), &batt);
		}

		if (flags.oled) {
			oled_render(&flags, flags.rtc ? &tm : NULL, pressed,
				    flags.batt ? &batt : NULL);
		}

		k_msleep(50);
	}

	return 0;
}
