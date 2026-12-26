#include "charging.h"
#include "vehicle.h"
#include "resource.h"
#include "scheduler.h"

typedef struct {
    ChargingStation *station;
    int vehicle_id;
} ChargeArg;

static int vehicle_index_by_id_locked(ChargingStation *station, int id)
{
    for (int i = 0; i < station->total_vehicles; i++) {
        if (station->vehicles[i].id == id)
            return i;
    }
    return -1;
}

void *charge_vehicle(void *arg)
{
    ChargeArg *charge_arg = (ChargeArg *)arg;
    ChargingStation *station = charge_arg->station;
    int vehicle_id = charge_arg->vehicle_id;
    free(charge_arg);

    int index;

    pthread_mutex_lock(&station->lock);
    index = vehicle_index_by_id_locked(station, vehicle_id);
    if (index < 0) {
        pthread_mutex_unlock(&station->lock);
        return NULL;
    }
    enqueue_vehicle(station, index);
    pthread_mutex_unlock(&station->lock);

    while (1) {
        pthread_mutex_lock(&station->lock);
        Vehicle *v = &station->vehicles[index];

        while (v->status == STATUS_WAITING)
            pthread_cond_wait(&v->cond, &station->lock);

        if (v->status == STATUS_COMPLETED) {
            pthread_mutex_unlock(&station->lock);
            break;
        }

        pthread_mutex_unlock(&station->lock);

        while (1) {
            sleep(1);

            pthread_mutex_lock(&station->lock);
            v = &station->vehicles[index];

            if (v->preempted) {
                release_port(station, index);
                requeue_vehicle(station, index);
                redistribute_power(station);
                pthread_mutex_unlock(&station->lock);
                break;
            }

            if (v->status != STATUS_CHARGING) {
                pthread_mutex_unlock(&station->lock);
                break;
            }

            if (v->remaining > 0)
                v->remaining -= 1;

            printf("[CHARGE] Vehicle %d charged 1 unit | remaining %d | power %d\n",
                   v->id, v->remaining, v->allocated_power);

            if (v->remaining <= 0) {
                v->remaining = 0;
                v->status = STATUS_COMPLETED;
                release_port(station, index);
                station->completed_count++;
                printf("[DONE] Vehicle %d finished charging.\n", v->id);
                redistribute_power(station);
                pthread_mutex_unlock(&station->lock);
                return NULL;
            }

            if (station->policy == POLICY_ROUND_ROBIN) {
                v->quantum_left--;
                if (v->quantum_left <= 0) {
                    printf("[RR] Vehicle %d used its quantum and returned to the waiting queue.\n",
                           v->id);
                    release_port(station, index);
                    requeue_vehicle(station, index);
                    redistribute_power(station);
                    pthread_mutex_unlock(&station->lock);
                    break;
                }
            }

            pthread_mutex_unlock(&station->lock);
        }
    }

    return NULL;
}

void *make_charge_arg(ChargingStation *station, int vehicle_id)
{
    ChargeArg *arg = malloc(sizeof(*arg));
    if (!arg)
        return NULL;
    arg->station = station;
    arg->vehicle_id = vehicle_id;
    return arg;
}

/* ---------- Step 1: create the vehicle threads and wait for them ---------- */

#define EMERGENCY_DELAY        3
#define EMERGENCY_ID           99
#define EMERGENCY_REQUIREMENT  4

/* vehicle_threads[i] is the thread of station->vehicles[i]. */
static pthread_t vehicle_threads[MAX_VEHICLES];

/* Put every vehicle back to its starting values before a new run. */
static void prepare_simulation(ChargingStation *station)
{
    pthread_mutex_lock(&station->lock);

    station->completed_count = 0;
    station->occupied_ports = 0;
    station->service_log_count = 0;
    station->rr_cursor = 0;
    station->available_power = station->total_power;
    station->arrival_counter = station->total_vehicles;
    station->simulation_running = 1;

    for (int i = 0; i < station->total_vehicles; i++) {
        Vehicle *v = &station->vehicles[i];

        v->remaining = v->charging_requirement;
        v->waiting_time = 0;
        v->arrival_seq = i + 1;
        v->status = STATUS_IDLE;
        v->allocated_power = 0;
        v->preempted = 0;
        v->service_count = 0;
        v->effective_priority = v->priority;
    }

    pthread_mutex_unlock(&station->lock);
}

/* Start one thread. The new thread runs charge_vehicle(). */
static void start_vehicle_thread(ChargingStation *station, int index)
{
    void *arg = make_charge_arg(station, station->vehicles[index].id);

    if (arg == NULL ||
        pthread_create(&vehicle_threads[index], NULL, charge_vehicle, arg) != 0) {
        printf("Could not start a vehicle thread. Closing the program.\n");
        exit(1);
    }
}

/* Wait until every vehicle has joined the waiting queue. */
static void wait_for_queue(ChargingStation *station)
{
    int waiting = 0;

    while (waiting < station->total_vehicles) {
        usleep(20000);
        waiting = 0;

        pthread_mutex_lock(&station->lock);
        for (int i = 0; i < station->total_vehicles; i++) {
            if (station->vehicles[i].status == STATUS_WAITING)
                waiting++;
        }
        pthread_mutex_unlock(&station->lock);
    }
}

/* Add an emergency vehicle while the other vehicles are charging. */
static void add_emergency_vehicle(ChargingStation *station)
{
    int index = -1;

    sleep(EMERGENCY_DELAY);

    pthread_mutex_lock(&station->lock);
    if (station->completed_count < station->total_vehicles)
        index = add_vehicle_ex(station, EMERGENCY_ID, EMERGENCY_REQUIREMENT,
                               EMERGENCY_PRIORITY, 1);
    else
        printf("All vehicles already finished, so no emergency vehicle was added.\n");
    pthread_mutex_unlock(&station->lock);

    if (index >= 0)
        start_vehicle_thread(station, index);
}

/* Run the whole simulation from start to finish. */
void run_simulation(ChargingStation *station, int add_emergency)
{
    pthread_t scheduler;

    prepare_simulation(station);

    for (int i = 0; i < station->total_vehicles; i++)
        start_vehicle_thread(station, i);

    wait_for_queue(station);

    if (pthread_create(&scheduler, NULL, scheduler_thread, station) != 0) {
        printf("Could not start the scheduler thread. Closing the program.\n");
        exit(1);
    }

    if (add_emergency)
        add_emergency_vehicle(station);

    /* pthread_join() waits until a thread has finished. */
    for (int i = 0; i < station->total_vehicles; i++)
        pthread_join(vehicle_threads[i], NULL);
    pthread_join(scheduler, NULL);

    station->simulation_running = 0;
}
