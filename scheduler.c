#include "scheduler.h"
#include "resource.h"

void init_scheduler(ChargingStation *station)
{
    station->rr_cursor = 0;
    station->service_log_count = 0;
    station->aging_enabled = 1;
}

void set_policy(ChargingStation *station, SchedulePolicy policy)
{
    station->policy = policy;
    printf("Scheduling policy set to %s.\n", policy_name(policy));
}

void enqueue_vehicle(ChargingStation *station, int index)
{
    Vehicle *v = &station->vehicles[index];

    v->status = STATUS_WAITING;
    v->allocated_power = 0;
    v->preempted = 0;
    v->quantum_left = TIME_QUANTUM;
    v->effective_priority = v->priority + (v->waiting_time / AGING_INTERVAL);
    if (v->is_emergency)
        v->effective_priority += 100;

    printf("[QUEUE] Vehicle %d entered the waiting queue (priority %d%s).\n",
           v->id, v->priority, v->is_emergency ? ", EMERGENCY" : "");
}

void requeue_vehicle(ChargingStation *station, int index)
{
    Vehicle *v = &station->vehicles[index];

    v->arrival_seq = ++station->arrival_counter;
    enqueue_vehicle(station, index);
}

void apply_aging(ChargingStation *station)
{
    if (!station->aging_enabled)
        return;

    for (int i = 0; i < station->total_vehicles; i++) {
        Vehicle *v = &station->vehicles[i];
        if (v->status != STATUS_WAITING)
            continue;

        v->waiting_time++;
        v->effective_priority = v->priority + (v->waiting_time / AGING_INTERVAL);
        if (v->is_emergency)
            v->effective_priority += 100;
    }
}

static int better_fifo(const Vehicle *a, const Vehicle *b)
{
    if (a->is_emergency != b->is_emergency)
        return a->is_emergency > b->is_emergency;
    return a->arrival_seq < b->arrival_seq;
}

static int better_priority(const Vehicle *a, const Vehicle *b)
{
    if (a->effective_priority != b->effective_priority)
        return a->effective_priority > b->effective_priority;
    if (a->is_emergency != b->is_emergency)
        return a->is_emergency > b->is_emergency;
    return a->arrival_seq < b->arrival_seq;
}

static int select_fifo(ChargingStation *station)
{
    int best = -1;

    for (int i = 0; i < station->total_vehicles; i++) {
        Vehicle *v = &station->vehicles[i];
        if (v->status != STATUS_WAITING)
            continue;
        if (best < 0 || better_fifo(v, &station->vehicles[best]))
            best = i;
    }
    return best;
}

static int select_priority(ChargingStation *station)
{
    int best = -1;

    for (int i = 0; i < station->total_vehicles; i++) {
        Vehicle *v = &station->vehicles[i];
        if (v->status != STATUS_WAITING)
            continue;
        if (best < 0 || better_priority(v, &station->vehicles[best]))
            best = i;
    }
    return best;
}

static int select_round_robin(ChargingStation *station)
{
    int emergency = -1;

    for (int i = 0; i < station->total_vehicles; i++) {
        Vehicle *v = &station->vehicles[i];
        if (v->status == STATUS_WAITING && v->is_emergency) {
            if (emergency < 0 || v->arrival_seq < station->vehicles[emergency].arrival_seq)
                emergency = i;
        }
    }
    if (emergency >= 0)
        return emergency;

    if (station->total_vehicles == 0)
        return -1;

    for (int step = 0; step < station->total_vehicles; step++) {
        int i = (station->rr_cursor + step) % station->total_vehicles;
        if (station->vehicles[i].status == STATUS_WAITING) {
            station->rr_cursor = (i + 1) % station->total_vehicles;
            return i;
        }
    }
    return -1;
}

int select_next_vehicle(ChargingStation *station)
{
    switch (station->policy) {
    case POLICY_PRIORITY:
        return select_priority(station);
    case POLICY_ROUND_ROBIN:
        return select_round_robin(station);
    case POLICY_FIFO:
    default:
        return select_fifo(station);
    }
}

static void log_service(ChargingStation *station, int vehicle_id)
{
    if (station->service_log_count < MAX_SERVICE_LOG)
        station->service_log[station->service_log_count++] = vehicle_id;
}

void schedule_vehicles(ChargingStation *station)
{
    apply_aging(station);

    if (request_emergency_preemption(station) >= 0)
        redistribute_power(station);

    while (station->occupied_ports < MAX_PORTS) {
        int next = select_next_vehicle(station);
        if (next < 0)
            break;

        if (!acquire_port(station))
            break;

        Vehicle *v = &station->vehicles[next];
        v->status = STATUS_CHARGING;
        v->quantum_left = TIME_QUANTUM;
        v->preempted = 0;
        v->service_count++;
        station->occupied_ports++;

        log_service(station, v->id);

        printf("[SCHED] %s selected vehicle %d for a charging port",
               policy_name(station->policy), v->id);
        if (station->policy == POLICY_PRIORITY)
            printf(" (effective priority %d)", v->effective_priority);
        if (station->policy == POLICY_ROUND_ROBIN)
            printf(" (quantum %ds)", TIME_QUANTUM);
        printf(".\n");

        pthread_cond_signal(&v->cond);
    }

    redistribute_power(station);
}

void print_waiting_queue(ChargingStation *station)
{
    int waiting = 0;

    printf("Waiting queue (%s):\n", policy_name(station->policy));
    for (int i = 0; i < station->total_vehicles; i++) {
        Vehicle *v = &station->vehicles[i];
        if (v->status != STATUS_WAITING)
            continue;
        waiting++;
        printf("  -> Vehicle %d | pri %d | effective %d | waited %ds%s\n",
               v->id, v->priority, v->effective_priority, v->waiting_time,
               v->is_emergency ? " | EMERGENCY" : "");
    }
    if (waiting == 0)
        printf("  (empty)\n");
}

void *scheduler_thread(void *arg)
{
    ChargingStation *station = (ChargingStation *)arg;

    while (1) {
        pthread_mutex_lock(&station->lock);

        if (station->simulation_running)
            schedule_vehicles(station);

        int done = (station->total_vehicles > 0 &&
                    station->completed_count >= station->total_vehicles);

        pthread_mutex_unlock(&station->lock);

        if (done)
            break;

        sleep(1);
    }
    return NULL;
}
