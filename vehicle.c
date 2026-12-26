#include "vehicle.h"

const char *policy_name(SchedulePolicy policy)
{
    switch (policy) {
    case POLICY_FIFO:
        return "FIFO";
    case POLICY_PRIORITY:
        return "Priority Scheduling";
    case POLICY_ROUND_ROBIN:
        return "Round Robin";
    default:
        return "Unknown";
    }
}

const char *status_name(int status)
{
    switch (status) {
    case STATUS_IDLE:
        return "IDLE";
    case STATUS_WAITING:
        return "WAITING";
    case STATUS_CHARGING:
        return "CHARGING";
    case STATUS_COMPLETED:
        return "COMPLETED";
    default:
        return "UNKNOWN";
    }
}

static void init_vehicle_slot(Vehicle *v)
{
    memset(v, 0, sizeof(*v));
    v->status = STATUS_IDLE;
    pthread_cond_init(&v->cond, NULL);
}

void init_station(ChargingStation *station)
{
    memset(station, 0, sizeof(*station));

    station->total_power = DEFAULT_POWER;
    station->available_power = DEFAULT_POWER;
    station->policy = POLICY_FIFO;
    station->aging_enabled = 1;
    station->rr_cursor = 0;

    pthread_mutex_init(&station->lock, NULL);
    sem_init(&station->charging_ports, 0, MAX_PORTS);

    for (int i = 0; i < MAX_VEHICLES; i++)
        init_vehicle_slot(&station->vehicles[i]);
}

void destroy_station(ChargingStation *station)
{
    for (int i = 0; i < MAX_VEHICLES; i++)
        pthread_cond_destroy(&station->vehicles[i].cond);

    pthread_mutex_destroy(&station->lock);
    sem_destroy(&station->charging_ports);
}

static int find_vehicle_by_id(ChargingStation *station, int id)
{
    for (int i = 0; i < station->total_vehicles; i++) {
        if (station->vehicles[i].id == id)
            return i;
    }
    return -1;
}

int add_vehicle_ex(ChargingStation *station, int id, int requirement,
                   int priority, int is_emergency)
{
    if (station->total_vehicles >= MAX_VEHICLES) {
        printf("Station is full. Maximum %d vehicles allowed.\n", MAX_VEHICLES);
        return -1;
    }
    if (id <= 0 || requirement <= 0) {
        printf("Vehicle ID and charging requirement must be positive.\n");
        return -1;
    }
    if (find_vehicle_by_id(station, id) >= 0) {
        printf("Vehicle ID %d is already registered.\n", id);
        return -1;
    }

    int index = station->total_vehicles;
    Vehicle *v = &station->vehicles[index];

    v->id = id;
    v->charging_requirement = requirement;
    v->remaining = requirement;
    v->is_emergency = is_emergency ? 1 : 0;
    v->priority = v->is_emergency ? EMERGENCY_PRIORITY : priority;
    v->effective_priority = v->priority;
    v->waiting_time = 0;
    v->arrival_seq = ++station->arrival_counter;
    v->status = STATUS_IDLE;
    v->allocated_power = 0;
    v->quantum_left = TIME_QUANTUM;
    v->preempted = 0;
    v->service_count = 0;

    station->total_vehicles++;

    printf("Added %s vehicle ID %d | requirement %d | priority %d\n",
           v->is_emergency ? "EMERGENCY" : "normal",
           v->id, v->charging_requirement, v->priority);
    return index;
}

int add_vehicle(ChargingStation *station)
{
    int id, requirement, priority, emergency;

    printf("Vehicle ID: ");
    if (scanf("%d", &id) != 1)
        return -1;

    printf("Charging requirement (units): ");
    if (scanf("%d", &requirement) != 1)
        return -1;

    printf("Priority (1 = low, 5 = high): ");
    if (scanf("%d", &priority) != 1)
        return -1;
    if (priority < 1)
        priority = 1;
    if (priority > 5)
        priority = 5;

    printf("Emergency vehicle? (1 = yes, 0 = no): ");
    if (scanf("%d", &emergency) != 1)
        return -1;

    return add_vehicle_ex(station, id, requirement, priority, emergency);
}

int load_sample_vehicles(ChargingStation *station)
{
    static const int ids[]            = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
    static const int requirements[]   = { 6, 4, 8, 5, 7, 3, 9, 4, 6,  5,  8,  3,  7,  4,  6 };
    static const int priorities[]     = { 2, 1, 4, 3, 1, 5, 2, 3, 1,  4,  2,  5,  3,  1,  2 };
    int added = 0;

    for (int i = 0; i < MAX_VEHICLES; i++) {
        if (add_vehicle_ex(station, ids[i], requirements[i], priorities[i], 0) >= 0)
            added++;
    }
    return added;
}

void print_vehicle(const Vehicle *v)
{
    printf("| %-4d | %-10s | %-10s | %8d | %9d | %8d | %9d | %7d | %7d | %-10s |\n",
           v->id,
           v->is_emergency ? "EMERGENCY" : "NORMAL",
           status_name(v->status),
           v->charging_requirement,
           v->remaining,
           v->priority,
           v->effective_priority,
           v->waiting_time,
           v->allocated_power,
           v->preempted ? "PREEMPTED" : "-");
}

void print_all_vehicles(ChargingStation *station)
{
    printf("\n");
    printf("================================================================================================================\n");
    printf("                                      EV CHARGING STATION - VEHICLE DASHBOARD\n");
    printf("================================================================================================================\n");

    printf(" Registered Vehicles: %d / %d\n",
           station->total_vehicles, MAX_VEHICLES);

    printf("----------------------------------------------------------------------------------------------------------------\n");

    if (station->total_vehicles == 0) {
        printf("\n                    No vehicles registered yet!\n\n");
        printf("================================================================================================================\n");
        return;
    }

    printf("| %-4s | %-10s | %-10s | %8s | %9s | %8s | %9s | %7s | %7s | %-10s |\n",
           "ID",
           "TYPE",
           "STATUS",
           "REQUIRED",
           "REMAINING",
           "PRIORITY",
           "EFF.PRI",
           "WAIT(s)",
           "POWER",
           "REMARK");

    printf("----------------------------------------------------------------------------------------------------------------\n");

    for (int i = 0; i < station->total_vehicles; i++) {
        print_vehicle(&station->vehicles[i]);
    }

    printf("----------------------------------------------------------------------------------------------------------------\n");
    printf(" Total Registered Vehicles: %d\n", station->total_vehicles);
    printf("================================================================================================================\n\n");
}
