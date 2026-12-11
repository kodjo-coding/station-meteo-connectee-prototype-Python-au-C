# Architecture detaillee - Station meteo Raspberry Pi 3 B+

## 1. Vue d'ensemble

Le systeme est organise en **6 taches concurrentes** s'executant comme threads
demons d'un meme processus Python. La synchronisation repose sur :

- des `threading.Lock` autour de chaque etat partage (un par capteur),
- un `threading.Event` global pour l'arret coordonne,
- le verrou interne de **SQLite** + un `Lock` Python pour les ecritures DB.

```mermaid
flowchart TB
    subgraph HW [Capteurs - materiel]
        A1[Anemometre + girouette<br/>GPIO 17 + 27]
        A2[CAM-M8 GNSS<br/>UART /dev/serial0]
        A3[SHT30<br/>I2C 0x44]
        A4[Pluviometre<br/>GPIO 22]
    end

    subgraph TASKS [Threads]
        T1[T1 Wind<br/>ISR + dephasage]
        T2[T2 GNSS<br/>readline NMEA]
        T3[T3 SHT30<br/>polling 2s]
        T4[T4 Rain<br/>ISR + compteur]
        T5[T5 Logger<br/>insert DB / 60s]
        T6[T6 Flask<br/>API + page web]
    end

    A1 -- IRQ --> T1
    A2 -- bytes --> T2
    A3 -- I2C --> T3
    A4 -- IRQ --> T4

    T1 --> S[StateAggregator<br/>Lock]
    T2 --> S
    T3 --> S
    T4 --> S
    S --> T5
    S --> T6

    T5 --> DB[(SQLite weather.db)]
    T6 --> DB
    T6 -- HTTP --> CLIENT[Navigateur<br/>via Wi-Fi AP]

    classDef sensor fill:#fbe9e7,stroke:#c63;
    classDef task   fill:#e3f2fd,stroke:#1976d2;
    classDef store  fill:#e8f5e9,stroke:#388e3c;
    class A1,A2,A3,A4 sensor;
    class T1,T2,T3,T4,T5,T6 task;
    class S,DB,CLIENT store;
```

## 2. Mecanismes de synchronisation

| Ressource              | Mecanisme            | Producteurs    | Consommateurs   |
|------------------------|----------------------|----------------|-----------------|
| Etat vent              | `Lock` interne T1    | T1 (ISR)       | T5, T6          |
| Etat GNSS              | `Lock` interne T2    | T2             | T5, T6          |
| Etat T/RH              | `Lock` interne T3    | T3             | T5, T6          |
| Etat pluie + cumul     | `Lock` interne T4    | T4 (ISR)       | T5, T6          |
| `tips_period`          | `Lock` T4            | T4 (ISR)       | T5 (reset)      |
| Base SQLite            | Lock SQLite + Lock   | T5             | T6              |
| Arret                  | `threading.Event`    | signal handler | toutes          |

Aucun thread n'attend bloque sur un autre : chaque capteur produit dans son
propre etat protege, et les consommateurs (logger, web) lisent un snapshot
coherent en prenant tous les locks pendant un temps tres court.

## 3. Fonctionnement de chaque tache

### T1 - Capteur de vent

```mermaid
flowchart TD
    START[start] --> CFG[Configurer GPIO 17 + 27<br/>en entree pull-up]
    CFG --> REG[Enregistrer 2 ISR<br/>front montant + bouncetime 3 ms]
    REG --> WD[Lancer thread watchdog]
    WD --> WAIT[En attente d'evenements GPIO]

    WAIT -->|Front Vitesse| ISR1{T_ref deja defini ?}
    ISR1 -->|Non| SET[T_ref = now]
    ISR1 -->|Oui| CALC[period = now - T_ref<br/>vitesse = 1.609 / period<br/>si T_dir present:<br/>direction = (T_dir - T_ref)/period * 360]
    CALC --> RESET[T_ref = now ; T_dir = None]
    SET --> WAIT
    RESET --> WAIT

    WAIT -->|Front Direction| ISR2{T_dir vide ?}
    ISR2 -->|Oui| MEM[T_dir = now]
    ISR2 -->|Non| SKIP[Ignorer]
    MEM --> WAIT
    SKIP --> WAIT

    WD -.->|Toutes les 1s| CHK{now - T_ref > 5s ?}
    CHK -->|Oui| ZERO[vitesse = 0]
    CHK -->|Non| WAIT
```

### T2 - Lecteur GNSS

```mermaid
flowchart TD
    OPEN[Ouvrir /dev/serial0<br/>9600 8N1] --> LOOP[Boucle lecture]
    LOOP --> READ[readline avec timeout 1s]
    READ --> EMPTY{Trame vide ?}
    EMPTY -->|Oui| LOOP
    EMPTY -->|Non| CRC{Checksum NMEA<br/>valide ?}
    CRC -->|Non| LOOP
    CRC -->|Oui| TYPE{Type de trame ?}
    TYPE -->|RMC| RMC[Extraire lat, lon,<br/>vitesse, heure UTC, date]
    TYPE -->|GGA| GGA[Extraire fix, sat, altitude]
    TYPE -->|autre| LOOP
    RMC --> STORE[Lock + maj du dict<br/>partage]
    GGA --> STORE
    STORE --> LOOP
```

### T3 - SHT30

```mermaid
flowchart TD
    INIT[SMBus 1 ouvert] --> WAIT_PERIOD[wait period 2s ou stop]
    WAIT_PERIOD --> CMD[Envoi 0x24 0x00<br/>single-shot high-rep]
    CMD --> SLEEP[sleep 20 ms]
    SLEEP --> READ[Lecture 6 octets]
    READ --> CHECK{CRC OK<br/>sur T et RH ?}
    CHECK -->|Non| LOG[log warning]
    CHECK -->|Oui| CONV[T = -45 + 175 * raw/65535<br/>RH = 100 * raw/65535]
    CONV --> UPDATE[Lock + ecriture<br/>dict partage]
    UPDATE --> WAIT_PERIOD
    LOG --> WAIT_PERIOD
```

### T4 - Pluviometre

```mermaid
flowchart TD
    INIT[GPIO 22 entree pull-up] --> REGISTER[ISR front descendant<br/>bouncetime 200 ms]
    REGISTER --> IDLE[En attente ISR]
    IDLE -->|Front descendant| FILTER{Delta > 200 ms<br/>depuis dernier tip ?}
    FILTER -->|Non| IDLE
    FILTER -->|Oui| INC[Lock + tips_total++<br/>tips_period++]
    INC --> IDLE

    EXT[Reset par T5 logger] -.->|reset_period| READ[Retourne tips_period<br/>puis tips_period = 0]
```

### T5 - Logger periodique

```mermaid
flowchart TD
    LOOP[wait 60s ou stop] --> R1[tips = rain.reset_period]
    R1 --> R2[rate_mmh = tips * mm/tip<br/>* 3600 / elapsed]
    R2 --> R3[state.update_rain_rate]
    R3 --> SNAP[snapshot = state.snapshot<br/>lit tous les capteurs]
    SNAP --> INS[db.insert avec Lock<br/>+ commit SQLite]
    INS --> LOOP
```

### T6 - Serveur Flask

```mermaid
flowchart LR
    REQ[Requete HTTP] --> ROUTER{Route ?}
    ROUTER -->|/| IDX[Page index.html<br/>JS poll /api/current toutes les 2s]
    ROUTER -->|/history| HIS[Page history.html<br/>Chart.js + selecteur de duree]
    ROUTER -->|/api/current| CUR[snapshot atomique<br/>retour JSON]
    ROUTER -->|/api/history?hours=N| HIST[query_recent N heures<br/>retour JSON]
    CUR --> RESP[Reponse]
    HIST --> RESP
    IDX --> RESP
    HIS --> RESP
```

## 4. Cycle de vie

1. `main()` cree les 4 capteurs, lance leurs threads, ouvre la base, demarre
   le logger, puis lance Flask (bloquant).
2. Sur `SIGINT`/`SIGTERM` : `stop_event.set()` -> les threads finissent leur
   iteration courante, `GPIO.cleanup()` libere les broches.

## 5. Choix techniques

- **smbus2** pour I2C : permet `i2c_rdwr` (operations atomiques write+read).
- **pyserial** : timeout 1 s pour permettre l'arret coordonne.
- **RPi.GPIO** + `add_event_detect` : ISR materielles, pas de polling.
- **Flask threade** + `threaded=True` : un thread par requete HTTP, suffisant
  pour <10 utilisateurs simultanes en LAN.
- **SQLite** : aucune dependance externe, transactionnel, taille acceptable.
