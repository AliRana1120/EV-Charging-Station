#include "resource.h"

int acquire_port(ChargingStation *station)
{
    return sem_trywait(&station->charging_ports) == 0;
}

void release_port(ChargingStation *station, int index)
{
    Vehicle *v = &station->vehicles[index];

    if (v->allocated_power > 0) {
        station->available_power += v->allocated_power;
        v->allocated_power = 0;
    }
    if (station->occupied_ports > 0)
        station->occupied_ports--;

    sem_post(&station->charging_ports);
}

void redistribute_power(ChargingStation *station)
{
    int active = 0;

    for (int i = 0; i < station->total_vehicles; i++) {
        if (station->vehicles[i].status == STATUS_CHARGING)
            active++;
    }

    station->available_power = station->total_power;
    for (int i = 0; i < station->total_vehicles; i++)
        station->vehicles[i].allocated_power = 0;

    if (active == 0)
        return;

    int share = station->total_power / active;
    int leftover = station->total_power % active;

    for (int i = 0; i < station->total_vehicles; i++) {
        Vehicle *v = &station->vehicles[i];
        if (v->status != STATUS_CHARGING)
            continue;
        v->allocated_power = share + (leftover > 0 ? 1 : 0);
        if (leftover > 0)
            leftover--;
        station->available_power -= v->allocated_power;
    }
}

void allocate_resources(ChargingStation *station)
{
    redistribute_power(station);
}

int request_emergency_preemption(ChargingStation *station)
{
    int emergency_waiting = 0;

    if (station->occupied_ports < MAX_PORTS)
        return -1;

    for (int i = 0; i < station->total_vehicles; i++) {
        if (station->vehicles[i].status == STATUS_WAITING &&
            station->vehicles[i].is_emergency) {
            emergency_waiting = 1;
            break;
        }
    }
    if (!emergency_waiting)
        return -1;

    for (int i = 0; i < station->total_vehicles; i++) {
        if (station->vehicles[i].status == STATUS_CHARGING &&
            station->vehicles[i].preempted)
            return -1;
    }

    int victim = -1;
    for (int i = 0; i < station->total_vehicles; i++) {
        Vehicle *v = &station->vehicles[i];
        if (v->status != STATUS_CHARGING || v->is_emergency || v->preempted)
            continue;
        if (victim < 0 ||
            v->priority < station->vehicles[victim].priority ||
            (v->priority == station->vehicles[victim].priority &&
             v->remaining < station->vehicles[victim].remaining)) {
            victim = i;
        }
    }
    if (victim < 0)
        return -1;

    Vehicle *v = &station->vehicles[victim];
    printf("[PREEMPT] Emergency request: vehicle %d leaves its port and re-enters the waiting queue.\n",
           v->id);

    v->preempted = 1;
    pthread_cond_signal(&v->cond);
    return victim;
}
