*This project has been created as part of the 42 curriculum by rbriguet.*

# Codexion

## Description

Codexion is a concurrency simulation written in C with POSIX threads, based on the
classic *dining philosophers* problem. `number_of_coders` coders sit around a circular
table with one USB dongle between each pair of neighbours. To compile, a coder needs
**both** of its dongles at the same time. Each coder loops through
**compile → debug → refactor**. A coder who has not *started* compiling within
`time_to_burnout` ms burns out, and that ends the simulation.

The project has to address:

- **mutual exclusion**: a dongle is used by one coder at a time,
- **cooldown**: a released dongle stays unavailable for `dongle_cooldown` ms,
- **fair arbitration**: when coders compete for a dongle, the `fifo` or `edf` scheduler decides who gets it, using a hand-written priority queue (binary heap),
- **liveness**: no deadlock, and no starvation under `edf` when the parameters are feasible,
- **precise monitoring**: a burnout is logged less than 10 ms after it happens,
- **serialized logs**: two messages never mix on one line.

## Instructions

```sh
make            # builds ./codexion (cc -Wall -Wextra -Werror -pthread)
./codexion number_of_coders time_to_burnout time_to_compile time_to_debug \
           time_to_refactor number_of_compiles_required dongle_cooldown fifo|edf
```

Every argument is mandatory. Numbers must be plain digits (no sign, no spaces) that fit in an `int`,
`number_of_coders` must be at least 1, and the scheduler must be exactly `fifo` or `edf`.
Any other input prints a usage message and exits with status 1.

Examples:

```sh
./codexion 5 800 200 100 100 7 0 edf     # nobody burns out, stops after 7 compiles each
./codexion 4 410 200 100 100 10 0 fifo   # tight but feasible
./codexion 4 310 200 100 100 10 0 edf    # infeasible: a coder burns out at ~310 ms
./codexion 1 800 200 100 100 5 0 fifo    # one dongle only: the coder burns out at ~800 ms
```

Other rules: `clean`, `fclean`, `re`.

## Blocking cases handled

**Deadlock (Coffman conditions).** A deadlock needs all four Coffman conditions:
mutual exclusion, hold and wait, no preemption and circular wait. This solution removes
two of them:

- *Hold and wait*: a coder takes **both dongles in one atomic step** (`try_take`),
  or neither. It never holds one dongle while it waits for the other.
- *Circular wait on mutexes*: when a coder must lock several dongle mutexes, it locks
  them in increasing address order (`lock_hood`). Every thread follows the same global
  order, so no cycle of threads waiting on each other's mutexes can form.

**Starvation.** Each request carries a key: its arrival ticket with `fifo`, or its
deadline `last_compile_start + time_to_burnout` with `edf`. Ties are broken by the
ticket, then by the coder id. The same request goes into both dongle queues, and the
order is total, so the most urgent coder is always first in both of its queues. A
less urgent coder can use free dongles ahead of it only if it will return them,
cooldown included, before the urgent coder could have used them anyway (that
dongle's `free_at`). This is called **backfilling**: it keeps neighbours working in
parallel without ever delaying the coder in front.

**Deterministic start.** At t=0 every deadline is equal, so arrival order decides. Before
any thread starts, the main thread queues the first requests: odd coders first, then even
ones. This avoids a start order that depends on thread timing. For example, with 6 coders
a bad start order can produce the groups {1,4}, {2,5}, {3,6}, i.e. 3 waves instead of 2.

**Cooldown.** A released dongle stores `free_at = release_time + dongle_cooldown`.
While a dongle is held, `free_at` holds its predicted release time plus the cooldown.
A coder that only waits for a cooldown to end uses `pthread_cond_timedwait` with that
deadline instead of polling.

**Single coder.** With one coder there is only one dongle, so compiling is impossible.
The coder takes the dongle, logs it, waits, and the monitor reports the burnout.

**Precise burnout detection.** A separate monitor thread scans every coder every
0.5 ms. Under each coder's mutex, it compares `now - last_compile_start` with
`time_to_burnout`, so the burnout is logged within about 1 ms.

**Log serialization and end of simulation.** One mutex (`sim->lock`) protects both
`stdout` and the `stop` flag. A coder prints only if `stop` is still 0. The monitor
sets `stop` and prints the burnout line in the same critical section, so no line can
appear after `burned out`.

**Clean shutdown.** `stop_sim` wakes every coder through its condition variable. All
sleeps (`sleep_ms`) wake up every 0.5 ms to check `stop`, so every thread exits
quickly and is joined. All memory is freed, and every mutex and condition variable is
destroyed.

## Thread synchronization mechanisms

| Primitive | Protects / role |
|---|---|
| `t_dongle.lock` (`pthread_mutex_t`) | the dongle's state: `taken`, `free_at`, and its priority queue (heap) |
| `t_coder.lock` (`pthread_mutex_t`) | `last_compile`, `compiles` (read by the monitor), and the `wake` flag |
| `t_coder.cond` (`pthread_cond_t`) | where a coder sleeps while it cannot take its dongles |
| `t_sim.lock` (`pthread_mutex_t`) | `stdout`, the `stop` flag, and the global ticket counter |

**Coder ↔ coder.** A coder that cannot take its dongles sleeps on its own condition
variable. A coder that releases dongles sets the `wake` flag of its two neighbours
(the only coders that share those dongles) and signals them. The flag is set under the
neighbour's mutex. So if the signal arrives between the neighbour's check of the
dongles and its call to `pthread_cond_wait`, it is not lost: the neighbour sees
`wake == 1` and does not go to sleep.

**Coder ↔ monitor.** The monitor reads `last_compile` and `compiles` under the coder's
mutex, which prevents torn reads and data races. When it stops the simulation, it sets
`stop` under `sim->lock`, then wakes every coder.

**Lock ordering.** A thread never holds a coder mutex while it waits for a dongle
mutex. Dongle mutexes are always locked in increasing address order, and `sim->lock`
is only taken last, for a few instructions. Because the lock graph has no cycle,
deadlocks are impossible.

**Example of a prevented race.** Without `dongle.lock`, two neighbours could both see
`taken == 0` and take the same dongle. With the lock, the check and the update
(`taken = 1`) form a single critical section.

## Resources

- `man pthread_mutex_lock`, `man pthread_cond_wait`, `man pthread_cond_timedwait`
- *Operating System Concepts* (Silberschatz), chapters on synchronization and deadlocks (Coffman conditions)
- Dijkstra's dining philosophers problem: https://en.wikipedia.org/wiki/Dining_philosophers_problem
- Earliest Deadline First scheduling: https://en.wikipedia.org/wiki/Earliest_deadline_first_scheduling
- Binary heap: https://en.wikipedia.org/wiki/Binary_heap
- *The Little Book of Semaphores*, Allen B. Downey

**Use of AI.** An AI assistant (Claude) helped explain the subject, propose an
architecture, write a reference implementation, and debug two concurrency bugs found
during testing (a lock-ordering deadlock and a duplicate lock in the neighbourhood
array). I then reviewed, tested and studied every part of the code, so I can explain
it during the defense.
