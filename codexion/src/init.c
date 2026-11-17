/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   init.c                                             :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: rbriguet <rbriguet@student.42.fr>          +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/11/10 18:00:00 by rbriguet          #+#    #+#             */
/*   Updated: 2026/11/10 18:00:00 by rbriguet         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "codexion.h"
#include <stdlib.h>
#include <string.h>

static int	init_dongles(t_sim *sim)
{
	t_dongle	*d;

	while (sim->dongles_ready < sim->cf.n)
	{
		d = &sim->dongles[sim->dongles_ready];
		d->queue.data = malloc(sizeof(t_req) * 2);
		if (!d->queue.data)
			return (0);
		if (pthread_mutex_init(&d->lock, NULL) != 0)
		{
			free(d->queue.data);
			return (0);
		}
		sim->dongles_ready++;
	}
	return (1);
}

/* Inserts d into the sorted hood, unless it is already there. */
static void	hood_add(t_coder *c, t_dongle *d)
{
	int	j;

	j = 0;
	while (j < c->hood_size)
	{
		if (c->hood[j] == d)
			return ;
		j++;
	}
	while (j > 0 && c->hood[j - 1] > d)
	{
		c->hood[j] = c->hood[j - 1];
		j--;
	}
	c->hood[j] = d;
	c->hood_size++;
}

/* Coder i uses dongles i (left) and i + 1 (right). hood = our two
 * dongles plus each neighbour's other dongle, sorted by address without
 * duplicates (n < 4 makes some of them identical). */
static void	set_hood(t_coder *c, t_dongle *d, int i, int n)
{
	c->left = &d[i];
	c->right = &d[(i + 1) % n];
	c->far_left = &d[(i + n - 1) % n];
	c->far_right = &d[(i + 2) % n];
	hood_add(c, c->far_left);
	hood_add(c, c->left);
	hood_add(c, c->right);
	hood_add(c, c->far_right);
}

static int	init_coders(t_sim *sim)
{
	t_coder	*c;

	while (sim->coders_ready < sim->cf.n)
	{
		c = &sim->coders[sim->coders_ready];
		c->id = sim->coders_ready + 1;
		c->sim = sim;
		set_hood(c, sim->dongles, sim->coders_ready, sim->cf.n);
		if (pthread_mutex_init(&c->lock, NULL) != 0)
			return (0);
		if (pthread_cond_init(&c->cond, NULL) != 0)
		{
			pthread_mutex_destroy(&c->lock);
			return (0);
		}
		sim->coders_ready++;
	}
	return (1);
}

int	init_sim(t_sim *sim)
{
	if (pthread_mutex_init(&sim->lock, NULL) != 0)
		return (0);
	sim->dongles = malloc(sizeof(t_dongle) * sim->cf.n);
	sim->coders = malloc(sizeof(t_coder) * sim->cf.n);
	if (!sim->dongles || !sim->coders)
		return (0);
	memset(sim->dongles, 0, sizeof(t_dongle) * sim->cf.n);
	memset(sim->coders, 0, sizeof(t_coder) * sim->cf.n);
	return (init_dongles(sim) && init_coders(sim));
}
