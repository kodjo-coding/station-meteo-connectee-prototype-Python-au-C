/*
 * test_gnss.c - Test du module CAM-M8 avec affichage normalise.
 *
 * Le 1er fix peut prendre 30-45 s en demarrage froid.
 * L'antenne integree doit voir le ciel ou etre pres d'une fenetre.
 */

#include "../src/gnss.h"
#include "../src/config.h"

#include <stdio.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>

static volatile sig_atomic_t stop = 0;
static void on_int(int s) { (void)s; stop = 1; }

int main(void)
{
    signal(SIGINT, on_int);
    struct gnss_reader *g = gnss_create(GNSS_DEVICE);
    if (!g) { fprintf(stderr, "gnss_create echoue\n"); return 1; }
    if (gnss_start(g) != 0) {
        fprintf(stderr, "gnss_start echoue (UART activee ?)\n");
        return 1;
    }
    puts("Test GNSS CAM-M8 - Ctrl+C pour quitter");
    puts("(le 1er fix peut prendre 30-45 s)");

    time_t t0 = time(NULL);
    int got_first = 0;
    while (!stop) {
        struct gnss_data d;
        gnss_get_data(g, &d);
        if (d.fix_quality > 0 && !got_first) {
            got_first = 1;
            printf("\n>>> Premier fix obtenu en %ld s <<<\n",
                   time(NULL) - t0);
        }
        if (d.has_position) {
            gnss_print_position(&d);
        } else {
            printf("... recherche  (Sat vus: %d, fix=%d, ecoule=%lds)\n",
                   d.num_satellites, d.fix_quality, time(NULL) - t0);
        }
        fflush(stdout);
        sleep(1);
    }
    gnss_destroy(g);
    return 0;
}