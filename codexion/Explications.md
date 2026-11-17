# Codexion : explications (FR)

## 1. Le projet en une phrase

C'est le problème des **philosophes** de Dijkstra, rhabillé : des coders (threads) assis en
cercle, un dongle USB (une fourchette) entre chaque paire de voisins. Pour compiler (manger),
il faut **les deux** dongles. On ajoute trois contraintes : un **cooldown** sur les dongles,
un **ordonnanceur** (`fifo` ou `edf`) avec une **file de priorité (tas binaire) codée à la
main**, et un **thread moniteur** qui détecte le burnout à 10 ms près.

## 2. Ce que demande le sujet (checklist)

| Exigence | Où dans le code |
|---|---|
| 8 arguments obligatoires, rejet des négatifs, non-entiers, scheduler ≠ fifo/edf | `parse.c` |
| Pas de variable globale | tout est dans `t_sim`, passé par pointeur |
| 1 thread par coder (`pthread_create`) | `main.c: run_sim` |
| 1 dongle entre chaque paire (1 seul si 1 coder) | `init.c: set_hood` (`left = d[i]`, `right = d[(i+1)%n]`) |
| Un mutex par dongle | `t_dongle.lock` |
| Cooldown après libération | `free_at = now + cooldown` dans `sync.c: dongle_release` |
| Arbitrage fifo / edf + départage déterministe | `heap.c: req_before` (clé, puis ticket, puis id) |
| Tas binaire maison | `heap.c` (`heap_push`, `heap_remove`, `sift_up/down`) |
| Thread moniteur, log de burnout < 10 ms | `monitor.c` (vérifie toutes les 0,5 ms) |
| Logs jamais mélangés | `log.c`, un mutex autour de `printf` |
| Arrêt : burnout OU tout le monde a compilé N fois | `monitor.c` |
| Pas de fuite, pas de crash | `cleanup_sim` dans `main.c` |
| README avec sections spéciales | `README.md` |

Format des logs : `timestamp id message`, avec `has taken a dongle`, `is compiling`,
`is debugging`, `is refactoring` et `burned out`.

## 3. Architecture des fichiers

```
src/codexion.h   structures + prototypes
src/main.c       main, création/join des threads, cleanup
src/parse.c      validation des arguments
src/init.c       allocation, mutex/cond, voisinage de chaque coder
src/time.c       now_ms, sleep_ms (sleep « interruptible »), conversion timespec
src/log.c        is_stopped, ticket global, log_state, stop_sim
src/heap.c       la file de priorité
src/dongle.c     prise des dongles (le cœur du projet)
src/sync.c       verrouillage ordonné, réveil/attente, libération
src/coder.c      boucle d'un coder : take → compile → release → debug → refactor
src/monitor.c    détection burnout / fin
```

## 4. Les structures

- **`t_dongle`** : `lock` (mutex), `queue` (tas des demandes), `taken` (pris ou non), `free_at`
  (date à partir de laquelle il redevient utilisable, cooldown compris).
- **`t_coder`** : `id`, `compiles`, `last_compile`, `lock` + `cond` + `wake` (pour dormir et
  être réveillé), `left`/`right` (ses dongles), `far_left`/`far_right` (l'autre dongle de chaque
  voisin), `hood[]` (ces 2 à 4 dongles triés par adresse).
- **`t_sim`** : la config, `start`, `stop`, `ticket`, `lock` (stdout + stop), les tableaux.

## 5. Comment un coder prend ses dongles (`dongle.c`)

1. **`enqueue`** : on crée une demande `{key, seq, id}` et on la pousse **dans les deux files**
   (la même demande dans chacune).
   - `seq` = ticket global croissant, c'est-à-dire l'ordre d'arrivée.
   - `key` = 0 en fifo, donc seul `seq` compte : premier arrivé, premier servi.
   - `key` = `last_compile + time_to_burnout` en edf : l'échéance la plus proche passe d'abord.
2. **`try_take`** : on verrouille le voisinage, puis on prend les **deux dongles d'un coup**
   seulement si :
   - ils sont tous les deux libres et refroidis (`is_free`),
   - et on ne retarde pas un voisin plus prioritaire (`blocked_by`, voir plus bas).
3. Sinon on dort (`wait_event`) jusqu'à ce qu'un voisin libère un dongle, ou jusqu'à la fin
   du cooldown (`pthread_cond_timedwait`), puis on réessaie.

### Pourquoi « les deux d'un coup » ?

Si on prend le gauche puis qu'on attend le droit, on **garde une ressource en attendant**
(hold and wait). C'est une des 4 conditions de Coffman pour un interblocage, et ça gâche
du parallélisme : le dongle gauche reste bloqué pour rien. La première version faisait ça,
et en `edf` des coders mouraient alors que les paramètres étaient faisables.

### La règle `blocked_by` (le « backfilling »)

Ma première idée était trop stricte : ne prendre que si l'on est **en tête des deux files**.
Ça sérialise tout. Avec 5 coders arrivés dans l'ordre 1, 2, 3, 4, 5, seul le coder 1 est
en tête partout. Les autres attendent en chaîne et un seul compile à la fois.

La solution vient des ordonnanceurs de supercalculateurs (*EASY backfilling*) : un coder
moins prioritaire **peut emprunter** un dongle partagé avec un voisin Y plus prioritaire,
**à condition de le rendre (cooldown compris) avant que Y puisse de toute façon s'en servir**,
c'est-à-dire avant `free_at` de l'autre dongle de Y. Y n'est donc jamais retardé, et on
garde le parallélisme. Si Y n'est même pas en tête sur son autre dongle, il attend quelqu'un
d'autre, et on peut emprunter.

**Pourquoi il n'y a pas de famine** : l'ordre des demandes est total et identique dans toutes
les files. La demande la plus urgente R est donc en tête de ses deux files. Personne ne peut
lui prendre un dongle libre, et on ne lui emprunte un dongle que s'il revient à temps.
R est servi au plus tard quand ses dongles occupés sont libérés et refroidis, soit
environ `time_to_compile + dongle_cooldown`. Ensuite c'est le tour de la suivante, et ainsi de
suite.

### Le démarrage (`queue_first_requests` dans `main.c`)

Au départ, toutes les deadlines sont égales, donc c'est le ticket qui décide. Si les tickets
dépendent de l'ordre de lancement des threads (aléatoire), on peut obtenir avec 6 coders
les groupes {1,4}, {2,5}, {3,6} : 3 vagues au lieu de 2, ce qui suffit à tuer quelqu'un
dans un cas serré comme `6 500 150 50 50 x 20`. Le thread principal met donc les premières
demandes en file **avant** de lancer les threads : impairs d'abord, puis pairs. C'est
l'équivalent « file d'attente » de l'astuce classique « les philosophes pairs attendent un
peu », mais déterministe, sans `usleep`.

## 6. Pourquoi il n'y a pas de deadlock sur les mutex (`lock_hood`)

`try_take` doit lire jusqu'à 4 dongles : les siens et l'autre dongle de chaque voisin. Il les
verrouille **toujours dans l'ordre croissant d'adresse**. Si tout le monde suit le même
ordre, aucun cycle « A attend B qui attend A » n'est possible.

Deux bugs trouvés en testant, à connaître pour la soutenance :
- `enqueue` verrouillait `left` puis `right`. Pour le dernier coder, `left = d[n-1]` et
  `right = d[0]`, donc l'ordre était inversé, et ça faisait un **deadlock réel**
  (diagnostiqué avec `sample <pid>` sur macOS).
- `set_hood` déduplique les dongles (pour n < 4, certains coïncident). Une version décalait
  les éléments avant de détecter le doublon, si bien qu'un mutex était **verrouillé deux fois**.

## 7. Réveils sans perte (`wake_coder` / `wait_event`)

Problème classique : je vérifie les dongles, ça échoue, et *juste avant* que je m'endorme le
voisin libère et me signale. Le signal est perdu et je dors pour toujours.

Solution : un drapeau `wake` protégé par le mutex du coder. Le voisin met `wake = 1` puis
fait `signal`. Moi, sous le même mutex, je ne m'endors que si `wake == 0`, et je le remets à 0
en me réveillant. Un réveil spurious ne coûte qu'une vérification de plus.

## 8. Le moniteur et l'arrêt

- Toutes les 0,5 ms, pour chaque coder, il lit `last_compile` et `compiles` sous `coder->lock`.
- Si `now - last_compile > time_to_burnout`, il appelle `stop_sim(sim, coder)`, qui fait :
  `stop = 1` et l'affichage de `burned out` **dans la même section critique** que les logs.
  Aucun message ne peut donc sortir après.
- Si tout le monde a `compiles >= required`, il appelle `stop_sim(sim, NULL)` (pas de message).
- `stop_sim` réveille tous les coders. Les `sleep_ms` vérifient `stop` toutes les 0,5 ms, donc
  tous les threads sortent vite et sont `join`.

`compiles` est incrémenté à la **fin** de la compilation (« a compilé N fois »).

## 9. Tester

```sh
make
./codexion 1 800 200 100 100 5 0 fifo     # burnout ~800 (un seul dongle)
./codexion 5 800 200 100 100 7 0 edf      # personne ne meurt
./codexion 4 410 200 100 100 10 0 fifo    # juste mais faisable
./codexion 4 310 200 100 100 10 0 edf     # impossible : burnout ~310
./codexion 3 650 200 0 0 10 0 edf         # 3 coders : un seul compile à la fois
./codexion 200 800 200 100 100 5 0 edf    # beaucoup de threads
./codexion 5 900 200 100 100 10 50 fifo   # avec cooldown
./codexion 4 800 200 100 -5 3 0 fifo      # erreur
./codexion 4 800 200 100 100 3 0 rr       # erreur
leaks --atExit -- ./codexion 4 410 200 100 100 3 0 edf   # fuites (macOS)
```

Pour savoir si des paramètres sont faisables : avec n coders, au plus ⌊n/2⌋ compilent en
même temps. Il faut donc grosso modo `time_to_burnout` ≥ `time_to_compile × ⌈n / ⌊n/2⌋⌉`,
plus le cooldown. Pour n impair (3, 5…), c'est plus serré qu'il n'y paraît.

## 10. Questions probables en soutenance

- *Pourquoi un mutex par dongle ?* Pour que tester `taken == 0` et faire `taken = 1` soient
  atomiques, sinon deux voisins pourraient prendre le même dongle.
- *Les 4 conditions de Coffman ?* Exclusion mutuelle, hold and wait, pas de préemption,
  attente circulaire. On casse **hold and wait** (prise atomique des deux dongles) et
  **l'attente circulaire** (ordre global des mutex).
- *Différence fifo / edf ?* Fifo trie par ticket d'arrivée. Edf trie par
  `last_compile + time_to_burnout`. Départage : ticket puis id, ce qui rend l'ordre déterministe.
- *Pourquoi un tas ?* Insertion et retrait en O(log n), et minimum en O(1). Ici chaque file a
  au plus 2 demandes (un dongle n'est partagé que par 2 coders), mais le sujet impose le tas.
- *Comment tu garantis les 10 ms ?* Le moniteur vérifie toutes les 0,5 ms, et le log de burnout
  est fait directement par le moniteur.
- *Pourquoi le message de burnout est-il le dernier ?* Le flag `stop` et `printf` partagent le
  même mutex.
- *Un coder seul ?* Il n'y a qu'un dongle : il le prend, ne peut jamais compiler et meurt.

### Idées de « recode » qu'on peut te demander

- Ajouter un message (ex. `X is waiting`) : un `log_state` avant `wait_event`.
- Changer le départage edf (ex. id avant ticket) : `req_before` dans `heap.c`.
- Afficher le nombre de compilations à la fin : boucle sur `coders[i].compiles` après le join.
- Compter `compiles` au début de la compilation plutôt qu'à la fin : déplacer le `compiles++`.

## 11. Lire `codexion.h` pas à pas

Le fichier se lit **du plus petit au plus gros** : chaque structure sert de brique à la suivante.

### L'image du projet

Des **codeurs** sont assis en rond. Entre deux voisins, il y a un **dongle**. Pour compiler, un
codeur doit tenir **2 dongles** (gauche et droite). S'il ne compile pas pendant trop longtemps,
il fait un **burnout**.

```
        Codeur 1
   D1              D2
Codeur 4        Codeur 2
   D4              D3
        Codeur 3
```

### Le début du fichier

- `#ifndef CODEXION_H` / `# define CODEXION_H` : c'est l'**include guard**. `#include` fait un
  copier-coller du fichier. La première fois, on pose le « panneau » `CODEXION_H` et on lit le
  fichier. La deuxième fois, le panneau existe déjà, donc on saute tout. Ça évite les erreurs
  de type « redefinition of struct ».
- `<pthread.h>` : les threads (`pthread_create`, `pthread_join`), les mutex (verrous) et les
  conditions (sonnettes).
- `<sys/time.h>` : `gettimeofday`, pour lire l'heure à la microseconde près.
- L'espace dans `# include` est imposé par la Norme (on indente à l'intérieur d'un `#ifndef`).

### 0. `typedef struct s_sim t_sim;`

C'est une **annonce** : « `t_sim` existera, je la décris plus bas ». `t_coder` contient un
`t_sim *sim` alors que `t_sim` n'est décrite qu'à la fin. Sans cette annonce, le compilateur
ne la connaîtrait pas encore.

### Rappel sur la syntaxe d'une `struct`

```c
typedef struct s_req   // la fiche s'appelle "s_req"
{
	long	key;       // en C, on donne le type de chaque case
	long	seq;
	int		id;
}	t_req;             // typedef : surnom court "t_req" au lieu de "struct s_req"
```

C'est l'équivalent d'une petite classe Python qui ne contient que des données. On accède aux
cases avec `.` (`r.id = 3;`), ou avec `->` quand on a un pointeur (`c->id`).
Convention 42 : `s_` = struct, `t_` = type.

### 1. `t_conf` : les réglages

| Champ | Rôle |
|---|---|
| `n` | nombre de codeurs |
| `burnout` | temps max sans compiler avant de mourir |
| `compile`, `debug`, `refactor` | durée de chaque étape |
| `required` | nombre de compilations pour finir |
| `cooldown` | repos d'un dongle après usage |
| `edf` | 1 = mode EDF, 0 = mode FIFO |

Elle est remplie une seule fois par `parse.c`, puis ne bouge plus.

### 2. `t_req` : un ticket d'attente

- `id` : **qui** demande (le numéro du codeur).
- `seq` : **numéro d'arrivée**, comme le ticket à la boulangerie.
- `key` : **urgence**. Elle vaut `0` en FIFO. En EDF, c'est l'heure de mort du codeur
  (`last_compile + burnout`).

Ordre de priorité (`req_before`) : plus petite `key`, puis plus petit `seq`, puis plus petit `id`.

Exemple en EDF :

| Codeur | `key` | `seq` |
|---|---|---|
| 1 | 500 | 1 |
| 2 | 300 | 2 |
| 3 | 300 | 3 |

L'ordre est **2, puis 3, puis 1**. Les codeurs 2 et 3 sont plus urgents que le 1, et le 2 est
arrivé avant le 3. En FIFO, toutes les `key` valent `0`, donc c'est premier arrivé, premier servi.

### 3. `t_heap` : la file d'attente

- `data` : un tableau de tickets `t_req`.
- `size` : combien il y en a.

C'est un **tas** (heap) : le ticket le plus prioritaire est toujours en `data[0]`.

### 4. `t_dongle` : un dongle

| Champ | Rôle |
|---|---|
| `lock` | verrou : un seul thread touche ce dongle à la fois |
| `queue` | la file des codeurs qui l'attendent |
| `free_at` | heure à partir de laquelle il redevient libre (cooldown compris) |
| `taken` | 1 = tenu par quelqu'un, 0 = libre |

### 5. `t_coder` : un codeur (un thread)

Ses champs se rangent en 4 groupes.

**Son état**
- `id` : son numéro (à partir de 1).
- `compiles` : combien de fois il a compilé.
- `last_compile` : heure de sa dernière compilation (le moniteur s'en sert pour le burnout).
- `queued` : 1 = il a déjà un ticket dans ses files.

**Son thread et sa « sonnette »**
- `thread` : le thread lui-même.
- `lock` : protège ses propres infos (`last_compile`, `compiles`, `wake`).
- `cond` : la sonnette pour le réveiller.
- `wake` : 1 = quelqu'un a sonné.

Quand il attend, il dort. Quand un voisin rend un dongle, le voisin sonne (`wake_coder`) et le
codeur se réveille pour réessayer (`wait_event`).

**Ses dongles** (pour le codeur 2 du dessin)
- `left = D2`, `right = D3` : les deux dongles dont il a besoin.
- `far_left = D1`, `far_right = D4` : l'autre dongle de chaque voisin. Il les regarde pour ne
  pas voler le tour d'un voisin plus urgent (`blocked_by`).
- `hood[4]` / `hood_size` : ces 4 dongles triés par adresse, sans doublon. On les verrouille
  toujours dans cet ordre, donc il n'y a pas de deadlock. Avec `n < 4`, certains dongles sont
  les mêmes, d'où `hood_size`.

**Le lien vers le tout**
- `sim` : donne accès aux réglages, à l'horloge et au flag `stop`.

### 6. `t_sim` : toute la simulation

| Champ | Rôle |
|---|---|
| `cf` | les réglages |
| `start` | heure de départ (les logs affichent `now - start`) |
| `stop` | 1 = fin de la simulation |
| `ticket` | distributeur de tickets (`seq` = 1, 2, 3…) |
| `lock` | protège `stop`, `ticket` et l'affichage |
| `monitor` | le thread surveillant |
| `coders`, `dongles` | les tableaux de codeurs et de dongles |
| `dongles_ready`, `coders_ready` | combien sont initialisés, pour savoir quoi détruire si l'init échoue |

Les poupées russes :

```
t_sim
 ├── t_conf
 ├── t_coder[n]   (chaque coder pointe vers des t_dongle et vers t_sim)
 └── t_dongle[n]
      └── t_heap
           └── t_req[]
```

### 7. Les prototypes

C'est la **table des matières** des fonctions. Ils permettent à un `.c` d'appeler une fonction
écrite dans un autre `.c`.

| Fonctions | Fichier |
|---|---|
| `parse_args` | `parse.c` |
| `init_sim` / `cleanup_sim` | `init.c` / `main.c` |
| `now_ms`, `sleep_ms`, `to_timespec` | `time.c` |
| `is_stopped`, `log_state`, `stop_sim`, `next_ticket` | `log.c` |
| `heap_push`, `heap_remove` | `heap.c` |
| `enqueue`, `take_dongles` | `dongle.c` |
| `release_dongles`, `lock_hood`, `wake_coder`, `wait_event` | `sync.c` |
| `coder_routine` / `monitor_routine` | `coder.c` / `monitor.c` |

### Ordre conseillé pour lire le reste du projet

1. `codexion.h`
2. `main.c` (le scénario complet)
3. `parse.c`
4. `time.c`
5. `init.c`
6. `coder.c`
7. `log.c`
8. `monitor.c`
9. `heap.c`
10. `dongle.c` et `sync.c` (les plus difficiles)

À retenir : `t_sim` contient tout. Les codeurs (threads) se partagent les dongles, et chaque
dongle a une file d'attente faite de tickets `t_req`.
