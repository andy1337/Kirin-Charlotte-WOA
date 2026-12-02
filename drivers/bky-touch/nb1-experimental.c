/* SPDX-License-Identifier: MIT
 * Experimental noise-threshold/centroid detector, written from observed
 * matrix/contact pairs. This is not Huawei's proprietary TSA algorithm.
 */
#include "nb1-experimental.h"

static void decode(const uint8_t *frame, size_t length,
                                 struct bky_nb1_workspace *work,
                                 struct bky_nb1_result *out,
                                 struct bky_nb1_contacts *contacts)
{
    uint64_t best_weight = 0, best_x = 0, best_y = 0;
    uint32_t best_area = 0, best_peak = 0;
    out->status = 3;
    out->x = out->y = out->peak = out->area = out->components = 0;
    if (contacts) {
        contacts->valid = contacts->count = contacts->components = 0;
        contacts->rejected = contacts->overflow = 0;
    }
    /* These are the exact frame size and matrix-producing types observed.
     * Calibration/control frames have another type and must not become touch. */
    if (!frame || !work || length != 5103 ||
        (frame[2] != 0x40 && frame[2] != 0x41 && frame[2] != 0x44) ||
        (uint8_t)(frame[2] + frame[3] + frame[4] + frame[5]) != 0x40) return;
    for (unsigned i = 0; i < BKY_NB1_CELLS; i++) {
        uint16_t raw = (uint16_t)frame[6 + i * 2] | (uint16_t)((uint16_t)frame[7 + i * 2] << 8);
        work->delta[i] = (int16_t)((int32_t)raw - 32768);
        work->seen[i] = 0;
    }
    for (unsigned start = 0; start < BKY_NB1_CELLS; start++) {
        /* Idle samples were within roughly +/-150; 200 is provisional. */
        if (work->seen[start] || work->delta[start] <= 200) continue;
        unsigned head = 0, tail = 0, peak = 0;
        uint64_t weight = 0, wx = 0, wy = 0;
        work->queue[tail++] = (uint16_t)start;
        work->seen[start] = 1;
        while (head < tail) {
            unsigned i = work->queue[head++], x = i % 60, y = i / 60;
            unsigned delta = (unsigned)work->delta[i], w = delta - 200;
            if (delta > peak) peak = delta;
            weight += w; wx += (uint64_t)x * w; wy += (uint64_t)y * w;
            for (int dy = -1; dy <= 1; dy++) {
                for (int dx = -1; dx <= 1; dx++) {
                    int nx = (int)x + dx, ny = (int)y + dy;
                    if (nx < 0 || nx >= 60 || ny < 0 || ny >= 40) continue;
                    unsigned next = (unsigned)(ny * 60 + nx);
                    if (!work->seen[next] && work->delta[next] > 200) {
                        work->seen[next] = 1;
                        work->queue[tail++] = (uint16_t)next;
                    }
                }
            }
        }
        /* Do not reject very light release samples solely for a small peak. */
        if (peak < 250 || weight < 200) continue;
        out->components++;
        if (contacts) {
            contacts->components++;
            if (tail > 128) contacts->rejected++;
            else if (contacts->count == BKY_TOUCH_CONTACTS) contacts->overflow++;
            else {
                struct bky_nb1_contact *p = &contacts->point[contacts->count++];
                p->x = (uint32_t)((wx * 2799 + weight * 59 / 2) / (weight * 59));
                p->y = (uint32_t)((wy * 1839 + weight * 39 / 2) / (weight * 39));
                p->peak = peak; p->area = tail;
            }
        }
        if (weight > best_weight) {
            best_weight = weight; best_x = wx; best_y = wy;
            best_area = tail; best_peak = peak;
        }
    }
    /* Reject the entire ambiguous acquisition; the tracker has a bounded
     * hold/release policy, rather than inventing points from palm-sized data. */
    if (contacts) contacts->valid = !contacts->overflow && !contacts->rejected;
    if (!out->components) { out->status = 0; return; }
    out->peak = best_peak; out->area = best_area;
    out->x = (uint32_t)((best_x * 2799 + best_weight * 59 / 2) / (best_weight * 59));
    out->y = (uint32_t)((best_y * 1839 + best_weight * 39 / 2) / (best_weight * 39));
    out->status = out->components == 1 && best_area <= 128 ? 1 : 2;
}

void bky_nb1_experimental_decode(const uint8_t *frame, size_t length,
                                 struct bky_nb1_workspace *work,
                                 struct bky_nb1_result *out)
{
    decode(frame, length, work, out, NULL);
}

void bky_nb1_decode_contacts(const uint8_t *frame, size_t length,
                             struct bky_nb1_workspace *work,
                             struct bky_nb1_contacts *contacts)
{
    struct bky_nb1_result legacy;
    decode(frame, length, work, &legacy, contacts);
}
