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

## 12. Explications pas à pas (session du 01/12)

### `cleanup_sim` (`main.c`) : le ménage de fin

Elle rend tout ce que `init_sim` a réservé : chaque `malloc` a son `free`, chaque
`pthread_*_init` a son `pthread_*_destroy`.

1. Pour chaque dongle : détruire son mutex, libérer sa file (`queue.data`).
2. Pour chaque coder : détruire son mutex et sa condition variable.
3. Libérer les tableaux `dongles` et `coders` (après les boucles : on vide les tiroirs
   avant de jeter le meuble), puis détruire `sim->lock`.

`dongles_ready` / `coders_ready` comptent ce qui a **vraiment** été initialisé. Si l'init
échoue au 3ᵉ dongle, `dongles_ready = 2` et on ne détruit que ces 2-là.
`cleanup_sim` est appelée après les `pthread_join` : plus aucun thread n'utilise les
mutex quand on les détruit.

### `t_conf cf` : la configuration

Les 8 arguments convertis en nombres (`n`, `burnout`, `compile`, `debug`, `refactor`,
`required`, `cooldown`, `edf`). Rempli une fois par `parse_args`, ensuite seulement lu :
pas besoin de mutex.

`dongle_cooldown` : après avoir été rendu, un dongle reste indisponible pendant ce temps.
`free_at = heure de rendu + cooldown`.

### `t_sim` : toute la simulation

- `cf` : les réglages.
- `start` : heure de début ; chaque log affiche `now_ms() - start`.
- `stop` : 0 = ça tourne, 1 = fini.
- `ticket` : compteur d'arrivée des demandes (ordre FIFO).
- `lock` : protège `printf`, `stop` et `ticket`.
- `monitor` : l'identifiant (`pthread_t`) du thread surveillant.
- `coders` / `dongles` : les tableaux des acteurs.
- `dongles_ready` / `coders_ready` : pour le ménage.

### Mutex ≠ dongle

« Tenir le verrou » et « tenir le dongle » sont deux choses différentes.
- **Le mutex** : tenu quelques microsecondes, le temps de lire/écrire des variables.
- **Le dongle** : tenu (`taken = 1`) pendant tout le compile.

Image : le dongle est une salle de réunion, le mutex est le stylo du planning. On prend
le stylo, on écrit « réservé », on repose le stylo, puis on occupe la salle.

### `coder.c` : la vie d'un coder

`coder_routine` : la boucle de chaque thread coder.
« Tant que la simulation n'est pas finie : je prends mes 2 dongles, je compile, je
débugge, je refactore, et je recommence. »

`t_coder *c; c = arg;` : `pthread_create` passe le coder sous forme de `void *`
(un colis anonyme) ; on lui redonne son vrai type pour pouvoir écrire `c->id`, etc.

`compile` :
1. noter l'heure de début (`last_compile`) — sous `c->lock` car le monitor la lit ;
2. afficher `is compiling` ;
3. attendre `time_to_compile` ;
4. `compiles++` — sous `c->lock` aussi ;
5. rendre les 2 dongles (`release_dongles`).

`c->sim->cf.compile` se lit comme un chemin : mon coder → la simulation → la config →
`time_to_compile`. `->` pour un pointeur, `.` pour une structure rangée directement.

### `log.c` et `time.c`

- `log.c` : l'affichage (`log_state`), plus 3 fonctions qui utilisent le même verrou
  `sim->lock` : `is_stopped`, `next_ticket`, `stop_sim`.
  `401 1 is debugging` = à 401 ms, le coder 1 commence à débugger.
- `time.c` : tout ce qui touche au temps : `now_ms` (l'heure en ms), `sleep_ms`
  (attendre X ms), `to_timespec`.

`to_timespec` : `pthread_cond_timedwait` veut dire « je dors jusqu'à ce qu'on me
réveille, ou au plus tard jusqu'à telle heure » (un réveil). Elle veut l'heure en
secondes + nanosecondes, pas en ms. Donc on traduit :
`5250 ms → 5 s + 250 000 000 ns`.

### `dongle.c` : obtenir ses dongles

| Fonction | Rôle |
|---|---|
| `enqueue` | je m'inscris dans la file de mes 2 dongles (je prends un ticket) |
| `is_free` | ce dongle est-il libre (pas pris + cooldown fini) ? |
| `blocked_by` | ai-je le droit de passer sans gêner un voisin prioritaire ? |
| `try_take` | j'essaie de prendre les 2 dongles d'un coup |
| `take_dongles` | je répète `try_take` jusqu'à réussir, en dormant entre deux essais |

**`enqueue`** remplit un ticket `req` :
- `id` : qui je suis ;
- `seq` : mon numéro d'arrivée ;
- `key` : ma priorité. En fifo, `key = 0` pour tous, donc `seq` décide. En edf,
  `key = last_compile + burnout` = l'heure de mon burnout (ex : 1000 + 800 = 1800).
  La plus petite `key` passe en premier : le plus pressé d'abord.

Le même ticket va dans la file des 2 dongles, sous `lock_hood`.

**`is_free`** : `!d->taken && now >= d->free_at`.
Rendu à 200 avec cooldown 50 → `free_at = 250` ; à 230 pas libre, à 260 libre.

**`try_take`** : tout se passe sous verrou. Je vérifie que les 2 dongles sont libres et
que je ne double personne (`blocked_by`) ; si oui, je sors des files et je mets
`taken = 1` sur les deux. Grâce au verrou, deux voisins ne peuvent pas voir le même
dongle libre et le prendre tous les deux.

**`take_dongles`** : « j'essaie ; si ça marche j'affiche 2 fois `has taken a dongle` et
je pars compiler ; sinon je dors jusqu'à ce qu'un voisin me réveille ». Le coder ne
garde jamais 1 dongle en attendant l'autre : c'est ce qui empêche le deadlock.

Reste à voir : `blocked_by` (le backfilling), `sync.c`, `heap.c`, `monitor.c`.

## 13. Explications pas à pas (session du 02/12) : `time.c` et `log.c`

### Les unités de temps

```
1 seconde      = 1 000 millisecondes (ms)
1 milliseconde = 1 000 microsecondes (µs)
1 milliseconde = 1 000 000 nanosecondes (ns)
```

Règle : **vers une unité plus petite → multiplier, vers une plus grande → diviser.**
(2 m = 2000 mm ; 3000 ms = 3 s.)

Tout le programme compte en **ms**. On ne convertit qu'aux « frontières », quand une
fonction du système impose son format :
- `gettimeofday` donne secondes + µs → `now_ms` convertit en ms ;
- `pthread_cond_timedwait` veut secondes + ns → `to_timespec` convertit depuis les ms ;
- `usleep` veut des µs → on écrit `500` (= 0,5 ms).

### `time.c`

**`now_ms`** : l'heure en ms.

`struct timeval` n'est **pas** à nous : elle est définie par le système (`<sys/time.h>`).
On crée une variable vide, `gettimeofday` la remplit (on passe `&tv` pour qu'elle
puisse écrire dedans), comme un formulaire qu'on tend à quelqu'un.

```c
struct timeval { long tv_sec; long tv_usec; };   // fournie par le système
```

`gettimeofday` donne le temps écoulé depuis le 1er janvier 1970 (un compteur). Seule la
**différence** compte : les logs affichent `now_ms() - sim->start`, donc on part de 0.

```c
return (tv.tv_sec * 1000L + tv.tv_usec / 1000);
// 5 s × 1000 = 5000 ms ; 250 000 µs / 1000 = 250 ms ; total = 5250 ms
```
Le `L` force le calcul en `long` (le nombre de secondes depuis 1970 est très grand).

**`sleep_ms`** : faire attendre un coder pendant X ms (compile, debug, refactor : dans la
simulation, ces actions = attendre). Particularité : si la simulation s'arrête pendant
l'attente, elle arrête d'attendre tout de suite.

```c
end = now_ms() + ms;                        // l'heure de fin
while (now_ms() < end && !is_stopped(sim))  // tant que pas l'heure ET pas arrêté
    usleep(500);                            // mini-dodo de 0,5 ms, puis je revérifie
```
La boucle s'arrête dès qu'une des deux conditions devient fausse.

`usleep` : fonction **du système** (`<unistd.h>`, autorisée par le sujet). Elle met en
pause **seulement le thread qui l'appelle**, sans consommer de processeur ; les autres
continuent. Sans `usleep`, la boucle vérifierait l'heure des millions de fois par
seconde (processeur à 100 %, tout ralentit). Image : attendre un bus en jetant un œil
toutes les 30 secondes au lieu de fixer la route sans cligner des yeux.

Pourquoi pas `usleep(200000)` d'un coup ? Pour s'arrêter vite en cas de burnout, et
pour être précis (un long `usleep` dort souvent un peu trop).

**`to_timespec`** : traduire des ms au format `struct timespec` (secondes + ns), le seul
format accepté par `pthread_cond_timedwait`. `timespec` est aussi définie par le système.

```c
ts->tv_sec = ms / 1000;                  // 5250 / 1000 = 5 s
ts->tv_nsec = (ms % 1000) * 1000000L;    // reste 250 ms × 1 000 000 = 250 000 000 ns
```
`%` donne le reste de la division (comme « 125 min = 2 h et 5 min »).

**Pourquoi `timespec` ? `sleep_ms` vs `wait_event`.** `to_timespec` est utilisée par
`wait_event` (dans `sync.c`, pas dans `time.c` : `time.c` fournit l'outil, `sync.c`
s'en sert).
- `sleep_ms` : on **sait** combien de temps attendre (minuteur de cuisine).
- `wait_event` : on attend ses dongles sans savoir **quand** le voisin les rendra (attendre
  un colis). Le coder dort vraiment et est réveillé soit par le voisin qui rend un
  dongle, soit par un réveil réglé à la fin du cooldown — car à la fin d'un cooldown,
  **personne** ne le réveillerait. Avec `sleep_ms`, il devrait verrouiller les dongles
  toutes les 0,5 ms pour vérifier : des milliers de verrouillages inutiles.

### Le mutex : la notion générale

Un **mutex** (`pthread_mutex_t`) est un **verrou** : une petite case en mémoire qui dit
LIBRE ou PRIS, plus la liste des threads qui attendent. C'est une **struct du système**
(`<pthread.h>`) : on ne regarde jamais dedans, on l'utilise seulement avec ses
fonctions (comme une télécommande) :

```c
pthread_mutex_init(&lock, NULL);   // créer
pthread_mutex_lock(&lock);         // prendre (ou être bloqué si PRIS)
pthread_mutex_unlock(&lock);       // rendre (un thread qui attendait peut entrer)
pthread_mutex_destroy(&lock);      // détruire
```

Image : **la clé des toilettes** du café. Une seule personne l'a ; les autres attendent.

```
           sim->lock   Coder 1                   Coder 2
temps 0    LIBRE       lock() → PRIS, entre
temps 1    PRIS        printf("200 1 ...")       lock() → bloqué
temps 2    LIBRE       unlock()                  (attend…)
temps 3    PRIS                                  débloqué, entre, printf
temps 4    LIBRE                                 unlock()
```

**Pourquoi une fonction du système ?** Un simple `int occupe` ne marche pas :
```c
if (occupe == 0)   // 1. je regarde
    occupe = 1;    // 2. je prends
```
Deux threads peuvent « regarder » en même temps, voir 0 tous les deux, et entrer tous
les deux : c'est une **race condition**. Le système utilise une instruction spéciale du
processeur qui fait « regarder ET prendre » en un seul geste impossible à couper, et
sait endormir/réveiller les threads qui attendent. Impossible en C normal.

Les mutex sont utilisés dans **tout programme avec des threads**, dans tous les langages
(`threading.Lock` en Python, `std::mutex` en C++…). Pas besoin sans threads
(push_swap, get_next_line…).

**Les 3 sortes de verrous du projet** (un mutex protège n'importe quelle variable
partagée, pas seulement les dongles) :

| Verrou | Il protège | Lié aux dongles ? |
|---|---|---|
| `d->lock` (un par dongle) | `taken`, `free_at`, la file | oui |
| `c->lock` (un par coder) | `last_compile`, `compiles`, `wake` | non |
| `sim->lock` (un seul) | `stop`, `ticket`, l'affichage | non |

`c` et `d` sont juste des noms courts : `c` = un coder (`t_coder *`), `d` = un dongle
(`t_dongle *`). Les vrais coders et dongles sont dans les tableaux `sim->coders` et
`sim->dongles`, créés par `malloc` dans `init_sim`. Prendre un dongle, ce n'est pas
`pthread_mutex_lock` : c'est mettre `taken = 1` ; `d->lock` protège juste ce moment.

### `log.c` : ce qui est partagé par tous les threads

Rôle : s'occuper de 3 choses partagées, toutes protégées par **`sim->lock`** :
1. l'affichage (`printf`) : sinon deux lignes peuvent se mélanger
   (`200 1 is com203 2 is debuggingpiling`) ;
2. le drapeau `stop` ;
3. le compteur de tickets.

Rappel des champs de `t_sim` utilisés :
```c
struct s_sim
{
    long            start;   // heure de début
    int             stop;    // 0 = ça tourne, 1 = fini
    long            ticket;  // le distributeur de tickets
    pthread_mutex_t lock;    // la clé
    ...
};
```
`sim->lock` est créé dans `init_sim` (`pthread_mutex_init`), utilisé dans `log.c`,
détruit dans `cleanup_sim` (`pthread_mutex_destroy`).

`401 1 is debugging` = à 401 ms depuis le début, le coder 1 commence à débugger.

**`is_stopped`** : « la simulation **entière** est-elle finie ? » (0 = non, 1 = oui ; elle
ne dit pas pourquoi).

```c
pthread_mutex_lock(&sim->lock);    // protection ON
stop = sim->stop;                  // le VRAI travail : lire 0 ou 1
pthread_mutex_unlock(&sim->lock);  // protection OFF
return (stop);
```
- Piège : 2 `stop` différents. `int stop` = variable **locale** ; `sim->stop` = champ
  **partagé**.
- Pourquoi le verrou ? Le monitor **écrit** `stop = 1` pendant que les coders le
  **lisent**. Sans verrou, le résultat n'est pas garanti : un coder pourrait ne jamais
  voir le `1` et tourner pour toujours.
- Pourquoi recopier ? Il faut **rendre la clé avant le `return`**. Avec
  `return (sim->stop);` directement, la clé ne serait jamais rendue : tout le monde
  bloqué.
- Image : je prends la clé du tableau d'affichage, je note sur mon papier, je rends la
  clé, je donne mon papier.

**`next_ticket`** : le distributeur de tickets de la boulangerie. En fifo, ce numéro
décide qui passe en premier.

```c
pthread_mutex_lock(&sim->lock);
ticket = sim->ticket++;     // je prends le numéro actuel, PUIS le distributeur avance
pthread_mutex_unlock(&sim->lock);
return (ticket);
```
Distributeur à 5 → je reçois 5, il passe à 6. Sans verrou, deux coders pourraient
recevoir tous les deux le 5.

Reste à voir dans `log.c` : `log_state`, `stop_sim`.

## 14. Suite de la session du 02/12 : `log.c` (fin), threads, mutex en vrai

### `next_ticket` : pourquoi le distributeur existe

En **fifo**, le sujet dit « premier arrivé, premier servi ». Il faut savoir qui est arrivé
avant qui : chaque coder qui demande des dongles prend un numéro (`enqueue` fait
`req.seq = next_ticket(c->sim);`). Le plus petit numéro passe en premier.

```
distributeur à 0
coder 3 demande → reçoit 0 → distributeur à 1
coder 1 demande → reçoit 1 → distributeur à 2
coder 5 demande → reçoit 2 → distributeur à 3
ordre fifo : 3, puis 1, puis 5
```

`sim->ticket` commence à 0 (le `memset` de `main` met toute la struct à zéro). À la fin,
il vaut le nombre total de tickets distribués, mais on ne s'en sert jamais : il sert
seulement à savoir quel numéro donner au suivant.

**Pourquoi le mutex ?** `sim->ticket++` ressemble à une seule action, mais pour le
processeur ce sont **3 étapes** : lire, +1, écrire.

```
Sans mutex :
Coder 1 : lit 5
Coder 2 : lit 5            ← pas encore changé
Coder 1 : écrit 6, prend le n°5
Coder 2 : écrit 6, prend le n°5   ❌ même numéro, le fifo est cassé
```
Avec le mutex, chacun fait ses 3 étapes d'un bloc : l'un reçoit 5, l'autre 6.

### `log_state` : afficher une ligne

```c
sim = c->sim;
pthread_mutex_lock(&sim->lock);
if (!sim->stop)
    printf("%ld %d %s\n", now_ms() - sim->start, c->id, msg);
pthread_mutex_unlock(&sim->lock);
```

`msg` n'est pas un champ de struct : c'est un **paramètre**, le texte que **l'appelant**
donne. Une seule fonction affiche tous les messages :
```c
log_state(c, "is debugging");        // dans coder.c
log_state(c, "has taken a dongle");  // dans dongle.c
```

Qui affiche quoi :
```
printf("%ld %d %s\n",  now_ms() - sim->start,  c->id,  msg);
         401  1  is debugging
%ld = un long (le temps), %d = un int (le numéro), %s = un texte (msg)
```
Image : un tampon dont la date et le numéro sont remplis automatiquement ; on donne
juste le texte du trou.

- La clé : un seul coder affiche à la fois, les lignes ne se mélangent jamais.
- `if (!sim->stop)` : rien ne s'affiche après `burned out`.

### `stop_sim` : arrêter la simulation

Appelée par le **monitor** :
- burnout → `stop_sim(sim, c)` avec le coder fautif ;
- tout le monde a assez compilé → `stop_sim(sim, NULL)` (personne n'a burn out).

```c
pthread_mutex_lock(&sim->lock);
if (!sim->stop && burned)
    printf("%ld %d burned out\n", now_ms() - sim->start, burned->id);
sim->stop = 1;
pthread_mutex_unlock(&sim->lock);
i = 0;
while (i < sim->cf.n)
    wake_coder(&sim->coders[i++]);   // (écrit en 2 lignes dans le vrai code)
```

- L'affichage de `burned out` et `stop = 1` se font **sous la même clé** : dès que
  `burned out` est affiché, `stop` vaut 1, et `log_state` refuse d'afficher quoi que ce
  soit. Rien ne peut apparaître après.
- On **réveille tous les coders** : ceux qui dorment en attendant leurs dongles ne
  vérifient pas `stop`. Sans réveil, ils dormiraient pour toujours et le programme ne
  finirait jamais. Image : le chef écrit « FERMÉ » au tableau, puis secoue ceux qui font
  la sieste.

### La condition variable (`pthread_cond_t`) et `wake_coder`

Le **mutex** : un seul thread à la fois touche quelque chose.
La **condition variable** : **endormir un thread jusqu'à ce qu'un autre le réveille.**
C'est aussi une struct du système (`<pthread.h>`). Image : une **sonnette**.

```c
pthread_cond_wait(&cond, &lock);   // je dors jusqu'à ce qu'on sonne
pthread_cond_signal(&cond);        // je sonne : celui qui dort se réveille
```

Champs du coder utilisés :
```c
typedef struct s_coder
{
    int              wake;   // drapeau « quelqu'un m'a réveillé »
    pthread_mutex_t  lock;   // la clé du coder
    pthread_cond_t   cond;   // sa sonnette (chaque coder a la sienne)
    ...
}   t_coder;
```

`wake_coder` (`sync.c`) : « je sonne chez ce coder pour qu'il revérifie la situation ».
```c
pthread_mutex_lock(&c->lock);     // fonction du système
c->wake = 1;                      // notre code
pthread_cond_signal(&c->cond);    // fonction du système
pthread_mutex_unlock(&c->lock);   // fonction du système
```
Utilisée par `stop_sim` (« c'est fini ») et `release_dongles` (« voisins, j'ai rendu mes
dongles »). Le drapeau `wake` se comprend avec `wait_event` (l'autre côté de la sonnette).

### Nos fonctions vs les fonctions du système

`wake_coder` est **notre** fonction ; elle **assemble** des fonctions du système (comme
une recette avec des ingrédients achetés au magasin).

Une **fonction du système, c'est juste une fonction C que quelqu'un d'autre a écrite**,
comme ton `ft_printf` que d'autres pourraient appeler sans voir le code. Elles sont
déjà compilées dans l'ordi ; `-pthread` dans le Makefile dit « ajoute leurs fonctions à
mon programme », et `#include <pthread.h>` donne au compilateur leurs déclarations.

Pour les reconnaître dans ce projet : tout ce qui commence par `pthread_`, plus `printf`,
`malloc`, `free`, `usleep`, `gettimeofday`, `strcmp`, `memset` (la liste « External
functions » du sujet). Tout le reste est à nous, dans `src/`.

### Pourquoi « pthread » ? C'est quoi un thread ?

**pthread** = **P**OSIX **thread**s. POSIX est une norme commune à Linux et macOS ;
*thread* = « fil » d'exécution.

Le programme est une **cuisine**, un thread est **un cuisinier** qui suit sa recette
ligne par ligne. `./codexion 5 …` = 7 cuisiniers en même temps (5 coders + le monitor +
`main`), qui partagent les mêmes ustensiles (la mémoire, `sim`, l'écran) — d'où les mutex.

Le **système d'exploitation** fait tourner les threads : il donne un peu de processeur à
l'un, puis à l'autre, des milliers de fois par seconde (le **planificateur**).

**« Endormir » un thread** : le système range chaque thread dans une liste.
```
PRÊTS à travailler          ENDORMIS (en attente)
[coder 1] [coder 3]         [coder 2 : attend une sonnette]
[monitor]                   [coder 4 : attend une sonnette]
```
Seuls les PRÊTS reçoivent du processeur. Un thread endormi est figé sur sa ligne et ne
consomme rien.
- `usleep(500)` : « mets-moi de côté 0,5 ms » ;
- `pthread_cond_wait` : « mets-moi de côté jusqu'à ce qu'on sonne » ;
- `pthread_cond_signal` : « remets celui qui dort sur cette sonnette dans les PRÊTS ».
Seul le système peut déplacer un thread d'une liste à l'autre.

### Le mutex en vrai : l'expérience du compteur

Programme de démo (variables globales juste pour la démo, interdites dans codexion) :
2 threads ajoutent chacun 1 au même compteur, 1 000 000 de fois. Attendu : 2 000 000.

```c
void	*travail(void *arg)
{
	int	i;

	(void)arg;
	i = 0;
	while (i < 1000000)
	{
		if (avec_mutex)
			pthread_mutex_lock(&lock);
		compteur++;
		if (avec_mutex)
			pthread_mutex_unlock(&lock);
		i++;
	}
	return (NULL);
}
```

Résultat réel :
```
SANS mutex : compteur = 1042484   ❌
SANS mutex : compteur = 1023559   ❌
SANS mutex : compteur = 1046386   ❌
AVEC mutex : compteur = 2000000   ✓
AVEC mutex : compteur = 2000000   ✓
AVEC mutex : compteur = 2000000   ✓
```
Sans mutex, il manque presque 1 million, et le résultat change à chaque fois :
`compteur++` = lire, +1, écrire, et les deux threads se marchent dessus.

### C'est quoi `lock` et `pthread_mutex_t` ?

`pthread_mutex_t lock;` est **une variable**, comme `int compteur;`, mais d'un autre type :
```
┌──────────────┐   ┌────────────────────────┐
│ compteur     │   │ lock                   │
│   500        │   │   état : LIBRE         │
└──────────────┘   │   qui attend : personne │
                   └────────────────────────┘
```

On passe **`&lock`** (l'adresse) aux fonctions du système, parce qu'elles doivent
**modifier** la boîte (LIBRE ↔ PRIS) — exactement comme `gettimeofday(&tv, NULL)`.

```c
pthread_mutex_t lock;              // 1. la boîte existe, pas prête
pthread_mutex_init(&lock, NULL);   // 2. le système la prépare : LIBRE
pthread_mutex_lock(&lock);         // 3. → PRIS
pthread_mutex_unlock(&lock);       // 4. → LIBRE
pthread_mutex_destroy(&lock);      // 5. nettoyée
```
Les deux threads utilisent **la même boîte** : c'est pour ça qu'ils se bloquent.

`pthread_mutex_t` est **un typedef de struct**, comme ton `t_coder`. Sa vraie définition
sur macOS (`_pthread_types.h`) :
```c
struct _opaque_pthread_mutex_t {
	long __sig;           // vérifie que le mutex a été initialisé
	char __opaque[56];    // 56 octets de « boîte noire »
};
typedef struct _opaque_pthread_mutex_t __darwin_pthread_mutex_t;
typedef __darwin_pthread_mutex_t pthread_mutex_t;
```
« Opaque » : on ne sait pas ce qu'il y a dedans, et c'est voulu. On n'y touche jamais
directement, seulement via `pthread_mutex_lock`, `unlock`, etc.

### LA clé : le thread reste coincé DANS `pthread_mutex_lock`

**`pthread_mutex_lock` est une fonction qui peut ne pas rendre la main tout de suite.**
Si le verrou est PRIS, le thread reste bloqué à l'intérieur de l'appel, sur cette ligne,
jusqu'à l'`unlock` de l'autre.

```c
pthread_mutex_lock(&lock);     // ligne A
compteur++;                    // ligne B
pthread_mutex_unlock(&lock);   // ligne C
```

```
       verrou   compteur   Thread 1                     Thread 2
t=1    LIBRE    500        A : lock() → LIBRE, passe
                           à PRIS, la fonction se
                           termine tout de suite
t=2    PRIS     500        B : compteur++ (500 → 501)   A : lock() → PRIS : la
                                                        fonction NE SE TERMINE PAS,
                                                        Thread 2 est coincé dedans
t=3    PRIS     501        C : unlock() → LIBRE,        (toujours coincé)
                           prévient Thread 2
t=4    PRIS     501                                     lock() se termine enfin
t=5    PRIS     502                                     B : compteur++ (501 → 502) ✓
t=6    LIBRE    502                                     C : unlock()
```
Thread 2 ne peut pas atteindre la ligne B tant que Thread 1 n'a pas fini : il lit 501,
pas 500, aucun +1 n'est perdu. Sans la ligne A, les deux arrivent à B en même temps.

Dans codexion, c'est pareil : un coder qui veut afficher pendant qu'un autre affiche
reste coincé dans `pthread_mutex_lock(&sim->lock)` jusqu'à l'`unlock` de l'autre.

`log.c` est terminé. Prochaines étapes : `monitor.c`, puis `sync.c` (`wait_event`).

### Pourquoi le fichier s'appelle `log.c`

« Log » = **journal** (du *logbook*, le journal de bord des bateaux) : la liste de ce qui
s'est passé, avec l'heure. « Logger » = écrire une ligne dans le journal. Les lignes du
programme (`201 1 is debugging` = une heure + un événement) sont des logs ; le sujet les
appelle ainsi. Le fichier porte le nom de sa fonction principale, `log_state`.

### Les 4 fonctions de `log.c` utilisent le MÊME verrou

```c
is_stopped   →  pthread_mutex_lock(&sim->lock);
next_ticket  →  pthread_mutex_lock(&sim->lock);
log_state    →  pthread_mutex_lock(&sim->lock);
stop_sim     →  pthread_mutex_lock(&sim->lock);
```
Un seul `sim`, donc un seul `sim->lock`. C'est pour ça qu'elles sont rangées ensemble.

Piège : `stop_sim` utilise **2 sortes** de verrous :
- d'abord **`sim->lock`** (afficher `burned out`, mettre `stop = 1`), comme les 3 autres ;
- puis sa boucle appelle `wake_coder`, qui prend **`c->lock`, le verrou de chaque
  coder** — un verrou différent, utilisé dans `sync.c`, pas dans `log.c`.

## 15. Recode de soutenance : FIFO → LIFO (à refaire seul à la fin)

### La consigne, en français simple

Le correcteur demande de transformer le scheduler `fifo` en **`lifo`** :
- **FIFO** (*First In, First Out*) = premier arrivé, premier servi (la file à la
  boulangerie) ;
- **LIFO** (*Last In, First Out*) = **dernier arrivé, premier servi** (une pile
  d'assiettes : on prend celle du dessus, la dernière posée).

Quand plusieurs coders attendent le même dongle, il doit maintenant aller à celui dont
la demande est arrivée **en dernier**.

Ce que dit la fiche :
- c'est **normal** que ça rende l'algorithme moins efficace et que les premiers arrivés
  attendent longtemps (voire burn out) : le but est juste de prouver qu'on sait modifier
  son scheduler ;
- le correcteur lance le programme **avant** et **après** la modif avec les mêmes
  paramètres, par exemple `./codexion 5 3000 200 200 200 10 800 fifo`, et compare
  l'ordre dans lequel les coders en attente prennent les dongles ;
- c'est validé si, **à chaque attribution**, le dongle va au coder dont la demande est la
  plus récente parmi ceux qui attendent, et si le reste marche toujours (pas de dongle
  dupliqué, logs pas mélangés). Il ne faut pas s'attendre à un ordre parfaitement inversé
  sur toute la simulation : de nouvelles demandes arrivent sans arrêt ;
- le correcteur lit le code pour vérifier que le changement est **dans la logique de la
  file**, pas truqué dans l'affichage.

### La solution : une seule ligne

Dans `src/dongle.c`, fonction `enqueue` :
```c
req.seq = next_ticket(c->sim);
req.key = 0;                     // AVANT
```
```c
req.seq = next_ticket(c->sim);
req.key = -req.seq;              // APRÈS
```
Ne pas toucher au `if (c->sim->cf.edf)` juste en dessous : edf reste identique.

### Pourquoi ça marche

- Le heap sert **la plus petite `key` en premier** (`req_before` dans `heap.c`).
- Avant, en fifo, `key = 0` pour tous, donc `seq` départageait : le plus petit ticket
  (le plus ancien) passait d'abord.
- Avec `key = -seq`, le **plus grand ticket** (le plus récent) a la plus petite `key`
  (ex : tickets 3, 7, 9 → keys -3, -7, -9 → -9 passe en premier) : c'est du LIFO.

### Tester

```
make
./codexion 5 3000 200 200 200 10 800 fifo    # avant la modif, puis après
```
L'argument reste `fifo`, comme dans l'exemple de la fiche.

## 16. Fiche soutenance : le projet en grandes lignes

### Le projet en 5 phrases

1. `n` coders sont assis autour d'une table ronde, avec **un dongle entre chaque paire
   de voisins** (donc `n` dongles).
2. Chaque coder est **un thread** qui tourne en boucle : **prendre ses 2 dongles →
   compiler → les rendre → débugger → refactorer**.
3. Un coder qui n'a pas **commencé** à compiler depuis `time_to_burnout` ms fait un
   **burnout** : la simulation s'arrête. Elle s'arrête aussi quand tous ont compilé
   `number_of_compiles_required` fois.
4. Un dongle rendu reste indisponible pendant `dongle_cooldown` ms. Quand plusieurs
   coders veulent le même dongle, une **file de priorité** (heap) décide : `fifo` =
   premier arrivé, `edf` = celui dont le burnout est le plus proche.
5. Un **thread monitor** surveille tout le monde et affiche le burnout en moins de 10 ms ;
   les **mutex** empêchent deux threads de modifier la même donnée en même temps.

### Fichier par fichier, fonction par fonction

**`codexion.h`** : les structures (`t_conf` réglages, `t_req` ticket, `t_heap` file,
`t_dongle`, `t_coder`, `t_sim` toute la simulation) et les prototypes.

**`main.c`**
- `main` : vérifie les arguments, initialise, lance la simulation, fait le ménage.
- `run_sim` : note l'heure de départ, crée les threads coders et le monitor.
- `queue_first_requests` : au départ, inscrit d'abord les coders impairs puis les pairs,
  pour un démarrage toujours identique.
- `join_all` : attend la fin de tous les threads (`pthread_join`).
- `cleanup_sim` : détruit les mutex/sonnettes et libère toute la mémoire.

**`parse.c`**
- `parse_num` : transforme un texte en nombre ; refuse signes, lettres, vide, dépassement.
- `parse_scheduler` : accepte seulement `fifo` ou `edf`.
- `parse_args` : remplit `t_conf` avec les 8 arguments.

**`init.c`**
- `init_sim` : alloue les tableaux de coders et de dongles.
- `init_dongles` : crée la file et le mutex de chaque dongle.
- `init_coders` : donne à chaque coder son numéro, son mutex, sa sonnette, ses dongles.
- `set_hood` / `hood_add` : calcule les dongles du « quartier » d'un coder (les siens +
  ceux des voisins), triés par adresse.

**`time.c`**
- `now_ms` : l'heure actuelle en millisecondes.
- `sleep_ms` : attendre X ms par petits pas, en s'arrêtant si la simulation finit.
- `to_timespec` : convertir des ms au format du « réveil » de `pthread_cond_timedwait`.

**`log.c`** (tout sous le même verrou `sim->lock`)
- `is_stopped` : la simulation est-elle finie ?
- `next_ticket` : donne un numéro d'arrivée unique (ordre fifo).
- `log_state` : affiche une ligne `temps coder action`, jamais mélangée, rien après un
  burnout.
- `stop_sim` : affiche le burnout, met `stop = 1`, réveille tous les coders.

**`coder.c`**
- `coder_routine` : la boucle de vie d'un coder (dongles → compile → debug → refactor).
- `compile` : note l'heure de début, attend, compte +1, rend les dongles.

**`dongle.c`**
- `enqueue` : prend un ticket et s'inscrit dans la file de ses 2 dongles.
- `is_free` : le dongle est-il libre (pas pris, cooldown fini) ?
- `blocked_by` : interdit de passer si on retarderait un voisin prioritaire (backfilling).
- `try_take` : sous verrou, vérifie tout et prend les 2 dongles d'un coup, ou aucun.
- `take_dongles` : répète `try_take` en dormant entre deux essais ; avec 1 seul coder,
  il attend son burnout.

**`sync.c`**
- `lock_hood` : verrouille les dongles du quartier toujours dans le même ordre (adresse).
- `wake_coder` : pose le drapeau `wake` et sonne chez un coder.
- `wait_event` : dort jusqu'à la sonnette, ou jusqu'à la fin d'un cooldown (réveil).
- `dongle_release` : rend un dongle (`taken = 0`, `free_at = maintenant + cooldown`).
- `release_dongles` : rend ses 2 dongles et sonne chez ses 2 voisins.

**`heap.c`** (la file de priorité de chaque dongle)
- `req_before` : qui passe en premier ? plus petite `key`, puis plus petit ticket, puis
  plus petit id.
- `heap_push` : ajoute un ticket.
- `heap_remove` : retire le ticket d'un coder.
- `sift_up` / `sift_down` : remettent la file en ordre après un ajout ou un retrait.

**`monitor.c`**
- `monitor_routine` : fait le tour de tous les coders toutes les 0,5 ms ; arrête si
  burnout ou si tout le monde a assez compilé.
- `check_coder` : pour un coder, lit (sous sa clé) son dernier compile et son nombre de
  compiles ; burnout si `maintenant - last_compile > time_to_burnout`.

### Les 4 réponses à connaître par cœur

- **Pourquoi pas de deadlock ?** Un coder prend ses 2 dongles **d'un coup ou aucun**
  (jamais un seul en attendant l'autre), et les verrous sont toujours pris **dans le même
  ordre** (par adresse, `lock_hood`).
- **Pourquoi pas de famine en edf ?** La file sert toujours le coder dont le burnout est
  le plus proche, et le même ticket est dans les 2 files : le plus urgent est premier
  partout.
- **Comment le burnout est affiché à temps ?** Le monitor vérifie toutes les 0,5 ms, donc
  le burnout est vu en ~1 ms (le sujet autorise 10).
- **Pourquoi les logs ne se mélangent pas ?** Un seul mutex (`sim->lock`) protège
  `printf` et `stop` : un seul thread affiche à la fois, et rien après `burned out`.
