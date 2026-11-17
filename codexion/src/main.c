/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   main.c                                             :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: rbriguet <rbriguet@student.42.fr>          +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/11/10 18:00:00 by rbriguet          #+#    #+#             */
/*   Updated: 2026/11/10 18:00:00 by rbriguet         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "codexion.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void	cleanup_sim(t_sim *sim)
{
	int	i;

	i = 0;
	while (i < sim->dongles_ready)
	{
		pthread_mutex_destroy(&sim->dongles[i].lock);
		free(sim->dongles[i].queue.data);
		i++;
	}
	i = 0;
	while (i < sim->coders_ready)
	{
		pthread_mutex_destroy(&sim->coders[i].lock);
		pthread_cond_destroy(&sim->coders[i].cond);
		i++;
	}
	free(sim->dongles);
	free(sim->coders);
	pthread_mutex_destroy(&sim->lock);
}

static void	join_all(t_sim *sim, int created, int monitor_ok)
{
	int	i;

	if (!monitor_ok || created < sim->cf.n)
		stop_sim(sim, NULL);
	if (monitor_ok)
		pthread_join(sim->monitor, NULL);
	i = 0;
	while (i < created)
	{
		pthread_join(sim->coders[i].thread, NULL);
		i++;
	}
}

/* First requests are queued here, before any thread runs: odd coders
 * first, then even ones. The initial order no longer depends on thread
 * start-up timing, and with an even n every other coder starts at once. */
static void	queue_first_requests(t_sim *sim)
{
	int	i;

	i = 0;
	while (i < sim->cf.n)
	{
		sim->coders[i].last_compile = sim->start;
		i++;
	}
	if (sim->cf.n < 2)
		return ;
	i = 0;
	while (i < sim->cf.n)
	{
		enqueue(&sim->coders[i]);
		sim->coders[i].queued = 1;
		i += 2;
	}
	i = 1;
	while (i < sim->cf.n)
	{
		enqueue(&sim->coders[i]);
		sim->coders[i].queued = 1;
		i += 2;
	}
}

static void	run_sim(t_sim *sim)
{
	int	i;
	int	monitor_ok;

	sim->start = now_ms();
	queue_first_requests(sim);
	i = 0;
	while (i < sim->cf.n)
	{
		if (pthread_create(&sim->coders[i].thread, NULL,
				coder_routine, &sim->coders[i]) != 0)
			break ;
		i++;
	}
	monitor_ok = (pthread_create(&sim->monitor, NULL,
				monitor_routine, sim) == 0);
	join_all(sim, i, monitor_ok);
}

int	main(int ac, char **av)
{
	t_sim	sim;

	memset(&sim, 0, sizeof(sim));
	if (ac != 9 || !parse_args(&sim.cf, av))
	{
		fprintf(stderr, "Usage: %s number_of_coders time_to_burnout "
			"time_to_compile time_to_debug time_to_refactor "
			"number_of_compiles_required dongle_cooldown fifo|edf\n", av[0]);
		return (1);
	}
	if (!init_sim(&sim))
	{
		fprintf(stderr, "Error: initialization failed\n");
		cleanup_sim(&sim);
		return (1);
	}
	run_sim(&sim);
	cleanup_sim(&sim);
	return (0);
}
