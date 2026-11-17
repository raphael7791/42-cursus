/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   codexion.h                                         :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: rbriguet <rbriguet@student.42.fr>          +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/11/10 18:00:00 by rbriguet          #+#    #+#             */
/*   Updated: 2026/11/10 18:00:00 by rbriguet         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#ifndef CODEXION_H
# define CODEXION_H

# include <pthread.h>
# include <sys/time.h>

typedef struct s_sim	t_sim;

/* One request waiting in a dongle queue. Lower key wins, then lower seq.
 * The same request is pushed in both dongle queues of a coder. */
typedef struct s_req
{
	long	key;
	long	seq;
	int		id;
}	t_req;

/* Binary min-heap used as the priority queue of a dongle. */
typedef struct s_heap
{
	t_req	*data;
	int		size;
}	t_heap;

typedef struct s_dongle
{
	pthread_mutex_t	lock;
	t_heap			queue;
	long			free_at;
	int				taken;
}	t_dongle;

typedef struct s_coder
{
	int				id;
	int				compiles;
	int				wake;
	int				queued;
	long			last_compile;
	pthread_t		thread;
	pthread_mutex_t	lock;
	pthread_cond_t	cond;
	t_dongle		*left;
	t_dongle		*right;
	t_dongle		*far_left;
	t_dongle		*far_right;
	t_dongle		*hood[4];
	int				hood_size;
	t_sim			*sim;
}	t_coder;

typedef struct s_conf
{
	int		n;
	long	burnout;
	long	compile;
	long	debug;
	long	refactor;
	long	required;
	long	cooldown;
	int		edf;
}	t_conf;

struct s_sim
{
	t_conf			cf;
	long			start;
	int				stop;
	long			ticket;
	pthread_mutex_t	lock;
	pthread_t		monitor;
	t_coder			*coders;
	t_dongle		*dongles;
	int				dongles_ready;
	int				coders_ready;
};

int		parse_args(t_conf *cf, char **av);

int		init_sim(t_sim *sim);
void	cleanup_sim(t_sim *sim);

long	now_ms(void);
void	sleep_ms(t_sim *sim, long ms);
void	to_timespec(struct timespec *ts, long ms);

int		is_stopped(t_sim *sim);
void	log_state(t_coder *c, char *msg);
void	stop_sim(t_sim *sim, t_coder *burned);
void	wake_coder(t_coder *c);
long	next_ticket(t_sim *sim);

void	heap_push(t_heap *h, t_req req);
void	heap_remove(t_heap *h, int id);

void	enqueue(t_coder *c);
int		take_dongles(t_coder *c);
void	release_dongles(t_coder *c);
void	lock_hood(t_coder *c, int lock);
void	wait_event(t_coder *c, long until);

void	*coder_routine(void *arg);
void	*monitor_routine(void *arg);

#endif
