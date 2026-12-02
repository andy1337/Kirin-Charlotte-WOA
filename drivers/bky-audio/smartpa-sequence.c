/* SPDX-License-Identifier: GPL-2.0-only */
#include "smartpa-sequence.h"
int bky_smartpa_scene_valid(const struct bky_smartpa_scene *s)
{
    if(!s || !s->nodes || !s->count || s->count>4096 || !s->name)return 0;
    for(size_t i=0;i<s->count;i++) {
        const struct bky_smartpa_node *n=&s->nodes[i];
        if(n->reg>255 || n->mask>65535 || n->value>65535)return 0;
        if(n->type!=0 && n->type!=2 && n->type!=4 && n->type!=5)return 0;
        /* For RXORW, VALUE is the source register address, not an XOR operand. */
        if(n->type==4 && n->value>255)return 0;
    }
    return 1;
}
enum bky_smartpa_result bky_smartpa_execute(const struct bky_smartpa_io *io,
    const struct bky_smartpa_scene *s,size_t *failed_index)
{
    if(failed_index)*failed_index=0;
    if(!io || !io->read || !io->write || !io->delay || !bky_smartpa_scene_valid(s))
        return BKY_SMARTPA_ARGUMENT;
    for(size_t i=0;i<s->count;i++) {
        const struct bky_smartpa_node *n=&s->nodes[i];
        unsigned ms=n->delay_ms>1000?1000:n->delay_ms;
        uint16_t value=0,updated;
        int ok=1;
        switch(n->type) {
        case 2:
            if(ms)io->delay(io->context,ms,1);
            break;
        case 4:
            ok=io->read(io->context,(uint8_t)n->value,&value);
            if(ok)ok=io->write(io->context,(uint8_t)n->reg,(uint16_t)(value^n->mask));
            break;
        case 5:
            ok=io->read(io->context,(uint8_t)n->reg,&value);
            break;
        default:
            if(n->mask==65535)ok=io->write(io->context,(uint8_t)n->reg,(uint16_t)n->value);
            else {
                ok=io->read(io->context,(uint8_t)n->reg,&value);
                updated=(uint16_t)((value&~n->mask)|(n->value&n->mask));
                /* Linux regmap_update_bits skips a write if it is unchanged. */
                if(ok && updated!=value)ok=io->write(io->context,(uint8_t)n->reg,updated);
            }
            if(ms)io->delay(io->context,ms,i==s->count-1);
            break;
        }
        if(!ok) {if(failed_index)*failed_index=i;return BKY_SMARTPA_IO_ERROR;}
    }
    if(failed_index)*failed_index=s->count;
    return BKY_SMARTPA_OK;
}
const struct bky_smartpa_board *bky_smartpa_board_match(uint32_t controller,
    unsigned address,unsigned logical_id,unsigned revision)
{
    for(size_t i=0;i<6;i++) {
        const struct bky_smartpa_board *b=&bky_smartpa_boards[i];
        if(b->controller==controller && b->address==address && b->logical_id==logical_id &&
           b->revision==revision)return b;
    }
    return NULL;
}
