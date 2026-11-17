/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   coder.c                                            :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: rbriguet <rbriguet@student.42.fr>          +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/11/10 18:00:00 by rbriguet          #+#    #+#             */
/*   Updated: 2026/11/10 18:00:00 by rbriguet         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "codexion.h"

static void	compile(t_coder *c)
{
	pthread_mutex_lock(&c->lock);
	c->last_compile = now_ms();
	pthread_mutex_unlock(&c->lock);
	log_state(c, "is compiling");
	sleep_ms(c->sim, c->sim->cf.compile);
	pthread_mutex_lock(&c->lock);
	c->compiles++;
	pthread_mutex_unlock(&c->lock);
	release_dongles(c);
}

void	*coder_routine(void *arg)
{
	t_coder	*c;

	c = arg;
	while (!is_stopped(c->sim))
	{
		if (!take_dongles(c))
			break ;
		compile(c);
		log_state(c, "is debugging");
		sleep_ms(c->sim, c->sim->cf.debug);
		log_state(c, "is refactoring");
		sleep_ms(c->sim, c->sim->cf.refactor);
	}
	return (NULL);
}
