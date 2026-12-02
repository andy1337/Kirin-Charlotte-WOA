/* SPDX-License-Identifier: MIT
 * Bounded global minimum-distance assignment with a velocity prediction.
 * No allocation, recursion or floating point in the passive-level worker.
 */
#include "touch-tracker.h"
#define N BKY_TOUCH_CONTACTS
#define COLS (2 * N)
#define INF 100000000
#define UNMATCHED 16000000
#define NEW_CONTACT_PEAK 400U
#define WEAK_CONTACT_RADIUS 150

static int clamp(int x, int low, int high) { return x < low ? low : x > high ? high : x; }
static int absolute(int x) { return x < 0 ? -x : x; }
static unsigned is_moving(const struct bky_touch_slot *t, uint64_t now)
{
    return absolute(t->vx)>=1000 || absolute(t->vy)>=1000 ||
        (t->motion_us && now>=t->motion_us && now-t->motion_us<250000);
}
static void put16(uint8_t *p, uint16_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static void start_report(uint8_t *report, uint64_t now)
{
    for (unsigned i=0; i<BKY_TOUCH_REPORT_BYTES; i++) report[i]=0;
    report[0]=1; put16(report+1+6*N,(uint16_t)(now/100));
}
static void emit(uint8_t *report, const struct bky_touch_slot *s, unsigned down)
{
    unsigned count=report[BKY_TOUCH_REPORT_BYTES-1];
    if (count>=N) return;
    uint8_t *p=report+1+6*count;
    p[0]=(uint8_t)down; p[1]=s->id; put16(p+2,s->x); put16(p+4,s->y);
    report[BKY_TOUCH_REPORT_BYTES-1]=(uint8_t)(count+1);
}
static uint8_t next_id(struct bky_touch_tracker *s, const uint8_t *report)
{
    for (unsigned attempt=0; attempt<127; attempt++) {
        s->next_id=(uint8_t)(s->next_id%127+1);
        unsigned used=0;
        for (unsigned i=0; i<N; i++) if (s->slot[i].active && s->slot[i].id==s->next_id) used=1;
        for (unsigned i=0; i<report[BKY_TOUCH_REPORT_BYTES-1]; i++)
            if (report[2+6*i]==s->next_id) used=1;
        if (!used) return s->next_id;
    }
    return 0; /* unreachable with at most ten active slots */
}
void bky_touch_release(struct bky_touch_tracker *s, uint64_t now, uint8_t *report)
{
    start_report(report,now);
    for (unsigned i=0; i<N; i++) if (s->slot[i].active) {
        emit(report,&s->slot[i],0); s->slot[i].active=0;
    }
}
void bky_touch_update(struct bky_touch_tracker *s, const struct bky_nb1_contacts *c,
                      uint64_t now, uint8_t *report)
{
    int cost[N][COLS], u[N+1]={0}, v[COLS+1]={0}, p[COLS+1]={0}, way[COLS+1]={0};
    unsigned old[N], rows=0, count=0, assigned[N]={0}, retired[N]={0};
    int match[N];
    start_report(report,now);
    /* Public API validates coordinates too; never send out-of-range HID data. */
    unsigned valid=c && c->valid && c->count<=N && !c->overflow && !c->rejected;
    if (valid) for (unsigned i=0; i<c->count; i++)
        if (c->point[i].x>2799 || c->point[i].y>1839) valid=0;
    if (valid) count=c->count;
    for (unsigned i=0; i<N; i++) {
        match[i]=-1;
        if (s->slot[i].active) old[rows++]=i;
    }
    unsigned cols=count+rows;
    for (unsigned r=0; r<rows; r++) {
        struct bky_touch_slot *t=&s->slot[old[r]];
        uint64_t elapsed=now>=t->seen_us ? now-t->seen_us : 0;
        if (elapsed>100000) elapsed=100000;
        int dxp=clamp((int)((int64_t)t->vx*(int64_t)elapsed/1000000),-600,600);
        int dyp=clamp((int)((int64_t)t->vy*(int64_t)elapsed/1000000),-600,600);
        int px=clamp((int)t->x+dxp,0,2799);
        int py=clamp((int)t->y+dyp,0,1839);
        int speed=absolute(t->vx)>absolute(t->vy) ? absolute(t->vx) : absolute(t->vy);
        /* Matrix dropouts can understate the previous velocity. Once a
         * finger is moving, allow acceleration and reversal up to45kpx/s
         * over the actual sample interval. Stationary distant taps retain
         * the450px identity boundary. This never invents coordinates. */
        /* Use the same recent-motion state for assignment and release.
         * Otherwise a brief slowdown shrinks the identity gate while the
         * old contact is still held down, splitting one measurement into
         * two simultaneous HID contacts on the following acceleration. */
        int motion_speed=is_moving(t,now) ? (speed>45000 ? speed : 45000) : 0;
        int radius=clamp(100+(int)((int64_t)motion_speed*(int64_t)elapsed/1000000),450,1500);
        for (unsigned j=0; j<cols; j++) {
            int dx=j<count ? px-(int)c->point[j].x : 0;
            int dy=j<count ? py-(int)c->point[j].y : 0;
            int distance=dx*dx+dy*dy;
            int lx=j<count ? (int)t->x-(int)c->point[j].x : 0;
            int ly=j<count ? (int)t->y-(int)c->point[j].y : 0;
            /* A rapid direction reversal can be far from extrapolation.
             * Rank by prediction, but accept plausible motion from either
             * the prediction or the actual last position. A stationary old
             * contact retains the tighter gate for a separate distant tap. */
            /* A measured270-peak noise component created a second finger
             * during a real single-finger circle. Weak points can continue
             * a nearby existing contact, but cannot steal a distant one. */
            unsigned weak_far=j<count && c->point[j].peak<NEW_CONTACT_PEAK &&
                lx*lx+ly*ly>WEAK_CONTACT_RADIUS*WEAK_CONTACT_RADIUS;
            cost[r][j]=j>=count ? UNMATCHED :
                !weak_far && (distance<=radius*radius || lx*lx+ly*ly<=radius*radius) ? distance : INF;
        }
    }
    /* Rectangular Hungarian assignment. Each row has its own dummy column,
     * so an implausibly distant new touch cannot steal an existing identity. */
    for (unsigned row=1; row<=rows; row++) {
        int minimum[COLS+1]; unsigned used[COLS+1]={0}, j0=0;
        for (unsigned j=0; j<=cols; j++) minimum[j]=INF;
        p[0]=(int)row;
        do {
            used[j0]=1; int i0=p[j0], delta=INF; unsigned j1=0;
            for (unsigned j=1; j<=cols; j++) if (!used[j]) {
                int cur=cost[i0-1][j-1]-u[i0]-v[j];
                if (cur<minimum[j]) { minimum[j]=cur; way[j]=(int)j0; }
                if (minimum[j]<delta) { delta=minimum[j]; j1=j; }
            }
            for (unsigned j=0; j<=cols; j++) {
                if (used[j]) { u[p[j]]+=delta; v[j]-=delta; }
                else minimum[j]-=delta;
            }
            j0=j1;
        } while (p[j0]);
        do { unsigned j1=(unsigned)way[j0]; p[j0]=p[j1]; j0=j1; } while (j0);
    }
    for (unsigned j=1; j<=count; j++) if (p[j]) match[old[p[j]-1]]=(int)j-1;
    for (unsigned i=0; i<N; i++) if (s->slot[i].active) {
        struct bky_touch_slot *t=&s->slot[i];
        if (match[i]>=0) {
            const struct bky_nb1_contact *q=&c->point[match[i]];
            assigned[match[i]]=1;
            uint64_t elapsed=now>t->seen_us ? now-t->seen_us : 1;
            int64_t vx=((int64_t)q->x-t->x)*1000000/(int64_t)elapsed;
            int64_t vy=((int64_t)q->y-t->y)*1000000/(int64_t)elapsed;
            t->vx=(int32_t)(vx < -60000 ? -60000 : vx > 60000 ? 60000 : vx);
            t->vy=(int32_t)(vy < -60000 ? -60000 : vy > 60000 ? 60000 : vy);
            if (absolute(t->vx)>=1000 || absolute(t->vy)>=1000) t->motion_us=now;
            t->x=(uint16_t)q->x; t->y=(uint16_t)q->y; t->seen_us=now;
            emit(report,t,1);
        } else {
            /* A moving finger may briefly fall below the matrix threshold.
             * Keep its identity for 80ms, or 50ms for a stationary touch;
             * transport/control-frame outages remain bounded at 250ms. */
            /* Real single-finger capture42850..42881: the last weak sample
             * at a reversal measured581/-920px/s, just below the instant
             * motion threshold. Three empty frames then prematurely chose
             * the50ms stationary timeout after64ms. Keep the existing80ms
             * moving grace while motion was observed in the last250ms. */
            unsigned moving=is_moving(t,now);
            unsigned expired=now-t->seen_us >= (valid ? (moving ? 80000U : 50000U) : 250000U);
            emit(report,t,!expired);
            if (expired) { t->active=0; retired[i]=1; }
        }
    }
    for (unsigned j=0; j<count; j++) if (!assigned[j]) {
        /* Keep the decoder's250-peak light-contact continuation samples.
         * Birth needs headroom above observed idle noise (up to254) and the
         * captured false second component (peak270,area6); it is a separate
         * decision from retaining an already established finger. */
        if (c->point[j].peak<NEW_CONTACT_PEAK) continue;
        unsigned i;
        for (i=0; i<N; i++) if (!s->slot[i].active && !retired[i]) break;
        /* A liftoff consumes a report position until the next frame; never
         * truncate a release to insert a replacement contact. */
        if (i==N || report[BKY_TOUCH_REPORT_BYTES-1]>=N) break;
        struct bky_touch_slot *t=&s->slot[i];
        t->id=next_id(s,report); t->active=1; t->seen_us=now; t->motion_us=0; t->vx=t->vy=0;
        t->x=(uint16_t)c->point[j].x; t->y=(uint16_t)c->point[j].y;
        emit(report,t,1);
    }
}
