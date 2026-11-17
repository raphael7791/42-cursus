/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   dongle.c                                           :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: rbriguet <rbriguet@student.42.fr>          +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/11/10 18:00:00 by rbriguet          #+#    #+#             */
/*   Updated: 2026/11/10 18:00:00 by rbriguet         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "codexion.h"

/* Puts the same request in both queues. Requests are totally ordered
 * (deadline or ticket, then ticket), so the most urgent coder is first
 * in both of its queues. */
void	enqueue(t_coder *c)
{
	t_req	req;

	req.id = c->id;
	req.seq = next_ticket(c->sim);
	req.key = 0;
	if (c->sim->cf.edf)
		req.key = c->last_compile + c->sim->cf.burnout;
	lock_hood(c, 1);
	heap_push(&c->left->queue, req);
	heap_push(&c->right->queue, req);
	lock_hood(c, 0);
}

static int	is_free(t_dongle *d, long now)
{
	return (!d->taken && now >= d->free_at);
}

/* mine is shared with neighbour Y, whose other dongle is other. If Y is
 * ahead of us on both its dongles, we may only borrow mine if we give it
 * back (cooldown included) before Y could get other anyway: Y is never
 * delayed. If Y waits behind someone else on other, it cannot start yet. */
static int	blocked_by(t_coder *c, t_dongle *mine, t_dongle *other, long now)
{
	int	y;

	y = mine->queue.data[0].id;
	if (y == c->id || other->queue.data[0].id != y)
		return (0);
	return (now + c->sim->cf.compile + c->sim->cf.cooldown > other->free_at);
}

/* Takes both dongles at once or none (no hold-and-wait). While a dongle
 * is taken, free_at holds its predicted release + cooldown. */
static int	try_take(t_coder *c, long *until)
{
	long	now;
	int		ok;

	lock_hood(c, 1);
	now = now_ms();
	ok = is_free(c->left, now) && is_free(c->right, now)
		&& !blocked_by(c, c->left, c->far_left, now)
		&& !blocked_by(c, c->right, c->far_right, now);
	if (ok)
	{
		heap_remove(&c->left->queue, c->id);
		heap_remove(&c->right->queue, c->id);
		c->left->taken = 1;
		c->right->taken = 1;
		c->left->free_at = now + c->sim->cf.compile + c->sim->cf.cooldown;
		c->right->free_at = c->left->free_at;
	}
	*until = c->left->free_at;
	if (c->right->free_at > *until)
		*until = c->right->free_at;
	lock_hood(c, 0);
	return (ok);
}

/* A lone coder has a single dongle: it can never compile and simply
 * waits for the monitor to declare its burnout. */
int	take_dongles(t_coder *c)
{
	long	until;

	if (c->left == c->right)
	{
		log_state(c, "has taken a dongle");
		while (!is_stopped(c->sim))
			wait_event(c, 0);
		return (0);
	}
	if (!c->queued)
		enqueue(c);
	c->queued = 0;
	while (!is_stopped(c->sim))
	{
		if (try_take(c, &until))
		{
			log_state(c, "has taken a dongle");
			log_state(c, "has taken a dongle");
			return (1);
		}
		wait_event(c, until);
	}
	return (0);
}
