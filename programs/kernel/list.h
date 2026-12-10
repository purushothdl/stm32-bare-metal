#ifndef LIST_H
#define LIST_H

#include <stddef.h>
#include "baton.h"

/*
 * Circular doubly linked lists whose nodes live inside the things they link,
 * so nothing is allocated. A list is a head node; an empty one points at
 * itself. Not interrupt-safe: use inside a critical section or the tick.
 */

static inline void list_init(baton_node_t *head)
{
    head->prev = head;
    head->next = head;
    head->owner = NULL;
}

static inline int list_is_empty(const baton_node_t *head)
{
    return head->next == head;
}

/* pos may be the head, which means "at the back". */
static inline void list_insert_before(baton_node_t *pos, baton_node_t *n)
{
    n->prev = pos->prev;
    n->next = pos;
    pos->prev->next = n;
    pos->prev = n;
}

static inline void list_insert_tail(baton_node_t *head, baton_node_t *n)
{
    list_insert_before(head, n);
}

/* Needs no head: that is what the second pointer buys. */
static inline void list_remove(baton_node_t *n)
{
    n->prev->next = n->next;
    n->next->prev = n->prev;
    n->prev = NULL;
    n->next = NULL;
}

#endif
