#ifndef OLED_SH1106_H
#define OLED_SH1106_H

#include <stdint.h>

void oled_init(void);
void oled_clear(void);
void oled_print(uint8_t page, uint8_t col, const char *str);
void oled_show_button(uint8_t n, const char *label);
void oled_show_status(const char *text);

#endif /* OLED_SH1106_H */
