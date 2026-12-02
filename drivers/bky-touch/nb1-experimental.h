/* SPDX-License-Identifier: MIT */
#ifndef BKY_NB1_EXPERIMENTAL_H
#define BKY_NB1_EXPERIMENTAL_H
#include <stddef.h>
#include <stdint.h>

/* Inferred from live W417B12700 samples, not a documented NB1 wire contract.
 * Contact extraction is provisional; nearby fingers can merge in the matrix.
 * Callers allocate workspace outside the Windows kernel stack. */
#define BKY_NB1_CELLS 2400
struct bky_nb1_workspace {
    int16_t delta[BKY_NB1_CELLS];
    uint8_t seen[BKY_NB1_CELLS];
    uint16_t queue[BKY_NB1_CELLS];
};
struct bky_nb1_result {
    uint32_t status; /* 0: no contact; 1: one candidate; 2: ambiguous; 3: unsupported frame */
    uint32_t x, y, peak, area, components;
};
#define BKY_TOUCH_CONTACTS 10
struct bky_nb1_contact { uint32_t x, y, peak, area; };
struct bky_nb1_contacts {
    uint32_t valid, count, components, rejected, overflow;
    struct bky_nb1_contact point[BKY_TOUCH_CONTACTS];
};
void bky_nb1_decode_contacts(const uint8_t *frame, size_t length,
                             struct bky_nb1_workspace *work,
                             struct bky_nb1_contacts *contacts);
void bky_nb1_experimental_decode(const uint8_t *frame, size_t length,
                                 struct bky_nb1_workspace *work,
                                 struct bky_nb1_result *result);
#endif
