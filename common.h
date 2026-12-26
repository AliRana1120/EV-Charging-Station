#ifndef COMMON_H
#define COMMON_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <semaphore.h>
#include <unistd.h>
#include <stdbool.h>
#include <time.h>

#define MAX_VEHICLES        15
#define MAX_PORTS           4
#define DEFAULT_POWER       100
#define MAX_PORT_POWER      25
#define MIN_TOTAL_POWER     20
#define POWER_PER_UNIT      25
#define TIME_QUANTUM        2
#define AGING_INTERVAL      2
#define EMERGENCY_PRIORITY  10
#define MAX_SERVICE_LOG     512

typedef enum {
    POLICY_FIFO = 1,
    POLICY_PRIORITY = 2,
    POLICY_ROUND_ROBIN = 3
} SchedulePolicy;

#define STATUS_IDLE       0
#define STATUS_WAITING    1
#define STATUS_CHARGING   2
#define STATUS_COMPLETED  3

typedef struct {
    int id;
    int charging_requirement;
    int remaining;
    int priority;
    int effective_priority;
    int waiting_time;
    int arrival_seq;
    int is_emergency;
    int status;
    int allocated_power;
    int power_this_second;
    int collected_power;
    int quantum_left;
    int preempted;
    int service_count;
    pthread_cond_t cond;
} Vehicle;

typedef struct {
    Vehicle vehicles[MAX_VEHICLES];

    int total_vehicles;
    int available_power;
    int total_power;
    int occupied_ports;
    int completed_count;
    int arrival_counter;
    int rr_cursor;
    int simulation_running;
    int aging_enabled;
    SchedulePolicy policy;

    int service_log[MAX_SERVICE_LOG];
    int service_log_count;

    pthread_mutex_t lock;
    sem_t charging_ports;
} ChargingStation;

const char *policy_name(SchedulePolicy policy);
const char *status_name(int status);

void init_station(ChargingStation *station);
void destroy_station(ChargingStation *station);
int  add_vehicle(ChargingStation *station);
int  add_vehicle_ex(ChargingStation *station, int id, int requirement,
                    int priority, int is_emergency);
int  load_sample_vehicles(ChargingStation *station);
void print_vehicle(const Vehicle *v);
void print_all_vehicles(ChargingStation *station);

void init_scheduler(ChargingStation *station);
void set_policy(ChargingStation *station, SchedulePolicy policy);
void enqueue_vehicle(ChargingStation *station, int index);
void requeue_vehicle(ChargingStation *station, int index);
void apply_aging(ChargingStation *station);
int  select_next_vehicle(ChargingStation *station);
void schedule_vehicles(ChargingStation *station);
void print_waiting_queue(ChargingStation *station);
void *scheduler_thread(void *arg);

void allocate_resources(ChargingStation *station);
int  acquire_port(ChargingStation *station);
void release_port(ChargingStation *station, int index);
void redistribute_power(ChargingStation *station);
int  request_emergency_preemption(ChargingStation *station);

void *charge_vehicle(void *arg);

#endif
