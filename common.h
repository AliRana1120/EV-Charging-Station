
#ifndef COMMON_H
#define COMMON_H

#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <semaphore.h>
#include <unistd.h>
#include <stdbool.h>

// Project Constants
#define MAX_VEHICLES 15
#define MAX_PORTS 4

// Vehicle Structure
typedef struct {
    int id;
    int charging_requirement;
    int priority;
    int waiting_time;
    int status;
    int allocated_power;
} Vehicle;

// Shared Station Structure
typedef struct {
    Vehicle vehicles[MAX_VEHICLES];

    int total_vehicles;
    int available_power;
    int occupied_ports;

    pthread_mutex_t lock;
    sem_t charging_ports;

} ChargingStation;

// Vehicle Management Functions
void add_vehicle(ChargingStation *station);

// Scheduling Functions
void schedule_vehicles(ChargingStation *station);

// Resource Management Functions
void allocate_resources(ChargingStation *station);

// Charging Simulation Functions
void *charge_vehicle(void *arg);

#endif
