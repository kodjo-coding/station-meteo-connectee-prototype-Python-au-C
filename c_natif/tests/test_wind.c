/*
 * test_wind.c - Test de l'anemometre + girouette ULTIMETER Pro.
 * Compilation : voir Makefile (cible test_wind)
 * Execution   : ./test_wind   (Ctrl-C pour quitter)
 */

#include "../src/wind.h"
#include "../src/config.h"

#include <stdio.h>
#include <signal.h>
#include <unistd.h>

static volatile sig_atomic_t stop = 0;
static void on_int(int s) { (void)s; stop = 1; }

static const char *cardinal(double deg)
{
    static const char *p[] = { "N","NE","E","SE","S","SO","O","NO" };
    int i = (int)((deg + 22.5) / 45.0) % 8;
    if (i < 0) i += 8;
    return p[i];
}

int main(void)
{
    signal(SIGINT, on_int);
    struct wind_sensor *w = wind_create(GPIO_WIND_SPEED, GPIO_WIND_DIR);
    if (!w) { fprintf(stderr, "wind_create echoue\n"); return 1; }
    if (wind_start(w) != 0) { fprintf(stderr, "wind_start echoue\n"); return 1; }

    puts("Test anemometre + girouette - Ctrl+C pour quitter\n");
    printf("%15s | %14s | %12s\n", "Vitesse (km/h)", "Direction", "Periode (s)");
    puts("------------------------------------------------");

    while (!stop) {
        struct wind_data d;
        wind_get_data(w, &d);
        printf("%15.2f | %5.1f deg %3s | %12.3f\n",
               d.speed_kmh, d.direction_deg, cardinal(d.direction_deg),
               d.last_period_s);
        fflush(stdout);
        sleep(1);
    }
    wind_destroy(w);
    return 0;
}
