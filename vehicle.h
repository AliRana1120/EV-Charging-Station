#ifndef VEHICLE_H
#define VEHICLE_H

#include "common.h"

void init_station(ChargingStation *station);
void destroy_station(ChargingStation *station);
int  add_vehicle(ChargingStation *station);
int  add_vehicle_ex(ChargingStation *station, int id, int requirement,
                    int priority, int is_emergency);
int  load_sample_vehicles(ChargingStation *station);
void print_vehicle(const Vehicle *v);
void print_all_vehicles(ChargingStation *station);

const char *policy_name(SchedulePolicy policy);
const char *status_name(int status);

#endif
