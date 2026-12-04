#ifndef KERNEL_LIST_H
#define KERNEL_LIST_H

#include <stddef.h>

/*
 * A circular doubly linked list whose nodes live INSIDE the things they link
 * (an intrusive list): no memory is allocated, ever.
 *
 * Contract: a list is a head node that holds no item, plus the nodes after
 * it. An empty list is a head pointing at itself. Every node has an owner
 * pointer back to the thing that contains it, so a node found in a list leads
 * to its task. A node is in at most one list at a time. Nothing here is
 * interrupt-safe: the caller must be in a critical section or in the tick.
 */

typedef struct node {
    struct node *prev;
    struct node *next;
    void *owner;                        /* the task this node belongs to */
} node_t;

static inline void list_init(node_t *head)
{
    head->prev = head;
    head->next = head;
    head->owner = NULL;
}

static inline int list_is_empty(const node_t *head)
{
    return head->next == head;
}

/* Put n just before pos. pos may be a node in the list, or the head itself,
   which means "at the back". */
static inline void list_insert_before(node_t *pos, node_t *n)
{
    n->prev = pos->prev;
    n->next = pos;
    pos->prev->next = n;
    pos->prev = n;
}

/* Put n at the back, just before the head. */
static inline void list_insert_tail(node_t *head, node_t *n)
{
    list_insert_before(head, n);
}

/* Unlink n from whatever list it is in. Needs no head: that is the point of
   the second pointer. */
static inline void list_remove(node_t *n)
{
    n->prev->next = n->next;
    n->next->prev = n->prev;
    n->prev = NULL;
    n->next = NULL;
}

#endif
