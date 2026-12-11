# Architecture detaillee - Station meteo en C

## 1. Vue d'ensemble

Le systeme est un processus C unique avec **6 threads POSIX** s'executant en
parallele, plus le thread interne de libmicrohttpd. La synchronisation
repose sur :

- des `pthread_mutex_t` (un par capteur) autour de leurs donnees publiees,
- des `atomic_bool` (C11 `<stdatomic.h>`) pour les flags `running`,
- un `volatile sig_atomic_t` global pour le signal d'arret (SIGINT/SIGTERM),
- les locks internes de SQLite + un `pthread_mutex_t` autour des appels a la base.

```mermaid
flowchart TB
    subgraph HW [Capteurs - materiel]
        A1[Anemometre + girouette<br/>GPIO 17 + 27]
        A2[CAM-M8 GNSS<br/>UART /dev/serial0]
        A3[SHT30<br/>I2C 0x44]
        A4[Pluviometre<br/>GPIO 22]
    end

    subgraph LIB [Bibliotheques bas niveau]
        L1[libgpiod]
        L2[termios + read]
        L3[ioctl I2C_SLAVE]
        L4[libgpiod]
    end

    A1 --> L1 --> T1[T1 wind<br/>thread]
    A2 --> L2 --> T2[T2 gnss<br/>thread]
    A3 --> L3 --> T3[T3 sht30<br/>thread]
    A4 --> L4 --> T4[T4 rain<br/>thread]

    T1 --> S[state_aggregator<br/>pthread_mutex par capteur]
    T2 --> S
    T3 --> S
    T4 --> S
    S --> T5[T5 logger<br/>thread]
    S --> T6[T6 webserver<br/>libmicrohttpd]

    T5 --> DB[(SQLite weather.db)]
    T6 --> DB
    T6 -- HTTP --> CLIENT[Navigateur<br/>via Wi-Fi AP]

    classDef sensor fill:#fbe9e7,stroke:#c63;
    classDef lib    fill:#fff8e1,stroke:#a80;
    classDef task   fill:#e3f2fd,stroke:#1976d2;
    classDef store  fill:#e8f5e9,stroke:#388e3c;
    class A1,A2,A3,A4 sensor;
    class L1,L2,L3,L4 lib;
    class T1,T2,T3,T4,T5,T6 task;
    class S,DB,CLIENT store;
```

## 2. Mecanismes de synchronisation

| Ressource             | Mecanisme                  | Producteurs    | Consommateurs  |
|-----------------------|----------------------------|----------------|----------------|
| Etat vent             | `pthread_mutex_t` interne  | T1             | state, T6      |
| Etat GNSS             | `pthread_mutex_t` interne  | T2             | state, T6      |
| Etat T/RH             | `pthread_mutex_t` interne  | T3             | state, T6      |
| Etat pluie + cumul    | `pthread_mutex_t` interne  | T4, T5         | state, T6      |
| `tips_period`         | meme mutex que pluie       | T4             | T5 (reset)     |
| Base SQLite           | `pthread_mutex_t` + SQLite | T5             | T6             |
| Arret coordonne       | `volatile sig_atomic_t`    | handler signal | main           |
| Boucles capteur       | `atomic_bool running`      | main (stop)    | chaque thread  |

Aucun thread ne tient un mutex pendant un appel bloquant : les ISR-style
handlers de libgpiod sont remplaces par `poll()` + `read()` non bloquants,
et l'ecriture dans la zone partagee se fait apres avoir relache toute attente.

## 3. Fonctionnement de chaque tache

### T1 - Capteur de vent

```mermaid
flowchart TD
    INIT[gpiod_chip_open<br/>+ get_line x2] --> REQ[gpiod_line_request<br/>RISING_EDGE + PULL_UP]
    REQ --> POLL[poll 2 fd, timeout 1s]
    POLL -->|timeout| WD{now - T_ref<br/>> 5s ?}
    WD -->|oui| ZERO[mutex + speed=0]
    WD -->|non| POLL
    ZERO --> POLL
    POLL -->|fd vitesse| EVS[gpiod_line_event_read<br/>front montant Vitesse]
    EVS --> CALC{T_ref deja<br/>defini ?}
    CALC -->|non| SET[T_ref = now]
    CALC -->|oui| C2[period = now - T_ref<br/>vitesse = 1.609 / period<br/>si T_dir present:<br/>direction = ratio * 360]
    SET --> POLL
    C2 --> RESET[T_ref = now ; T_dir = none]
    RESET --> POLL
    POLL -->|fd direction| EVD[event_read direction]
    EVD --> ISFIRST{T_dir vide ?}
    ISFIRST -->|oui| MEM[T_dir = now]
    ISFIRST -->|non| POLL
    MEM --> POLL
```

### T2 - Lecteur GNSS

```mermaid
flowchart TD
    OPEN[open /dev/serial0<br/>O_RDONLY O_NOCTTY] --> CFG[termios cfsetspeed 9600<br/>raw mode VMIN=0 VTIME=10]
    CFG --> LOOP[read 1 octet]
    LOOP --> ENDL{octet ?}
    ENDL -->|CR| LOOP
    ENDL -->|LF| LINE[fin de trame]
    ENDL -->|autre| BUF[ajouter au buffer]
    BUF --> LOOP
    LINE --> CRC{checksum XOR<br/>OK ?}
    CRC -->|non| LOOP
    CRC -->|oui| FIELDS[split_fields CSV]
    FIELDS --> TYPE{type<br/>RMC ou GGA ?}
    TYPE -->|RMC| RMC[parse_rmc<br/>lat,lon,speed,utc,date]
    TYPE -->|GGA| GGA[parse_gga<br/>fix,sats,alt]
    TYPE -->|autre| LOOP
    RMC --> UPD[mutex + maj struct]
    GGA --> UPD
    UPD --> LOOP
```

### T3 - SHT30

```mermaid
flowchart TD
    OPEN[open /dev/i2c-1] --> SLV[ioctl I2C_SLAVE 0x44]
    SLV --> WAIT[sommeil 2s decoupe en 100ms]
    WAIT -->|stop| END[fin]
    WAIT --> CMD[write 0x24 0x00]
    CMD --> SLEEP[nanosleep 20ms]
    SLEEP --> READ[read 6 octets]
    READ --> CRC{CRC8 poly 0x31<br/>OK x2 ?}
    CRC -->|non| LOG[log warning]
    CRC -->|oui| CONV[T = -45 + 175*raw/65535<br/>RH = 100*raw/65535]
    CONV --> UPD[mutex + maj struct]
    UPD --> WAIT
    LOG --> WAIT
```

### T4 - Pluviometre

```mermaid
flowchart TD
    INIT[gpiod_line_request<br/>FALLING_EDGE + PULL_UP] --> POLL[poll 1 fd, timeout 1s]
    POLL -->|timeout| POLL
    POLL -->|evenement| READ[gpiod_line_event_read]
    READ --> FILTER{now - last_tip<br/>>= 200 ms ?}
    FILTER -->|non| POLL
    FILTER -->|oui| INC[mutex<br/>tips_total++<br/>tips_period++]
    INC --> POLL

    EXT[reset_period<br/>appele par T5] -.-> RESET[mutex<br/>retourne tips_period<br/>puis = 0]
```

### T5 - Logger periodique

```mermaid
flowchart TD
    LOOP[sommeil 60s decoupe<br/>en 100ms] --> R1[tips = rain_reset_period]
    R1 --> R2[rate = tips * mm_per_tip<br/>* 3600 / elapsed]
    R2 --> R3[state_update_rain_rate]
    R3 --> SNAP[state_snapshot<br/>lit tous les capteurs]
    SNAP --> INS[db_insert<br/>prepared statement<br/>+ pthread_mutex]
    INS --> LOOP
```

### T6 - Serveur libmicrohttpd

```mermaid
flowchart LR
    REQ[Requete HTTP<br/>thread par connexion] --> DISP{url ?}
    DISP -->|/| F1[serve_file index.html]
    DISP -->|/history| F2[serve_file history.html]
    DISP -->|/style.css| F3[serve_file style.css]
    DISP -->|/api/current| API1[state_snapshot<br/>+ snapshot_to_json<br/>retour 200]
    DISP -->|/api/history?hours=N| API2[db_query_recent<br/>cb -> hist_buf<br/>retour 200]
    DISP -->|autre| F404[404]
```

## 4. Cycle de vie

1. `main()` installe les handlers SIGINT/SIGTERM (positionnent `g_stop = 1`).
2. Cree les 4 capteurs ; chaque `*_create` configure son periph (gpiod, termios,
   I2C, gpiod) puis retourne sans demarrer de thread.
3. `*_start` lance les threads, `state_create` agrege les pointeurs.
4. `db_open` cree/ouvre la base et prepare le `INSERT` parametre.
5. Le logger tourne en arriere-plan, libmicrohttpd a son propre thread.
6. Boucle principale : `while (!g_stop) sleep(1);`
7. A l'arret : `web_stop`, arret du logger, `*_destroy` qui appellent
   `*_stop` (atomic flag a false + `pthread_join`), liberent les ressources
   (fermeture des chips gpiod, des fd, des mutex).

## 5. Choix techniques

- **libgpiod 1.x** : interface kernel character device `/dev/gpiochip0`,
  avec evenements lus par `poll()` sur les fd des lignes. Le drapeau
  `GPIOD_LINE_REQUEST_FLAG_BIAS_PULL_UP` (libgpiod >= 1.5) active la
  pull-up interne du SoC sans configuration externe.
- **ioctl I2C** + `read`/`write` directs sur `/dev/i2c-1` : pas de bibliotheque
  intermediaire, juste l'API du noyau Linux.
- **termios** en mode raw avec `VMIN=0 VTIME=10` : lecture non bloquante avec
  timeout de 1 s, decoupage en lignes par detection de `\n`.
- **C11 atomics** (`atomic_bool`, `atomic_init`, `atomic_load`, `atomic_exchange`)
  pour les flags partages, evitant les barrieres a la main.
- **libmicrohttpd** en mode `MHD_USE_THREAD_PER_CONNECTION` : un thread par
  requete HTTP, suffisant pour quelques utilisateurs en LAN.
- **SQLite** en `prepared statement` reutilise (`sqlite3_reset` + `sqlite3_bind`)
  pour minimiser le cout des inserts repetes.
