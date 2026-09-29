#ifndef QUEUE_H
#define QUEUE_H

#include "Entities.hpp"
#include "MapComponents.hpp"
#include "GeneralUtil.hpp"

typedef class Event {
    public:
        Entity *entity; Cell nextLoc; int turn;
} Event;

// The queue currently has a maximum size of 100 events - this may need to be increased.
typedef class PriorityQueue {
    public:
        Event *events;
        int size;
        PriorityQueue() {
            events = NULL;
            size = 0;
        }
        PriorityQueue(int maxSize) {
            events = (Event*) mallocPlus(maxSize * sizeof(Event)); size = 0;
        }
} PriorityQueue;

Event dequeue(PriorityQueue*);
void enqueue(PriorityQueue*, Event value);

#endif