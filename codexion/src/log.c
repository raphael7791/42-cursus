/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   log.c                                              :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: rbriguet <rbriguet@student.42.fr>          +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/11/10 18:00:00 by rbriguet          #+#    #+#             */
/*   Updated: 2026/11/10 18:00:00 by rbriguet         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "codexion.h"
#include <stdio.h>

int	is_stopped(t_sim *sim)
{
	int	stop;

	pthread_mutex_lock(&sim->lock);
	stop = sim->stop;
	pthread_mutex_unlock(&sim->lock);
	return (stop);
}

/* Global arrival counter: gives FIFO order and the EDF tie-breaker. */
long	next_ticket(t_sim *sim)
{
	long	ticket;

	pthread_mutex_lock(&sim->lock);
	ticket = sim->ticket++;
	pthread_mutex_unlock(&sim->lock);
	return (ticket);
}

/* sim->lock guards both stdout and the stop flag: nothing prints after
 * the burnout line and two lines can never interleave. */
void	log_state(t_coder *c, char *msg)
{
	t_sim	*sim;

	sim = c->sim;
	pthread_mutex_lock(&sim->lock);
	if (!sim->stop)
		printf("%ld %d %s\n", now_ms() - sim->start, c->id, msg);
	pthread_mutex_unlock(&sim->lock);
}

/* Wakes every waiting coder so they can see the stop flag. */
void	stop_sim(t_sim *sim, t_coder *burned)
{
	int	i;

	pthread_mutex_lock(&sim->lock);
	if (!sim->stop && burned)
		printf("%ld %d burned out\n", now_ms() - sim->start, burned->id);
	sim->stop = 1;
	pthread_mutex_unlock(&sim->lock);
	i = 0;
	while (i < sim->cf.n)
	{
		wake_coder(&sim->coders[i]);
		i++;
	}
}
