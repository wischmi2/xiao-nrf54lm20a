#ifndef FUEL_GAUGE_H_
#define FUEL_GAUGE_H_

#include <zephyr/device.h>
#include <stdbool.h>

int fuel_gauge_init(const struct device *charger);
int fuel_gauge_update(const struct device *charger, bool vbus_connected);

#endif /* FUEL_GAUGE_H_ */
