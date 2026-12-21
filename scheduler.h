#ifndef SCHEDULER_H
#define SCHEDULER_H

#include "common.h"

void init_scheduler(ChargingStation *station);
void set_policy(ChargingStation *station, SchedulePolicy policy);
void enqueue_vehicle(ChargingStation *station, int index);
void requeue_vehicle(ChargingStation *station, int index);
void apply_aging(ChargingStation *station);
int  select_next_vehicle(ChargingStation *station);
void schedule_vehicles(ChargingStation *station);
void print_waiting_queue(ChargingStation *station);
void *scheduler_thread(void *arg);

#endif
