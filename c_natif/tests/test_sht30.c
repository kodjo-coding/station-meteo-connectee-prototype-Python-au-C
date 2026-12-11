/*
 * test_sht30.c - Test du capteur Sensirion SHT30 sur I2C.
 *
 * Verification prealable (en shell) :
 *     sudo i2cdetect -y 1     # le 0x44 doit apparaitre dans la grille
 *
 * Compilation : voir Makefile (cible test_sht30)
 */

#include "../src/sht30.h"
#include "../src/config.h"

#include <stdio.h>
#include <signal.h>
#include <unistd.h>

static volatile sig_atomic_t stop = 0;
static void on_int(int s) { (void)s; stop = 1; }

int main(void)
{
    signal(SIGINT, on_int);

    /* Test rapide du CRC contre le vecteur connu Sensirion : 0xBE 0xEF -> 0x92 */
    unsigned char vec[2] = { 0xBE, 0xEF };
    printf("CRC([0xBE,0xEF]) = 0x%02X (attendu 0x92)\n", sht30_crc8(vec, 2));

    struct sht30_sensor *s = sht30_create(I2C_DEVICE, SHT30_ADDR, 1.0);
    if (!s) { fprintf(stderr, "sht30_create echoue\n"); return 1; }
    if (sht30_start(s) != 0) {
        fprintf(stderr, "sht30_start echoue (I2C active ?)\n");
        return 1;
    }
    puts("\nTest SHT30 - Ctrl+C pour quitter\n");
    printf("%18s | %12s\n", "Temperature (degC)", "Humidite (%)");
    puts("---------------------------------");

    while (!stop) {
        struct sht30_data d;
        sht30_get_data(s, &d);
        if (d.valid) {
            printf("%18.2f | %12.1f\n", d.temperature_c, d.humidity_pct);
        } else {
            printf("%18s | %12s\n", "--", "--");
        }
        fflush(stdout);
        sleep(1);
    }
    sht30_destroy(s);
    return 0;
}
