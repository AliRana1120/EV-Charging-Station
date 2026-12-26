#ifndef RESOURCE_H
#define RESOURCE_H

#include "common.h"

void reset_resources(ChargingStation *station);
void allocate_resources(ChargingStation *station);
int  acquire_port(ChargingStation *station);
void release_port(ChargingStation *station, int index);
void redistribute_power(ChargingStation *station);
int  request_emergency_preemption(ChargingStation *station);

#endif
