#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/drivers/sensor/npm13xx_charger.h>
#include <zephyr/drivers/regulator.h>
#include <zephyr/audio/dmic.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/services/nus.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>
#include <string.h>

#include "fuel_gauge.h"

LOG_MODULE_REGISTER(ble_mic, LOG_LEVEL_INF);

#define IMU_NODE     DT_ALIAS(imu0)
#define DMIC_NODE    DT_ALIAS(dmic20)
#define CHARGER_NODE DT_NODELABEL(pmic_charger)

#define DEVICE_NAME     CONFIG_BT_DEVICE_NAME
#define DEVICE_NAME_LEN (sizeof(DEVICE_NAME) - 1)

#define SAMPLE_RATE_HZ   16000
#define SAMPLE_BIT_WIDTH 16
#define BYTES_PER_SAMPLE (SAMPLE_BIT_WIDTH / 8)
#define CHANNELS         1
#define RECORD_MAX_S     5
#define CHUNK_MS         100
#define CHUNK_BYTES      (BYTES_PER_SAMPLE * (SAMPLE_RATE_HZ * CHUNK_MS / 1000) * CHANNELS)
#define CHUNK_COUNT      8
#define PCM_MAX_BYTES    (SAMPLE_RATE_HZ * RECORD_MAX_S * BYTES_PER_SAMPLE * CHANNELS)
#define WAV_HDR_SIZE     44
#define READ_TIMEOUT_MS  1000
#define NUS_CHUNK        200
#define NUS_GAP_MS       20
#define BTN_DEBOUNCE_MS  250
#define IDLE_TELEMETRY_MS 2000

K_MEM_SLAB_DEFINE_STATIC(dmic_slab, CHUNK_BYTES, CHUNK_COUNT, 4);

static const struct gpio_dt_spec led_blue = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);
static const struct gpio_dt_spec led_red = GPIO_DT_SPEC_GET(DT_ALIAS(led1), gpios);
static const struct gpio_dt_spec led_green = GPIO_DT_SPEC_GET(DT_ALIAS(led2), gpios);
static const struct gpio_dt_spec button = GPIO_DT_SPEC_GET(DT_ALIAS(sw0), gpios);
static bool ble_ok;

#if DT_NODE_EXISTS(DT_NODELABEL(power_en))
static const struct device *const power_en_dev = DEVICE_DT_GET(DT_NODELABEL(power_en));
#endif
#if DT_NODE_EXISTS(DT_NODELABEL(imu_vdd))
static const struct device *const imu_vdd_dev = DEVICE_DT_GET(DT_NODELABEL(imu_vdd));
#endif

static uint8_t wav_buf[WAV_HDR_SIZE + PCM_MAX_BYTES];
static size_t pcm_len;
static atomic_t stop_record;
static atomic_t nus_ready;
static struct bt_conn *current_conn;
static struct gpio_callback button_cb;
static uint32_t last_btn_ms;
static struct k_sem btn_sem;

static const struct bt_data ad[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR)),
	BT_DATA(BT_DATA_NAME_COMPLETE, DEVICE_NAME, DEVICE_NAME_LEN),
};

static void led_set(const struct gpio_dt_spec *led, int on)
{
	if (gpio_is_ready_dt(led)) {
		gpio_pin_set_dt(led, on);
	}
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

static int init_imu(const struct device *imu)
{
	int ret;

	if (!device_is_ready(imu)) {
		LOG_ERR("IMU not ready");
		return -ENODEV;
	}

	ret = device_init(imu);
	if (ret < 0 && ret != -EALREADY) {
		LOG_ERR("IMU init failed: %d", ret);
		return ret;
	}

	return 0;
}

static void write_wav_header(uint8_t *hdr, uint32_t data_bytes)
{
	uint32_t byte_rate = SAMPLE_RATE_HZ * CHANNELS * BYTES_PER_SAMPLE;
	uint16_t block_align = CHANNELS * BYTES_PER_SAMPLE;

	memcpy(hdr + 0, "RIFF", 4);
	sys_put_le32(36 + data_bytes, hdr + 4);
	memcpy(hdr + 8, "WAVE", 4);
	memcpy(hdr + 12, "fmt ", 4);
	sys_put_le32(16, hdr + 16);
	sys_put_le16(1, hdr + 20); /* PCM */
	sys_put_le16(CHANNELS, hdr + 22);
	sys_put_le32(SAMPLE_RATE_HZ, hdr + 24);
	sys_put_le32(byte_rate, hdr + 28);
	sys_put_le16(block_align, hdr + 32);
	sys_put_le16(SAMPLE_BIT_WIDTH, hdr + 34);
	memcpy(hdr + 36, "data", 4);
	sys_put_le32(data_bytes, hdr + 40);
}

static void button_pressed(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
	uint32_t now = k_uptime_get_32();

	ARG_UNUSED(dev);
	ARG_UNUSED(cb);
	ARG_UNUSED(pins);

	if ((now - last_btn_ms) < BTN_DEBOUNCE_MS) {
		return;
	}
	last_btn_ms = now;

	atomic_set(&stop_record, 1);
	k_sem_give(&btn_sem);
}

static int start_advertising(void);

static void notif_enabled(bool enabled, void *ctx)
{
	ARG_UNUSED(ctx);
	atomic_set(&nus_ready, enabled ? 1 : 0);
	LOG_INF("NUS notifications %s", enabled ? "ON" : "OFF");
}

static void nus_received(struct bt_conn *conn, const void *data, uint16_t len, void *ctx)
{
	ARG_UNUSED(conn);
	ARG_UNUSED(data);
	ARG_UNUSED(len);
	ARG_UNUSED(ctx);
}

static struct bt_nus_cb nus_cb = {
	.notif_enabled = notif_enabled,
	.received = nus_received,
};

static void connected(struct bt_conn *conn, uint8_t err)
{
	if (err) {
		LOG_ERR("BLE connect failed: %u", err);
		(void)start_advertising();
		return;
	}

	current_conn = bt_conn_ref(conn);
	led_set(&led_blue, 1); /* solid blue while connected */
	LOG_INF("BLE connected");
}

static void adv_restart_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);
	(void)start_advertising();
}

static K_WORK_DELAYABLE_DEFINE(adv_restart_work, adv_restart_work_handler);

static void disconnected(struct bt_conn *conn, uint8_t reason)
{
	ARG_UNUSED(conn);
	LOG_INF("BLE disconnected (0x%02x)", reason);
	atomic_set(&nus_ready, 0);
	led_set(&led_blue, 0);

	if (current_conn) {
		bt_conn_unref(current_conn);
		current_conn = NULL;
	}

	/* Defer restart — don't block the BT RX thread. */
	k_work_schedule(&adv_restart_work, K_MSEC(300));
}

BT_CONN_CB_DEFINE(conn_cbs) = {
	.connected = connected,
	.disconnected = disconnected,
};

static int start_advertising(void)
{
	int err;

	if (current_conn) {
		return 0;
	}

	/* FAST_2 is slower than FAST_1; more reliable for Windows GATT discovery. */
	err = bt_le_adv_start(BT_LE_ADV_CONN_FAST_2, ad, ARRAY_SIZE(ad), NULL, 0);
	if (err == -EALREADY) {
		return 0;
	}
	if (err) {
		LOG_ERR("Advertising start failed: %d", err);
		return err;
	}

	LOG_INF("Advertising as %s", DEVICE_NAME);
	return 0;
}

static int ble_init(void)
{
	int err;

	err = bt_nus_cb_register(&nus_cb, NULL);
	if (err) {
		LOG_ERR("NUS cb register failed: %d", err);
		return err;
	}

	err = bt_enable(NULL);
	if (err) {
		LOG_ERR("bt_enable failed: %d", err);
		return err;
	}

	return start_advertising();
}

static int record_pcm(const struct device *dmic)
{
	struct pcm_stream_cfg stream = {
		.pcm_rate = SAMPLE_RATE_HZ,
		.pcm_width = SAMPLE_BIT_WIDTH,
		.block_size = CHUNK_BYTES,
		.mem_slab = &dmic_slab,
	};
	struct dmic_cfg cfg = {
		.io = {
			.min_pdm_clk_freq = 1000000,
			.max_pdm_clk_freq = 3500000,
			.min_pdm_clk_dc = 40,
			.max_pdm_clk_dc = 60,
		},
		.streams = &stream,
		.channel = {
			.req_num_streams = 1,
			.req_num_chan = 1,
		},
	};
	void *block;
	uint32_t size;
	int ret;

	pcm_len = 0;
	atomic_set(&stop_record, 0);

	ret = dmic_configure(dmic, &cfg);
	if (ret < 0) {
		LOG_ERR("dmic_configure: %d", ret);
		return ret;
	}

	ret = dmic_trigger(dmic, DMIC_TRIGGER_START);
	if (ret < 0) {
		LOG_ERR("dmic start: %d", ret);
		return ret;
	}

	/* Discard first block (startup garbage). */
	ret = dmic_read(dmic, 0, &block, &size, READ_TIMEOUT_MS);
	if (ret == 0) {
		k_mem_slab_free(&dmic_slab, block);
	}

	LOG_INF("Recording... press BOOT to stop (max %ds)", RECORD_MAX_S);

	while (pcm_len < PCM_MAX_BYTES && !atomic_get(&stop_record)) {
		size_t copy;

		ret = dmic_read(dmic, 0, &block, &size, READ_TIMEOUT_MS);
		if (ret < 0) {
			LOG_WRN("dmic_read: %d", ret);
			break;
		}

		copy = MIN(size, PCM_MAX_BYTES - pcm_len);
		memcpy(wav_buf + WAV_HDR_SIZE + pcm_len, block, copy);
		pcm_len += copy;
		k_mem_slab_free(&dmic_slab, block);
	}

	(void)dmic_trigger(dmic, DMIC_TRIGGER_STOP);

	LOG_INF("Recorded %u bytes (%.2f s)", (unsigned)pcm_len,
		(double)pcm_len / (SAMPLE_RATE_HZ * BYTES_PER_SAMPLE));

	return (pcm_len > 0) ? 0 : -ENODATA;
}

static int send_wav_over_nus(void)
{
	size_t total = WAV_HDR_SIZE + pcm_len;
	size_t offset = 0;
	int err;

	if (!atomic_get(&nus_ready)) {
		LOG_WRN("No NUS subscriber — connect PC script and enable notify");
		return -ENOTCONN;
	}

	write_wav_header(wav_buf, (uint32_t)pcm_len);
	LOG_INF("Sending WAV (%u bytes) over BLE NUS...", (unsigned)total);

	led_set(&led_green, 0);

	while (offset < total) {
		size_t chunk = MIN(NUS_CHUNK, total - offset);
		int retries = 40;

		do {
			err = bt_nus_send(current_conn, wav_buf + offset, chunk);
			if (err == 0) {
				break;
			}
			if (err != -ENOMEM && err != -EAGAIN) {
				LOG_ERR("bt_nus_send: %d", err);
				return err;
			}
			k_msleep(NUS_GAP_MS);
		} while (--retries > 0);

		if (err) {
			LOG_ERR("NUS send stalled at %u/%u", (unsigned)offset, (unsigned)total);
			return err;
		}

		offset += chunk;
		led_set(&led_blue, (offset / NUS_CHUNK) & 1);
		k_msleep(NUS_GAP_MS);
	}

	led_set(&led_blue, 0);
	LOG_INF("Transfer complete");
	return 0;
}

static void log_imu(const struct device *imu)
{
	struct sensor_value accel[3];
	struct sensor_value gyro[3];
	int ret;

	ret = sensor_sample_fetch(imu);
	if (ret < 0) {
		return;
	}

	(void)sensor_channel_get(imu, SENSOR_CHAN_ACCEL_XYZ, accel);
	(void)sensor_channel_get(imu, SENSOR_CHAN_GYRO_XYZ, gyro);

	LOG_INF("IMU a[%.2f %.2f %.2f] g[%.2f %.2f %.2f]",
		sensor_value_to_double(&accel[0]), sensor_value_to_double(&accel[1]),
		sensor_value_to_double(&accel[2]), sensor_value_to_double(&gyro[0]),
		sensor_value_to_double(&gyro[1]), sensor_value_to_double(&gyro[2]));
}

static bool vbus_present(const struct device *charger)
{
	struct sensor_value val;

	/* nPM13xx: VBUS present flag via CURRENT + UPPER_THRESH attribute. */
	if (sensor_attr_get(charger, SENSOR_CHAN_CURRENT, SENSOR_ATTR_UPPER_THRESH, &val) < 0) {
		return false;
	}

	return (val.val1 != 0) || (val.val2 != 0);
}

static int init_leds_button(void)
{
	int ret;

	if (!gpio_is_ready_dt(&led_blue) || !gpio_is_ready_dt(&led_red) ||
	    !gpio_is_ready_dt(&led_green) || !gpio_is_ready_dt(&button)) {
		LOG_ERR("LED/button GPIO not ready");
		return -ENODEV;
	}

	ret = gpio_pin_configure_dt(&led_blue, GPIO_OUTPUT_INACTIVE);
	if (ret) {
		return ret;
	}
	ret = gpio_pin_configure_dt(&led_red, GPIO_OUTPUT_INACTIVE);
	if (ret) {
		return ret;
	}
	ret = gpio_pin_configure_dt(&led_green, GPIO_OUTPUT_INACTIVE);
	if (ret) {
		return ret;
	}
	ret = gpio_pin_configure_dt(&button, GPIO_INPUT);
	if (ret) {
		return ret;
	}
	ret = gpio_pin_interrupt_configure_dt(&button, GPIO_INT_EDGE_TO_ACTIVE);
	if (ret) {
		return ret;
	}

	gpio_init_callback(&button_cb, button_pressed, BIT(button.pin));
	gpio_add_callback(button.port, &button_cb);
	return 0;
}

int main(void)
{
	const struct device *imu = DEVICE_DT_GET(IMU_NODE);
	const struct device *dmic = DEVICE_DT_GET(DMIC_NODE);
	const struct device *charger = DEVICE_DT_GET(CHARGER_NODE);
	bool have_fg = false;
	bool have_imu = false;
	int err;

	k_sem_init(&btn_sem, 0, 1);

	LOG_INF("XIAO Sense BLE mic recorder");

	err = init_leds_button();
	if (err) {
		LOG_ERR("GPIO init failed: %d", err);
		return 0;
	}

	/* Prove app is alive before BLE (BLE init can fail/hang on bring-up). */
	for (int i = 0; i < 6; i++) {
		led_set(&led_blue, 1);
		k_msleep(100);
		led_set(&led_blue, 0);
		k_msleep(100);
	}

	/* Bring up BLE early so advertising works even if sensors fail. */
	err = ble_init();
	ble_ok = (err == 0);
	if (!ble_ok) {
		LOG_ERR("BLE init failed: %d — continuing without BLE", err);
		led_set(&led_red, 1); /* solid red = BLE down */
	}

	err = enable_sensor_power();
	if (err) {
		LOG_WRN("Sensor power failed (%d); mic/IMU may be unavailable", err);
	}

	if (!device_is_ready(dmic)) {
		LOG_ERR("DMIC not ready");
	}

	if (init_imu(imu) == 0) {
		have_imu = true;
	}

	if (device_is_ready(charger) && fuel_gauge_init(charger) == 0) {
		have_fg = true;
	}

	LOG_INF("Press BOOT to record (max %ds), press again to stop", RECORD_MAX_S);
	LOG_INF("Then run scripts/ble_recorder_receiver.py on the PC");

	/* Idle heartbeat: short blue blink so we know the app is alive. */
	for (int i = 0; i < 3; i++) {
		led_set(&led_blue, 1);
		k_msleep(80);
		led_set(&led_blue, 0);
		k_msleep(80);
	}

	while (1) {
		err = k_sem_take(&btn_sem, K_MSEC(IDLE_TELEMETRY_MS));
		if (err == -EAGAIN) {
			/* While a phone/PC is connected, keep the radio quiet. */
			if (current_conn) {
				continue;
			}

			led_set(&led_blue, 1);
			k_msleep(30);
			led_set(&led_blue, 0);

			if (have_imu) {
				log_imu(imu);
			}
			if (have_fg) {
				(void)fuel_gauge_update(charger, vbus_present(charger));
			}

			if (ble_ok) {
				(void)start_advertising();
			}
			continue;
		}

		/* Swallow the stop flag from the start press. */
		atomic_set(&stop_record, 0);
		k_sem_reset(&btn_sem);

		led_set(&led_green, 1);
		led_set(&led_blue, 0);

		err = record_pcm(dmic);
		led_set(&led_green, 0);

		if (err) {
			LOG_WRN("Recording failed: %d", err);
			continue;
		}

		(void)send_wav_over_nus();
		k_sem_reset(&btn_sem);
	}

	return 0;
}
