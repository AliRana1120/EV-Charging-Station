#include "common.h"
#include "vehicle.h"
#include "scheduler.h"
#include "resource.h"
#include "charging.h"

static void clear_input(void)
{
    int c;
    while ((c = getchar()) != '\n' && c != EOF)
        ;
}

static int read_int(const char *prompt, int *value)
{
    printf("%s", prompt);
    if (scanf("%d", value) != 1) {
        clear_input();
        printf("Invalid number.\n");
        return 0;
    }
    return 1;
}

static void print_banner(void)
{
    printf("\n==============================================\n");
    printf("   EV Charging Station  |  Scheduling Module\n");
    printf("==============================================\n");
}

static void print_menu(ChargingStation *station)
{
    printf("\nPolicy: %s | Aging: %s | Power: %d | Vehicles: %d/%d\n",
           policy_name(station->policy),
           station->aging_enabled ? "ON" : "OFF",
           station->total_power,
           station->total_vehicles,
           MAX_VEHICLES);
    printf("1. Add vehicle\n");
    printf("2. Load sample scenario (15 vehicles)\n");
    printf("3. Add emergency vehicle\n");
    printf("4. Select scheduling policy\n");
    printf("5. Toggle aging\n");
    printf("6. Set electricity limit\n");
    printf("7. Show station status\n");
    printf("8. Start simulation\n");
    printf("9. Reset station\n");
    printf("0. Exit\n");
    printf("Choice: ");
}

static void print_ports(ChargingStation *station)
{
    int shown = 0;

    printf("Charging ports (%d occupied / %d free):\n",
           station->occupied_ports, MAX_PORTS - station->occupied_ports);
    for (int i = 0; i < station->total_vehicles && shown < MAX_PORTS; i++) {
        if (station->vehicles[i].status == STATUS_CHARGING) {
            printf("  Port %d -> Vehicle %d | remaining %d | power %d\n",
                   shown + 1,
                   station->vehicles[i].id,
                   station->vehicles[i].remaining,
                   station->vehicles[i].allocated_power);
            shown++;
        }
    }
    while (shown < MAX_PORTS) {
        printf("  Port %d -> FREE\n", shown + 1);
        shown++;
    }
}

static void print_status(ChargingStation *station)
{
    pthread_mutex_lock(&station->lock);

    printf("\n========== Station Status ==========\n");
    printf("Policy: %s | Aging: %s\n",
           policy_name(station->policy),
           station->aging_enabled ? "ON" : "OFF");
    printf("Electricity: %d available / %d total\n",
           station->available_power, station->total_power);
    print_ports(station);
    print_waiting_queue(station);

    printf("Active vehicles:\n");
    int active = 0;
    for (int i = 0; i < station->total_vehicles; i++) {
        if (station->vehicles[i].status == STATUS_CHARGING) {
            print_vehicle(&station->vehicles[i]);
            active++;
        }
    }
    if (active == 0)
        printf("  (none)\n");

    printf("Completed vehicles:\n");
    int done = 0;
    for (int i = 0; i < station->total_vehicles; i++) {
        if (station->vehicles[i].status == STATUS_COMPLETED) {
            printf("  Vehicle %d\n", station->vehicles[i].id);
            done++;
        }
    }
    if (done == 0)
        printf("  (none)\n");

    print_all_vehicles(station);
    pthread_mutex_unlock(&station->lock);
}

static void choose_policy(ChargingStation *station)
{
    int choice;

    printf("1. FIFO\n");
    printf("2. Priority Scheduling\n");
    printf("3. Round Robin (quantum = %d seconds)\n", TIME_QUANTUM);
    if (!read_int("Select policy: ", &choice))
        return;

    if (choice < POLICY_FIFO || choice > POLICY_ROUND_ROBIN) {
        printf("Unknown policy.\n");
        return;
    }
    set_policy(station, (SchedulePolicy)choice);
}

static void print_summary(ChargingStation *station)
{
    printf("\n========== Simulation Summary ==========\n");
    printf("Policy used: %s | Aging: %s\n",
           policy_name(station->policy),
           station->aging_enabled ? "ON" : "OFF");
    printf("Service order: ");
    for (int i = 0; i < station->service_log_count; i++) {
        printf("%d", station->service_log[i]);
        if (i + 1 < station->service_log_count)
            printf(" -> ");
    }
    printf("\n");

    printf("Waiting times:\n");
    for (int i = 0; i < station->total_vehicles; i++) {
        Vehicle *v = &station->vehicles[i];
        printf("  Vehicle %-2d | waited %2ds | remaining %d | %s%s\n",
               v->id, v->waiting_time, v->remaining, status_name(v->status),
               v->is_emergency ? " | EMERGENCY" : "");
    }
}

static int waiting_count_locked(ChargingStation *station)
{
    int n = 0;
    for (int i = 0; i < station->total_vehicles; i++) {
        if (station->vehicles[i].status == STATUS_WAITING)
            n++;
    }
    return n;
}

static void start_simulation(ChargingStation *station, int ask_emergency)
{
    if (station->total_vehicles == 0) {
        printf("Add vehicles before starting the simulation.\n");
        return;
    }

    int inject_emergency = 0;
    if (ask_emergency) {
        if (station->total_vehicles >= MAX_VEHICLES) {
            printf("Station already has %d vehicles, so a mid-run emergency cannot be added.\n",
                   MAX_VEHICLES);
            printf("Add the emergency vehicle before starting, or leave one free slot.\n");
        } else {
            read_int("Inject an emergency vehicle after 3 seconds? (1 = yes, 0 = no): ",
                     &inject_emergency);
        }
    }

    pthread_t vehicle_threads[MAX_VEHICLES];
    pthread_t sched_tid;
    int started = station->total_vehicles;

    pthread_mutex_lock(&station->lock);
    station->completed_count = 0;
    station->occupied_ports = 0;
    station->service_log_count = 0;
    station->available_power = station->total_power;
    station->simulation_running = 1;
    for (int i = 0; i < station->total_vehicles; i++) {
        Vehicle *v = &station->vehicles[i];
        v->remaining = v->charging_requirement;
        v->waiting_time = 0;
        v->status = STATUS_IDLE;
        v->allocated_power = 0;
        v->preempted = 0;
        v->service_count = 0;
        v->effective_priority = v->priority;
    }
    pthread_mutex_unlock(&station->lock);

    printf("\nStarting %s with %d vehicles and %d ports...\n",
           policy_name(station->policy), started, MAX_PORTS);

    for (int i = 0; i < started; i++) {
        void *arg = make_charge_arg(station, station->vehicles[i].id);
        if (!arg || pthread_create(&vehicle_threads[i], NULL, charge_vehicle, arg) != 0) {
            printf("Failed to start vehicle thread %d.\n", station->vehicles[i].id);
            free(arg);
            return;
        }
    }

    for (int tries = 0; tries < 50; tries++) {
        pthread_mutex_lock(&station->lock);
        int ready = waiting_count_locked(station) == started;
        pthread_mutex_unlock(&station->lock);
        if (ready)
            break;
        usleep(20000);
    }

    if (pthread_create(&sched_tid, NULL, scheduler_thread, station) != 0) {
        printf("Failed to start scheduler thread.\n");
        return;
    }

    pthread_t emergency_tid;
    int emergency_started = 0;

    if (inject_emergency) {
        sleep(3);

        pthread_mutex_lock(&station->lock);
        int index = add_vehicle_ex(station, 99, 4, EMERGENCY_PRIORITY, 1);
        pthread_mutex_unlock(&station->lock);

        if (index >= 0) {
            void *arg = make_charge_arg(station, 99);
            if (arg && pthread_create(&emergency_tid, NULL, charge_vehicle, arg) == 0)
                emergency_started = 1;
            else
                free(arg);
        }
    }

    pthread_join(sched_tid, NULL);

    for (int i = 0; i < started; i++)
        pthread_join(vehicle_threads[i], NULL);
    if (emergency_started)
        pthread_join(emergency_tid, NULL);

    pthread_mutex_lock(&station->lock);
    station->simulation_running = 0;
    pthread_mutex_unlock(&station->lock);

    print_summary(station);
}

static void reset_station(ChargingStation *station)
{
    destroy_station(station);
    init_station(station);
    init_scheduler(station);
    printf("Station reset.\n");
}

static int run_demo(const char *policy_arg)
{
    ChargingStation station;
    init_station(&station);
    init_scheduler(&station);
    load_sample_vehicles(&station);

    if (strcmp(policy_arg, "priority") == 0)
        set_policy(&station, POLICY_PRIORITY);
    else if (strcmp(policy_arg, "rr") == 0)
        set_policy(&station, POLICY_ROUND_ROBIN);
    else
        set_policy(&station, POLICY_FIFO);

    start_simulation(&station, 0);
    destroy_station(&station);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 3 && strcmp(argv[1], "--demo") == 0)
        return run_demo(argv[2]);

    ChargingStation station;
    int choice = -1;

    init_station(&station);
    init_scheduler(&station);
    print_banner();

    while (choice != 0) {
        print_menu(&station);
        if (scanf("%d", &choice) != 1) {
            if (feof(stdin)) {
                printf("\nShutting down the charging station.\n");
                break;
            }
            clear_input();
            printf("Invalid choice.\n");
            continue;
        }

        switch (choice) {
        case 1:
            add_vehicle(&station);
            break;
        case 2:
            if (station.total_vehicles > 0)
                reset_station(&station);
            load_sample_vehicles(&station);
            break;
        case 3: {
            int id, requirement;
            if (!read_int("Emergency vehicle ID: ", &id))
                break;
            if (!read_int("Charging requirement (units): ", &requirement))
                break;
            add_vehicle_ex(&station, id, requirement, EMERGENCY_PRIORITY, 1);
            break;
        }
        case 4:
            choose_policy(&station);
            break;
        case 5:
            station.aging_enabled = !station.aging_enabled;
            printf("Aging is now %s.\n", station.aging_enabled ? "ON" : "OFF");
            break;
        case 6: {
            int power;
            if (!read_int("Station electricity limit: ", &power))
                break;
            if (power <= 0) {
                printf("Power limit must be positive.\n");
                break;
            }
            station.total_power = power;
            station.available_power = power;
            printf("Electricity limit set to %d.\n", power);
            break;
        }
        case 7:
            print_status(&station);
            break;
        case 8:
            start_simulation(&station, 1);
            break;
        case 9:
            reset_station(&station);
            break;
        case 0:
            printf("Shutting down the charging station.\n");
            break;
        default:
            printf("Unknown choice.\n");
            break;
        }
    }

    destroy_station(&station);
    return 0;
}
