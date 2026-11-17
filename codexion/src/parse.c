/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   parse.c                                            :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: rbriguet <rbriguet@student.42.fr>          +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/11/10 18:00:00 by rbriguet          #+#    #+#             */
/*   Updated: 2026/11/10 18:00:00 by rbriguet         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "codexion.h"
#include <limits.h>
#include <string.h>

/* Accepts only [+]digits, rejects empty strings, signs '-' and overflow. */
static int	parse_num(char *s, long *out)
{
	long	v;
	int		i;

	i = 0;
	v = 0;
	if (s[i] == '+')
		i++;
	if (!s[i])
		return (0);
	while (s[i])
	{
		if (s[i] < '0' || s[i] > '9')
			return (0);
		v = v * 10 + (s[i] - '0');
		if (v > INT_MAX)
			return (0);
		i++;
	}
	*out = v;
	return (1);
}

static int	parse_scheduler(t_conf *cf, char *s)
{
	if (strcmp(s, "fifo") == 0)
		cf->edf = 0;
	else if (strcmp(s, "edf") == 0)
		cf->edf = 1;
	else
		return (0);
	return (1);
}

int	parse_args(t_conf *cf, char **av)
{
	long	v[7];
	int		i;

	i = 0;
	while (i < 7)
	{
		if (!parse_num(av[i + 1], &v[i]))
			return (0);
		i++;
	}
	if (v[0] < 1)
		return (0);
	cf->n = (int)v[0];
	cf->burnout = v[1];
	cf->compile = v[2];
	cf->debug = v[3];
	cf->refactor = v[4];
	cf->required = v[5];
	cf->cooldown = v[6];
	return (parse_scheduler(cf, av[8]));
}
