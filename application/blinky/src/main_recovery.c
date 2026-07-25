#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>

#define SLEEP_MS 200

static const struct gpio_dt_spec led_b = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);
static const struct gpio_dt_spec led_r = GPIO_DT_SPEC_GET(DT_ALIAS(led1), gpios);
static const struct gpio_dt_spec led_g = GPIO_DT_SPEC_GET(DT_ALIAS(led2), gpios);

int main(void)
{
	gpio_pin_configure_dt(&led_b, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&led_r, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&led_g, GPIO_OUTPUT_INACTIVE);

	while (1) {
		gpio_pin_set_dt(&led_b, 1);
		k_msleep(SLEEP_MS);
		gpio_pin_set_dt(&led_b, 0);
		gpio_pin_set_dt(&led_r, 1);
		k_msleep(SLEEP_MS);
		gpio_pin_set_dt(&led_r, 0);
		gpio_pin_set_dt(&led_g, 1);
		k_msleep(SLEEP_MS);
		gpio_pin_set_dt(&led_g, 0);
	}

	return 0;
}
