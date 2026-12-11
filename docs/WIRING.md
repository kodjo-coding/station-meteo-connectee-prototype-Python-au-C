# Schemas de cablage des 4 capteurs

Numerotation : **BCM** (numero du GPIO logique) + numero physique de la pin
sur le connecteur 40 broches du Raspberry Pi 3 B+.

## Pinout Raspberry Pi (rappel des broches utilisees)

```
                        +3.3V  [1]   [2]  +5V
                  GPIO2/SDA   [3]   [4]  +5V          <- I2C SDA (SHT30)
                  GPIO3/SCL   [5]   [6]  GND          <- I2C SCL (SHT30)
                      GPIO4   [7]   [8]  GPIO14/TXD   <- (UART non utilise ici)
                        GND   [9]  [10]  GPIO15/RXD   <- UART RX (CAM-M8)
                     GPIO17  [11]  [12]  GPIO18       <- Vitesse vent
                     GPIO27  [13]  [14]  GND          <- Direction vent
                     GPIO22  [15]  [16]  GPIO23       <- Pluviometre
                       ...
```

---

## 1. Anemometre + girouette ULTIMETER Pro

Cable a 4 conducteurs ; 2 boucles seches independantes (reed switches NO).

```
   ULTIMETER Pro                                Raspberry Pi 3 B+
   +---------------+
   |   Vitesse     |  Noir  ----------------------+ GND      (pin 6)
   |   (paire 1)   |  Jaune ----------------------+ GPIO 17  (pin 11)
   |               |                                 (pull-up interne)
   |   Direction   |  Rouge ----------------------+ GND      (pin 14)
   |   (paire 2)   |  Vert  ----------------------+ GPIO 27  (pin 13)
   +---------------+                                 (pull-up interne)

  Les pull-ups internes (10 kohm) du Raspberry Pi sont actives par logiciel
  via GPIO.setup(..., pull_up_down=GPIO.PUD_UP). La datasheet recommande
  10 kohm exactement, ce qui correspond aux pull-ups internes du SoC.
```

```
            Reed switch NO
        +-----/  -----+
        |             |
   GPIOx +-------------+ GND
        |
        +--- Pull-up interne ---> +3.3V
```

Au repos : reed ouvert -> pin tiree a HIGH par le pull-up.
Lors du passage du magnet : reed ferme -> pin tiree a GND -> impulsion LOW
puis retour HIGH (front montant lors de l'ouverture - reference de la
datasheet sec. 5).

---

## 2. Module GNSS u-blox CAM-M8

Le module dispose d'une antenne integree ; seule la liaison UART est
utilisee.

```
    CAM-M8 (broches utiles)              Raspberry Pi 3 B+
    +----------------+
    |  VCC      (9)  | <----- 3.3 V ----+  pin 1   (3.3V)
    |  GND     (10)  | <----- GND ------+  pin 6   (GND)
    |  TXD     (25)  | -----> RXD ------+  pin 10  (GPIO15/RXD)
    |  RXD     (26)  | <----- TXD ------+  pin 8   (GPIO14/TXD) (optionnel)
    |  D_SEL   (20)  | <-- non connecte (interface UART par defaut)
    |  TIMEPULSE(29) | -- non utilise
    +----------------+

  Activer l'UART du Pi :
    sudo raspi-config -> Interface Options -> Serial Port
      "Login shell over serial?" -> NO
      "Serial port hardware enabled?" -> YES
    Cela active /dev/serial0 (alias vers /dev/ttyAMA0 ou /dev/ttyS0
    selon la configuration du Bluetooth interne).

  Verification :
    sudo systemctl stop serial-getty@ttyAMA0.service
    cat /dev/serial0     # doit afficher des trames $GxRMC, $GxGGA, ...
```

---

## 3. SHT30 (T + RH) sur I2C

Module typique : 4 fils (VCC / SDA / SCL / GND) ; adresse I2C **0x44**.

```
    SHT30 (cable 4 fils)                Raspberry Pi 3 B+
    +-------------+
    | VCC (rouge) | <----- 3.3 V ----+  pin 1   (3.3V)
    | GND (noir)  | <----- GND ------+  pin 6   (GND)
    | SDA (vert/  | <-+--- SDA ------+  pin 3   (GPIO2/SDA1)
    |     bleu)   |   |
    | SCL (jaune) | <-+--- SCL ------+  pin 5   (GPIO3/SCL1)
    +-------------+

  Pull-up I2C : la plupart des modules SHT30 du marche integrent deja
  des pull-ups (typiquement 10 kohm sur SDA et SCL). Sinon, ajouter
  2 resistances de 4.7 kohm vers +3.3V.

  Activer I2C :
    sudo raspi-config -> Interface Options -> I2C -> Enable
    sudo apt install -y i2c-tools python3-smbus
    sudo i2cdetect -y 1     # doit afficher "44" dans la grille
```

Schema interne de la liaison I2C :

```
      +3.3V
       |
      +-+
      | | 4.7 kohm   (souvent integre au breakout)
      +-+
       |
       +---+----------------------+ SDA (Pi pin 3)
           |                      |
           +----+ SDA (SHT30)     |
                                  |
      +3.3V                       |
       |                          |
      +-+                         |
      | | 4.7 kohm                |
      +-+                         |
       |                          |
       +---+----------------------+ SCL (Pi pin 5)
           |
           +----+ SCL (SHT30)
```

---

## 4. Pluviometre PRONAMIC PCB 9602

Le PCB 9602 expose un bornier a vis 4 positions :
1-2 = NC (normalement ferme), 3-4 = NO (normalement ouvert).

Nous utilisons les bornes **3-4 (NO)** : a chaque basculement d'auget,
le contact se ferme brievement.

```
    PRONAMIC PCB 9602                    Raspberry Pi 3 B+
    +-----------------+
    | Borne 1 (NC) |--+ non utilise
    | Borne 2 (NC) |--+ non utilise
    | Borne 3 (NO) |---------- GND ------+ pin 9   (GND)
    | Borne 4 (NO) |---------- signal ---+ GPIO 22 (pin 15)
    +-----------------+                    (pull-up interne)

  Le PCB integre deja une resistance de 1 kohm en serie + une diode TVS
  en parallele pour la protection ESD ; aucun composant externe requis.

  Au repos : reed ouvert -> pin a HIGH (pull-up).
  Au basculement : reed ferme ~300-450 ms (datasheet) -> pin a LOW
                  -> front descendant detecte par l'ISR.

  Filtrage : datasheet recommande "max 200 ms" -> bouncetime=200 ms cote
  RPi.GPIO. Le firmware ajoute un filtre logiciel supplementaire identique.
```

---

## Diagramme global des connexions

```
                      +-------------------------+
                      |  Raspberry Pi 3 B+      |
                      |                         |
   ULTIMETER Pro      |  Pin 11 (GPIO17) <------+--- Vitesse  (Jaune)
       Vitesse  ------+  Pin 6  (GND)    <------+--- Vitesse  (Noir)
       Direction------+  Pin 13 (GPIO27) <------+--- Direction (Vert)
                      |  Pin 14 (GND)    <------+--- Direction (Rouge)
                      |                         |
   CAM-M8 GNSS  ------+  Pin 1  (3.3V)   ------>+--- VCC
                      |  Pin 6  (GND)    ------>+--- GND
                      |  Pin 10 (RX)     <------+--- TXD
                      |                         |
   SHT30        ------+  Pin 1  (3.3V)   ------>+--- VCC
                      |  Pin 6  (GND)    ------>+--- GND
                      |  Pin 3  (SDA)    <----->+--- SDA
                      |  Pin 5  (SCL)    <----->+--- SCL
                      |                         |
   PRONAMIC 9602 ----+  Pin 15 (GPIO22) <------+--- Borne 4 (NO)
                      |  Pin 9  (GND)    <------+--- Borne 3 (NO)
                      +-------------------------+
```
