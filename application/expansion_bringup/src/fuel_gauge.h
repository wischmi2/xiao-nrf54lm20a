#ifndef FUEL_GAUGE_H_
#define FUEL_GAUGE_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/device.h>

struct fuel_gauge_sample {
	float voltage;   /* V */
	float current;   /* A (Zephyr sign: neg = discharge) */
	float temp_c;    /* °C */
	float soc;       /* % */
	float tte_s;     /* time-to-empty seconds, or NAN */
	float ttf_s;     /* time-to-full seconds, or NAN */
	bool vbus;       /* USB VBUS present */
	int32_t chg_status;
};

int fuel_gauge_init(const struct device *charger);
int fuel_gauge_update(const struct device *charger, bool vbus_connected,
		      struct fuel_gauge_sample *out);

#endif /* FUEL_GAUGE_H_ */
