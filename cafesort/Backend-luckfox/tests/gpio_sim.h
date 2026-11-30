#ifndef CAFESORT_GPIO_SIM_H
#define CAFESORT_GPIO_SIM_H

void gpio_sim_reset(void);
void gpio_sim_set_input(int pin, int value);
int gpio_sim_get_value(int pin);
int gpio_sim_is_exported(int pin);
int gpio_sim_export_count(void);
int gpio_sim_open_count(void);
int gpio_sim_write_count(void);
int gpio_sim_write_count_pin(int pin);
int gpio_sim_read_count(void);

#endif
