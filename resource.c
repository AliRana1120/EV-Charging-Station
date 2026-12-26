#include "resource.h"

/* Section 3: ports and electricity.
 *
 * The semaphore charging_ports counts the free ports, so at most MAX_PORTS
 * vehicles can charge at the same time.
 *
 * The mutex station->lock protects the shared numbers (occupied_ports,
 * available_power, allocated_power). Lock it before calling any function in
 * this file. Without it, two threads could change the same number at the same
 * time and one change could be lost.
 */

/* Set the port and power numbers back to their starting values before a new
 * run. The semaphore needs no reset, because every vehicle gives its port back
 * before its thread ends. */
void reset_resources(ChargingStation *station)
{
    station->occupied_ports = 0;
    station->available_power = station->total_power;
    for (int i = 0; i < station->total_vehicles; i++)
        station->vehicles[i].allocated_power = 0;
}

/* Take one port. Returns 1 if a port was free and 0 if all are in use.
 * We use sem_trywait() because it never waits. The scheduler holds
 * station->lock here. If it waited for a port, no vehicle could get the lock
 * to give a port back, and the whole station would stop. */
int acquire_port(ChargingStation *station)
{
    return sem_trywait(&station->charging_ports) == 0;
}

/* Give back one port and the power of the vehicle that used it. */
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

static int count_charging_vehicles(const ChargingStation *station)
{
    int active = 0;

    for (int i = 0; i < station->total_vehicles; i++) {
        if (station->vehicles[i].status == STATUS_CHARGING)
            active++;
    }
    return active;
}

/* Share the electricity budget equally between the charging vehicles.
 * One port can give at most MAX_PORT_POWER. */
void redistribute_power(ChargingStation *station)
{
    int active = count_charging_vehicles(station);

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
        if (v->allocated_power > MAX_PORT_POWER)
            v->allocated_power = MAX_PORT_POWER;
        /* Remember the smallest share of this second (see charging.c). */
        if (v->allocated_power < v->power_this_second)
            v->power_this_second = v->allocated_power;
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
