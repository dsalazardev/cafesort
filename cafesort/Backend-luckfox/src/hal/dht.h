#ifndef CAFESORT_DHT_H
#define CAFESORT_DHT_H

typedef struct {
    int pin;
    int fd;
    int direction_fd;
    int ready;
} cafesort_dht_t;

int cafesort_dht_open(cafesort_dht_t *dht, int pin);
int cafesort_dht_read(cafesort_dht_t *dht, double *temperature_c,
                      double *humidity);
void cafesort_dht_close(cafesort_dht_t *dht);

#endif
