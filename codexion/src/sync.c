/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   sync.c                                             :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: rbriguet <rbriguet@student.42.fr>          +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/11/10 18:00:00 by rbriguet          #+#    #+#             */
/*   Updated: 2026/11/10 18:00:00 by rbriguet         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "codexion.h"

/* Locks (or unlocks) every dongle we look at, always in increasing
 * address order: all threads use the same global order, no deadlock. */
void	lock_hood(t_coder *c, int lock)
{
	int	i;

	i = 0;
	while (i < c->hood_size)
	{
		if (lock)
			pthread_mutex_lock(&c->hood[i]->lock);
		else
			pthread_mutex_unlock(&c->hood[c->hood_size - 1 - i]->lock);
		i++;
	}
}

/* The wake flag is set under the coder's lock, so a signal sent between
 * its check of the dongles and its wait is never lost. */
void	wake_coder(t_coder *c)
{
	pthread_mutex_lock(&c->lock);
	c->wake = 1;
	pthread_cond_signal(&c->cond);
	pthread_mutex_unlock(&c->lock);
}

/* Sleeps until a neighbour releases a dongle, until (a cooldown end) is
 * reached or the simulation stops. Spurious wake-ups only cost a check. */
void	wait_event(t_coder *c, long until)
{
	struct timespec	ts;

	pthread_mutex_lock(&c->lock);
	if (!c->wake)
	{
		if (until > now_ms())
		{
			to_timespec(&ts, until);
			pthread_cond_timedwait(&c->cond, &c->lock, &ts);
		}
		else
			pthread_cond_wait(&c->cond, &c->lock);
	}
	c->wake = 0;
	pthread_mutex_unlock(&c->lock);
}

static void	dongle_release(t_dongle *d, long cooldown)
{
	pthread_mutex_lock(&d->lock);
	d->taken = 0;
	d->free_at = now_ms() + cooldown;
	pthread_mutex_unlock(&d->lock);
}

/* Only the two neighbours share our dongles, so only they are woken. */
void	release_dongles(t_coder *c)
{
	t_sim	*sim;
	int		i;

	sim = c->sim;
	i = c->id - 1;
	dongle_release(c->left, sim->cf.cooldown);
	dongle_release(c->right, sim->cf.cooldown);
	wake_coder(&sim->coders[(i + 1) % sim->cf.n]);
	wake_coder(&sim->coders[(i + sim->cf.n - 1) % sim->cf.n]);
}
