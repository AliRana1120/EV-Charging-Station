#ifndef CHARGING_H
#define CHARGING_H

#include "common.h"

void *charge_vehicle(void *arg);
void run_simulation(ChargingStation *station, int add_emergency);

#endif