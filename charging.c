#include "charging.h"
#include "vehicle.h"
#include "resource.h"
#include "scheduler.h"

#define PROGRESS_BAR_WIDTH 10

/* ---------- Connection to Section 3 (resource management) ----------
 *
 * The charging cycle and the display use Section 3 only through these
 * functions. prepare_simulation() also calls reset_resources() directly.
 *
 * Section 4 needs these functions from resource.h:
 *   reset_resources()     resets the port and power numbers before a new run
 *   allocate_resources()  shares the power between the charging vehicles
 *   release_port()        frees one port
 *   redistribute_power()  shares the power again after a vehicle leaves
 *
 * The last three functions only read values for the display.
 *
 * Rule: station->lock must be locked before calling them, because ports and
 * power are shared by all the threads.
 */

/* The scheduler already reserved a port with acquire_port() when it selected
 * this vehicle. We must not reserve a second one, so we only ask for power. */
static void section3_get_port_and_power(ChargingStation *station)
{
    allocate_resources(station);
}

/* Change the vehicle's status before calling this, so that Section 3 does not
 * count it as a charging vehicle when it shares the power again. */
static void section3_release_port_and_power(ChargingStation *station, int index)
{
    release_port(station, index);
    redistribute_power(station);
}

static int section3_occupied_ports(const ChargingStation *station)
{
    return station->occupied_ports;
}

static int section3_power_in_use(const ChargingStation *station)
{
    return station->total_power - station->available_power;
}

static int section3_vehicle_power(const Vehicle *v)
{
    return v->allocated_power;
}

/* ---------- Step 2: the charging cycle of one vehicle ----------
 *
 * All vehicle threads and the scheduler thread use the same station data.
 * Without the lock, two threads could change it at the same time and one
 * change could be lost. So every function here runs with station->lock locked.
 */

/* What a new thread needs to know: the station and its own vehicle. */
typedef struct {
    ChargingStation *station;
    int index;
} ChargeArg;

/* Sleep until the scheduler changes our status from WAITING to CHARGING.
 * pthread_cond_wait() unlocks the lock while sleeping and locks it again
 * before returning. The loop checks the status again after every wake-up,
 * because a thread can sometimes wake up without being selected. */
static void wait_for_turn(ChargingStation *station, Vehicle *v)
{
    while (v->status == STATUS_WAITING)
        pthread_cond_wait(&v->cond, &station->lock);
}

/* Go back to the waiting queue. The remaining charge is kept, so the vehicle
 * continues from the same point when it is selected again. */
static void pause_vehicle(ChargingStation *station, int index)
{
    requeue_vehicle(station, index);
    section3_release_port_and_power(station, index);
}

static void complete_vehicle(ChargingStation *station, int index)
{
    Vehicle *v = &station->vehicles[index];

    v->status = STATUS_COMPLETED;
    v->preempted = 0;
    station->completed_count++;
    printf("[DONE] Vehicle %d finished charging.\n", v->id);
    section3_release_port_and_power(station, index);
}

/* In Round Robin a vehicle may only charge for TIME_QUANTUM seconds per turn.
 * FIFO and Priority have no such limit. */
static int round_robin_turn_is_over(ChargingStation *station, Vehicle *v)
{
    if (station->policy != POLICY_ROUND_ROBIN)
        return 0;

    v->quantum_left--;
    return v->quantum_left <= 0;
}

/* Add this second's power. Every POWER_PER_UNIT collected gives 1 unit.
 * collected_power is kept when the vehicle is paused, so even with a low
 * budget every vehicle moves forward and finishes in the end.
 *
 * Our share can change during the second, when a vehicle enters or leaves.
 * We count the smaller share, so that the vehicles do not collect more power
 * than the budget. */
static void charge_for_one_second(Vehicle *v, int power_at_start)
{
    int power = section3_vehicle_power(v);

    if (power_at_start < power)
        power = power_at_start;
    v->collected_power += power;

    if (v->collected_power >= POWER_PER_UNIT) {
        v->collected_power -= POWER_PER_UNIT;
        v->remaining--;
    }
}

/* Charge second by second until the vehicle is completed or paused. */
static void charge_until_done_or_paused(ChargingStation *station, int index)
{
    Vehicle *v = &station->vehicles[index];

    while (v->status == STATUS_CHARGING) {
        int power_at_start = section3_vehicle_power(v);

        /* Unlock while sleeping. If we kept the lock, no other vehicle could
         * charge during this second. */
        pthread_mutex_unlock(&station->lock);
        sleep(1);
        pthread_mutex_lock(&station->lock);

        charge_for_one_second(v, power_at_start);

        if (v->remaining == 0) {
            complete_vehicle(station, index);
        } else if (v->preempted) {
            /* An emergency vehicle needs this port. */
            pause_vehicle(station, index);
        } else if (round_robin_turn_is_over(station, v)) {
            printf("[RR] Vehicle %d used its turn and will continue later.\n", v->id);
            pause_vehicle(station, index);
        }
    }
}

/* The vehicle thread: one vehicle's visit to the station. */
void *charge_vehicle(void *arg)
{
    ChargeArg *charge_arg = arg;
    ChargingStation *station = charge_arg->station;
    int index = charge_arg->index;
    Vehicle *v = &station->vehicles[index];

    pthread_mutex_lock(&station->lock);
    enqueue_vehicle(station, index);

    /* FIFO and Priority normally go around once. Round Robin goes around once
     * per turn, until the vehicle is fully charged. */
    while (v->status != STATUS_COMPLETED) {
        wait_for_turn(station, v);
        section3_get_port_and_power(station);
        charge_until_done_or_paused(station, index);
    }

    pthread_mutex_unlock(&station->lock);
    return NULL;
}

/* ---------- Step 3: the live display ----------
 *
 * One display thread prints the station once per second. The other threads
 * only change the data and print short event messages.
 *
 * The display keeps station->lock locked while it reads and prints one
 * picture. This does two things:
 *   1. The numbers match each other, because nothing changes in the middle.
 *   2. The lines do not get mixed, because the other threads also hold the
 *      lock when they print.
 */

/* Example:   Vehicle 3  [#####-----]  50% | 4 of 8 units | power 25 */
static void show_progress(const Vehicle *v)
{
    int charged = v->charging_requirement - v->remaining;
    int percent = charged * 100 / v->charging_requirement;
    int filled = percent * PROGRESS_BAR_WIDTH / 100;

    printf("  Vehicle %-3d [", v->id);
    for (int i = 0; i < PROGRESS_BAR_WIDTH; i++)
        printf("%c", i < filled ? '#' : '-');
    printf("] %3d%% | %d of %d units | power %d%s\n",
           percent, charged, v->charging_requirement,
           section3_vehicle_power(v), v->is_emergency ? " | EMERGENCY" : "");
}

/* Print the IDs of all vehicles that have this status, on one line. */
static void show_ids(const ChargingStation *station, const char *title, int status)
{
    int count = 0;

    printf("%s", title);
    for (int i = 0; i < station->total_vehicles; i++) {
        const Vehicle *v = &station->vehicles[i];

        if (v->status == status) {
            printf(" %d%s", v->id, v->is_emergency ? "(E)" : "");
            count++;
        }
    }
    printf("%s\n", count == 0 ? " none" : "");
}

/* Print one picture of the station. The caller must hold station->lock. */
static void show_station(const ChargingStation *station, int seconds)
{
    int occupied = section3_occupied_ports(station);

    printf("---------------- %s | %d s ----------------\n",
           policy_name(station->policy), seconds);
    printf("Ports: %d occupied, %d free | Power: %d of %d in use\n",
           occupied, MAX_PORTS - occupied,
           section3_power_in_use(station), station->total_power);

    printf("Charging:%s\n", occupied == 0 ? " none" : "");
    for (int i = 0; i < station->total_vehicles; i++) {
        if (station->vehicles[i].status == STATUS_CHARGING)
            show_progress(&station->vehicles[i]);
    }

    show_ids(station, "Waiting:  ", STATUS_WAITING);
    show_ids(station, "Completed:", STATUS_COMPLETED);
    printf("\n");
}

/* The display thread: show the station every second until all are completed. */
static void *display_thread(void *arg)
{
    ChargingStation *station = arg;
    int all_completed = 0;

    /* Start half a second late, so each picture is taken between two charging
     * steps and not while the vehicles are changing. */
    usleep(500000);

    for (int seconds = 0; !all_completed; seconds++) {
        pthread_mutex_lock(&station->lock);
        show_station(station, seconds);
        all_completed = station->completed_count >= station->total_vehicles;
        pthread_mutex_unlock(&station->lock);

        /* Sleep without the lock, so the vehicles can keep charging. */
        if (!all_completed)
            sleep(1);
    }
    return NULL;
}

/* ---------- Step 1: create the vehicle threads and wait for them ---------- */

#define EMERGENCY_DELAY        3
#define EMERGENCY_ID           99
#define EMERGENCY_REQUIREMENT  4

/* vehicle_threads[i] and charge_args[i] belong to station->vehicles[i]. */
static pthread_t vehicle_threads[MAX_VEHICLES];
static ChargeArg charge_args[MAX_VEHICLES];

/* Put every vehicle back to its starting values before a new run. */
static void prepare_simulation(ChargingStation *station)
{
    pthread_mutex_lock(&station->lock);

    station->completed_count = 0;
    station->service_log_count = 0;
    station->rr_cursor = 0;
    station->arrival_counter = station->total_vehicles;
    station->simulation_running = 1;
    reset_resources(station);

    for (int i = 0; i < station->total_vehicles; i++) {
        Vehicle *v = &station->vehicles[i];

        v->remaining = v->charging_requirement;
        v->collected_power = 0;
        v->waiting_time = 0;
        v->arrival_seq = i + 1;
        v->status = STATUS_IDLE;
        v->preempted = 0;
        v->service_count = 0;
        v->effective_priority = v->priority;
    }

    pthread_mutex_unlock(&station->lock);
}

/* Start one thread. The new thread runs charge_vehicle(). */
static void start_vehicle_thread(ChargingStation *station, int index)
{
    charge_args[index].station = station;
    charge_args[index].index = index;

    if (pthread_create(&vehicle_threads[index], NULL, charge_vehicle,
                       &charge_args[index]) != 0) {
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
    if (index >= 0)
        station->vehicles[index].collected_power = 0;
    pthread_mutex_unlock(&station->lock);

    if (index >= 0)
        start_vehicle_thread(station, index);
}

/* Run the whole simulation from start to finish. */
void run_simulation(ChargingStation *station, int add_emergency)
{
    pthread_t scheduler;
    pthread_t display;

    prepare_simulation(station);

    for (int i = 0; i < station->total_vehicles; i++)
        start_vehicle_thread(station, i);

    wait_for_queue(station);

    if (pthread_create(&scheduler, NULL, scheduler_thread, station) != 0) {
        printf("Could not start the scheduler thread. Closing the program.\n");
        exit(1);
    }

    if (pthread_create(&display, NULL, display_thread, station) != 0) {
        printf("Could not start the display thread. Closing the program.\n");
        exit(1);
    }

    if (add_emergency)
        add_emergency_vehicle(station);

    /* pthread_join() waits until a thread has finished. */
    for (int i = 0; i < station->total_vehicles; i++)
        pthread_join(vehicle_threads[i], NULL);
    pthread_join(scheduler, NULL);
    pthread_join(display, NULL);

    station->simulation_running = 0;
}
