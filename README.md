# EV Charging Station — Scheduling and Priority Management

Terminal simulation of an EV charging station. This module implements FIFO, Priority Scheduling, Round Robin, waiting-queue management, emergency priority, and aging.

## Build and run

```bash
make
./ev_station
```

## What to demonstrate

1. Load the sample scenario of 15 vehicles, or add vehicles manually.
2. Select FIFO, Priority Scheduling, or Round Robin.
3. Start the simulation and compare the service order.
4. Leave one free slot and inject an emergency vehicle to see preemption.
5. Watch waiting vehicles gain effective priority through aging.

Quick demos:

```bash
make demo-fifo
make demo-priority
make demo-rr
```

## Scheduling rules

- **FIFO:** waiting vehicles are served in arrival order. Emergency vehicles still go first.
- **Priority:** the waiting vehicle with the highest effective priority is served next.
- **Round Robin:** a vehicle charges for a 2-second quantum, then returns to the waiting queue if it still needs charge.
- **Emergency:** emergency vehicles receive the highest priority and may preempt a normal charging vehicle when every port is busy.
- **Aging:** every 2 seconds of waiting raises a vehicle's effective priority by 1, which reduces starvation.
