#include "common.h"
#include "deadlock.h"

/* Section 3: deadlock demonstration.
 *
 * This is separate from the real simulation and has its own two locks.
 * Two vehicles each need both the port and the power to charge.
 */

#define DEADLOCK_TIMEOUT 3

typedef struct {
    const char *name;
    pthread_mutex_t lock;
} Resource;

static Resource port = { "PORT", PTHREAD_MUTEX_INITIALIZER };
static Resource power = { "POWER", PTHREAD_MUTEX_INITIALIZER };

typedef struct {
    const char *name;
    Resource *first;
    Resource *second;
    int finished;
} DemoVehicle;

/* Wait for a lock, but give up after DEADLOCK_TIMEOUT seconds.
 * A normal pthread_mutex_lock() would wait forever in a deadlock.
 *
 * The timeout does not detect a circular wait. It only knows that the wait was
 * too long. Its job is to stop the program from hanging forever. */
static int lock_with_timeout(pthread_mutex_t *lock)
{
    struct timespec limit;

    clock_gettime(CLOCK_REALTIME, &limit);
    limit.tv_sec += DEADLOCK_TIMEOUT;
    return pthread_mutex_timedlock(lock, &limit) == 0;
}

/* One vehicle takes its first resource, then its second one. */
static void *demo_vehicle(void *arg)
{
    DemoVehicle *v = arg;

    pthread_mutex_lock(&v->first->lock);
    printf("Vehicle %s has %s and now needs %s.\n",
           v->name, v->first->name, v->second->name);

    /* Give the other vehicle time to take its first resource. */
    sleep(1);

    if (lock_with_timeout(&v->second->lock)) {
        printf("Vehicle %s has both resources and charges.\n", v->name);
        v->finished = 1;
        pthread_mutex_unlock(&v->second->lock);
    } else {
        printf("Vehicle %s still has %s. It waited %d seconds for %s and gave up.\n",
               v->name, v->first->name, DEADLOCK_TIMEOUT, v->second->name);
        /* Keep the first resource a little longer, so that the other vehicle
         * also reaches its time limit and we can see both were stuck. */
        sleep(1);
    }

    pthread_mutex_unlock(&v->first->lock);
    return NULL;
}

/* Run both vehicles at the same time. Returns how many of them finished. */
static int run_two_vehicles(DemoVehicle *a, DemoVehicle *b)
{
    pthread_t thread_a, thread_b;

    if (pthread_create(&thread_a, NULL, demo_vehicle, a) != 0 ||
        pthread_create(&thread_b, NULL, demo_vehicle, b) != 0) {
        printf("Could not start a demo thread. Closing the program.\n");
        exit(1);
    }
    pthread_join(thread_a, NULL);
    pthread_join(thread_b, NULL);

    return a->finished + b->finished;
}

/* Different order: A holds PORT and waits for POWER, while B holds POWER and
 * waits for PORT. Each waits for the other. This is a circular wait. */
void run_deadlock_demo(void)
{
    DemoVehicle a = { "A", &port, &power, 0 };
    DemoVehicle b = { "B", &power, &port, 0 };

    printf("\n--- Deadlock: the vehicles use a different order ---\n");
    if (run_two_vehicles(&a, &b) == 0) {
        printf("DEADLOCK: A had PORT and needed POWER. B had POWER and needed PORT.\n");
        printf("This circular wait comes from the different lock order.\n");
        printf("The timeout did not prevent it. It only stopped an endless wait.\n");
    }
}

/* Same order: both take PORT first. The vehicle without PORT holds nothing
 * while it waits, so a circular wait is impossible. */
void run_prevention_demo(void)
{
    DemoVehicle a = { "A", &port, &power, 0 };
    DemoVehicle b = { "B", &port, &power, 0 };

    printf("\n--- Prevention: both vehicles take PORT first, then POWER ---\n");
    if (run_two_vehicles(&a, &b) == 2)
        printf("NO DEADLOCK: the same lock order makes a circular wait impossible.\n");
}
