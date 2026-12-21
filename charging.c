#include "charging.h"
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
