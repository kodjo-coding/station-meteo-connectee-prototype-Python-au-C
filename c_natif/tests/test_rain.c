/*
 * test_rain.c - Test du pluviometre PRONAMIC 9602.
 *
 * Mode operatoire :
 *   - Lever et basculer manuellement le godet plusieurs fois.
 *   - Chaque basculement => incrementation de 'tips_total'.
 *   - Calibration : verser une quantite connue d'eau, compter les tips,
 *     ajuster RAIN_MM_PER_TIP dans config.h si necessaire.
 */

#include "../src/rain.h"
#include "../src/config.h"

#include <stdio.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>

static volatile sig_atomic_t stop = 0;
static void on_int(int s) { (void)s; stop = 1; }

static double monotonic_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

int main(void)
{
    signal(SIGINT, on_int);
    struct rain_sensor *r = rain_create(GPIO_RAIN, RAIN_MM_PER_TIP);
    if (!r) { fprintf(stderr, "rain_create echoue\n"); return 1; }
    if (rain_start(r) != 0) { fprintf(stderr, "rain_start echoue\n"); return 1; }

    puts("Test pluviometre - basculer le godet, Ctrl+C pour quitter\n");
    printf("%10s | %10s | %9s | %8s\n",
           "Tips total", "mm total", "Tips/min", "mm/h");
    puts("-------------------------------------------------");

    uint64_t last_total = 0;
    double   last_t = monotonic_seconds();
    while (!stop) {
        sleep(5);
        struct rain_data d;
        rain_get_data(r, &d);
        double now = monotonic_seconds();
        double elapsed = now - last_t;
        uint64_t new_tips = d.tips_total - last_total;
        double tips_per_min = (elapsed > 0) ? (new_tips / elapsed) * 60.0 : 0.0;
        double mm_per_h = tips_per_min * 60.0 * rain_mm_per_tip(r);
        last_total = d.tips_total;
        last_t = now;
        printf("%10llu | %10.2f | %9.2f | %8.2f\n",
               (unsigned long long)d.tips_total, d.mm_total,
               tips_per_min, mm_per_h);
        fflush(stdout);
    }
    rain_destroy(r);
    return 0;
}
