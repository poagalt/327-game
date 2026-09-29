#include <stdio.h>
#include <stdlib.h>
#include "Queue.hpp"

// Define swap function to swap two integers
static void swap(Event* a, Event* b)
{
    Event temp = *a;
    *a = *b;
    *b = temp;
}

// returns true if event a is "less" (higher priority) than event b
static int compareEvents(Event a, Event b) {
    if(a.turn != b.turn) {
        // if, somehow, two events are entered on the same turn, the faster monster moves first
        return a.turn < b.turn;
    }
    return a.entity->speed < b.entity->speed;
}

// Define heapifyUp function to maintain heap property
// during insertion (enqueue)
static void heapifyUp(PriorityQueue* pq, int index)
{
    // if (index
    //     && pq->events[(index - 1) / 2] > pq->events[index]) {
    //     swap(&pq->events[(index - 1) / 2],
    //          &pq->events[index]);
    //     heapifyUp(pq, (index - 1) / 2);
    // }
    if (index
        && compareEvents(pq->events[index], pq->events[(index - 1) / 2])) {
        swap(&pq->events[(index - 1) / 2],
             &pq->events[index]);
        heapifyUp(pq, (index - 1) / 2);
    }
}

// Define enqueue function to add an item to the queue
void enqueue(PriorityQueue* pq, Event value)
{
    pq->events[pq->size++] = value;
    heapifyUp(pq, pq->size - 1);
}

// Define heapifyDown function to maintain heap property
// during deletion (dequeue)
static void heapifyDown(PriorityQueue* pq, int index)
{
    int smallest = index;
    int left = 2 * index + 1;
    int right = 2 * index + 2;

    // if (left < pq->size
    //     && pq->events[left] < pq->events[smallest])
    //     smallest = left;

    // if (right < pq->size
    //     && pq->events[right] < pq->events[smallest])
    //     smallest = right;

    if (left < pq->size
        && compareEvents(pq->events[left], pq->events[smallest])) {
            smallest = left;
        }

    if (right < pq->size
        && compareEvents(pq->events[right], pq->events[smallest])) {
            smallest = right;

        }
    if (smallest != index) {
        swap(&pq->events[index], &pq->events[smallest]);
        heapifyDown(pq, smallest);
    }
}

// Define dequeue function to remove an item from the queue
Event dequeue(PriorityQueue* pq)
{
    if (!pq->size) {
        printf("Priority queue is empty\n");
        exit(1);
    }

    Event item = pq->events[0];
    pq->events[0] = pq->events[--pq->size];
    heapifyDown(pq, 0);
    return item;
}

// PriorityQueue init_queue(int maxSize) {
//     PriorityQueue ret; ret->events = (Event*) mallocPlus(maxSize * sizeof(Event)); ret->size = 0;
//     return ret;
// }