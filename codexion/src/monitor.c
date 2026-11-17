/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   monitor.c                                          :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: rbriguet <rbriguet@student.42.fr>          +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/11/10 18:00:00 by rbriguet          #+#    #+#             */
/*   Updated: 2026/11/10 18:00:00 by rbriguet         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "codexion.h"
#include <unistd.h>

/* Returns 1 if the coder burned out. Clears *done if it still has
 * compiles left to do. */
static int	check_coder(t_sim *sim, t_coder *c, int *done)
{
	long	last;
	int		count;

	pthread_mutex_lock(&c->lock);
	last = c->last_compile;
	count = c->compiles;
	pthread_mutex_unlock(&c->lock);
	if (count < sim->cf.required)
		*done = 0;
	if (now_ms() - last > sim->cf.burnout)
	{
		stop_sim(sim, c);
		return (1);
	}
	return (0);
}

void	*monitor_routine(void *arg)
{
	t_sim	*sim;
	int		i;
	int		done;

	sim = arg;
	while (!is_stopped(sim))
	{
		i = 0;
		done = 1;
		while (i < sim->cf.n)
		{
			if (check_coder(sim, &sim->coders[i], &done))
				return (NULL);
			i++;
		}
		if (done)
			stop_sim(sim, NULL);
		usleep(500);
	}
	return (NULL);
}
