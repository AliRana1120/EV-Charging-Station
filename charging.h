#ifndef CHARGING_H
#define CHARGING_H

#include "common.h"

void *charge_vehicle(void *arg);
void *make_charge_arg(ChargingStation *station, int vehicle_id);

#endif
