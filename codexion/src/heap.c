/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   heap.c                                             :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: rbriguet <rbriguet@student.42.fr>          +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/11/10 18:00:00 by rbriguet          #+#    #+#             */
/*   Updated: 2026/11/10 18:00:00 by rbriguet         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "codexion.h"

/* Priority: smallest key (0 in fifo, deadline in edf), then arrival
 * ticket, then coder id, so the order is always fully deterministic. */
static int	req_before(t_req *a, t_req *b)
{
	if (a->key != b->key)
		return (a->key < b->key);
	if (a->seq != b->seq)
		return (a->seq < b->seq);
	return (a->id < b->id);
}

static void	sift_up(t_heap *h, int i)
{
	t_req	tmp;

	while (i > 0 && req_before(&h->data[i], &h->data[(i - 1) / 2]))
	{
		tmp = h->data[i];
		h->data[i] = h->data[(i - 1) / 2];
		h->data[(i - 1) / 2] = tmp;
		i = (i - 1) / 2;
	}
}

static void	sift_down(t_heap *h, int i)
{
	int		best;
	t_req	tmp;

	while (1)
	{
		best = i;
		if (2 * i + 1 < h->size
			&& req_before(&h->data[2 * i + 1], &h->data[best]))
			best = 2 * i + 1;
		if (2 * i + 2 < h->size
			&& req_before(&h->data[2 * i + 2], &h->data[best]))
			best = 2 * i + 2;
		if (best == i)
			return ;
		tmp = h->data[i];
		h->data[i] = h->data[best];
		h->data[best] = tmp;
		i = best;
	}
}

void	heap_push(t_heap *h, t_req req)
{
	h->data[h->size] = req;
	h->size++;
	sift_up(h, h->size - 1);
}

/* Removes the request of coder id, wherever it is in the heap. */
void	heap_remove(t_heap *h, int id)
{
	int	i;

	i = 0;
	while (i < h->size && h->data[i].id != id)
		i++;
	if (i == h->size)
		return ;
	h->size--;
	h->data[i] = h->data[h->size];
	sift_down(h, i);
	sift_up(h, i);
}
