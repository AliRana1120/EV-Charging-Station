CC      = gcc
CFLAGS  = -Wall -Wextra -pthread -g
LDFLAGS = -pthread

SRCS = main.c vehicle.c scheduler.c resource.c charging.c deadlock.c
OBJS = $(SRCS:.c=.o)
TARGET = ev_station

.PHONY: all clean run demo-fifo demo-priority demo-rr demo-deadlock

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

run: $(TARGET)
	./$(TARGET)

demo-fifo: $(TARGET)
	./$(TARGET) --demo fifo

demo-priority: $(TARGET)
	./$(TARGET) --demo priority

demo-rr: $(TARGET)
	./$(TARGET) --demo rr

demo-deadlock: $(TARGET)
	./$(TARGET) --demo deadlock

clean:
	rm -f $(OBJS) $(TARGET)