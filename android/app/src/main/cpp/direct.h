/* Pictures straight to the display (ASurfaceControl), where a new one takes the place of one still waiting.
 *
 * What ANativeWindow_unlockAndPost takes is shown one by one, each for a refresh. The AYN Thor's lower display
 * refreshes 60 times a second and the DS makes 59.83 pictures, so whatever once waits there (after a late frame, say)
 * keeps waiting, and everything on that screen comes two or three refreshes late from then on.
 *
 * Looked up at run time: the header is awkward in C, and without the functions host.c goes the old way. */
#include <android/hardware_buffer.h>
#include <poll.h>

typedef struct ASurfaceControl ASurfaceControl;
typedef struct ASurfaceTransaction ASurfaceTransaction;
typedef struct ASurfaceTransactionStats ASurfaceTransactionStats;
static struct {
    int state;                              /* 0 not looked up, 1 there, -1 not */
    ASurfaceControl *(*from_window)(ANativeWindow *, const char *);
    void (*release)(ASurfaceControl *);
    ASurfaceTransaction *(*create)(void);
    void (*destroy)(ASurfaceTransaction *);
    void (*apply)(ASurfaceTransaction *);
    void (*reparent)(ASurfaceTransaction *, ASurfaceControl *, ASurfaceControl *);
    void (*on_complete)(ASurfaceTransaction *, void *, void (*)(void *, ASurfaceTransactionStats *));
    void (*buffer)(ASurfaceTransaction *, ASurfaceControl *, AHardwareBuffer *, int);
    void (*geometry)(ASurfaceTransaction *, ASurfaceControl *, const ARect *, const ARect *, int32_t);
    void (*rate)(ASurfaceTransaction *, ASurfaceControl *, float, int8_t);
    void (*opaque)(ASurfaceTransaction *, ASurfaceControl *, int);
    int64_t (*latched)(ASurfaceTransactionStats *);
    int (*fence)(ASurfaceTransactionStats *, ASurfaceControl *);
    int64_t (*acquired)(ASurfaceTransactionStats *, ASurfaceControl *);        /* when the graphics chip was done; may be missing */
} sc;

/* For the machine's pace (host.c), by screen: how long the last picture lay ready before the display took it, and how old its buttons were
 * when it was ready, in microseconds; how many such pictures there were. Only those sent as soon as the machine had made them. */
static struct { atomic_int slack, age; atomic_uint n; } ready[2];

static int direct_there(void) {
    if (sc.state) return sc.state > 0;
    void *h = dlopen("libandroid.so", RTLD_NOW);
    if (!h) h = RTLD_DEFAULT;
    int ok = 1;
#define GET(f, name) ok &= (*(void **)&sc.f = dlsym(h, name)) != 0
    GET(from_window, "ASurfaceControl_createFromWindow"); GET(release, "ASurfaceControl_release");
    GET(create, "ASurfaceTransaction_create"); GET(destroy, "ASurfaceTransaction_delete"); GET(apply, "ASurfaceTransaction_apply");
    GET(reparent, "ASurfaceTransaction_reparent"); GET(on_complete, "ASurfaceTransaction_setOnComplete"); GET(buffer, "ASurfaceTransaction_setBuffer");
    GET(geometry, "ASurfaceTransaction_setGeometry"); GET(rate, "ASurfaceTransaction_setFrameRate"); GET(opaque, "ASurfaceTransaction_setBufferTransparency");
    GET(latched, "ASurfaceTransactionStats_getLatchTime"); GET(fence, "ASurfaceTransactionStats_getPreviousReleaseFenceFd");
#undef GET
    *(void **)&sc.acquired = dlsym(h, "ASurfaceTransactionStats_getAcquireTime");
    sc.state = ok ? 1 : -1;
    return ok;
}

#define DIRECT_BUFS 6
typedef struct Direct Direct;
typedef struct { Direct *d; int prev; s64 born, sent; } DirectSent;     /* sent: 0 when its time has nothing to do with the machine's */
struct Direct {
    pthread_mutex_t mu;
    ASurfaceControl *c;
    struct { AHardwareBuffer *b; int w, h, gpu, busy, fence; u32 used; } buf[DIRECT_BUFS];
    int screen, prompt;                     /* prompt: what is sent now was made just now */
    int last, refs;                         /* the buffer sent last; the owner and every picture on its way */
    u32 seq;
    float rate;
    atomic_int delay10;                     /* from the buttons being read to the display taking the picture, in 0.1 ms */
};

static void direct_unref(Direct *d) {       /* mu held; gives it up */
    int left = --d->refs;
    pthread_mutex_unlock(&d->mu);
    if (left) return;
    for (int i = 0; i < DIRECT_BUFS; i++) { if (d->buf[i].fence >= 0) close(d->buf[i].fence); if (d->buf[i].b) AHardwareBuffer_release(d->buf[i].b); }
    sc.release(d->c);
    pthread_mutex_destroy(&d->mu);
    free(d);
}
/* any thread: the display took this picture, or a later one; the one before it is free once its fence says so */
static void direct_done(void *p, ASurfaceTransactionStats *st) {
    DirectSent *s = p;
    Direct *d = s->d;
    int64_t at = sc.latched(st);
    pthread_mutex_lock(&d->mu);
    if (s->prev >= 0) {
        if (d->buf[s->prev].fence >= 0) close(d->buf[s->prev].fence);
        d->buf[s->prev].fence = sc.fence(st, d->c);
        d->buf[s->prev].busy = 0;
    }
    if (at > 0 && s->born && at > s->born && at - s->born < 500000000) {
        int was = atomic_load(&d->delay10), now = (int)((at - s->born) / 100000);
        atomic_store(&d->delay10, was ? was + (now - was) / 8 : now);
    }
    if (at > 0 && s->sent && s->born) {
        s64 done = sc.acquired ? sc.acquired(st, d->c) : 0, t = done > s->sent && done < at ? done : s->sent;
        if (at > t && at - t < 100000000) {
            atomic_store(&ready[d->screen].slack, (int)((at - t) / 1000)); atomic_store(&ready[d->screen].age, (int)((t - s->born) / 1000));
            atomic_fetch_add(&ready[d->screen].n, 1);
        }
    }
    free(s);
    direct_unref(d);
}

static Direct *direct_open(ANativeWindow *w, int screen) {
    if (!direct_there()) return 0;
    Direct *d = calloc(1, sizeof *d);
    if (!d) return 0;
    d->c = sc.from_window(w, "TwinNative");
    if (!d->c) { free(d); return 0; }
    pthread_mutex_init(&d->mu, 0);
    d->last = -1; d->refs = 1; d->screen = screen;
    for (int i = 0; i < DIRECT_BUFS; i++) d->buf[i].fence = -1;
    return d;
}
static void direct_close(Direct *d) {
    ASurfaceTransaction *t = sc.create();
    if (t) { sc.reparent(t, d->c, 0); sc.apply(t); sc.destroy(t); }
    pthread_mutex_lock(&d->mu);
    direct_unref(d);
}

/* A picture to draw into: its memory and row length in pixels (gpu: neither, the graphics chip draws into the buffer itself); -1 when all are still in use, -2 when it doesn't work here. */
static int direct_begin(Direct *d, int w, int h, int gpu, u32 **px, int *stride) {
    int k = -1;
    pthread_mutex_lock(&d->mu);
    for (int i = 0; i < DIRECT_BUFS; i++) {
        if (d->buf[i].busy) continue;
        if (d->buf[i].fence >= 0) {
            struct pollfd f = {d->buf[i].fence, POLLIN, 0};
            if (poll(&f, 1, 0) == 0) continue;
            close(d->buf[i].fence); d->buf[i].fence = -1;
        }
        if (k < 0 || d->buf[i].used < d->buf[k].used) k = i;
    }
    if (k >= 0) d->buf[k].busy = 1;
    pthread_mutex_unlock(&d->mu);
    if (k < 0) return -1;
    if (d->buf[k].b && (d->buf[k].w != w || d->buf[k].h != h || d->buf[k].gpu != gpu)) { AHardwareBuffer_release(d->buf[k].b); d->buf[k].b = 0; }
    if (!d->buf[k].b) {
        AHardwareBuffer_Desc q = {.width = (u32)w, .height = (u32)h, .layers = 1, .format = AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM,
                                  .usage = (gpu ? AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT : AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN) | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY};
        if (AHardwareBuffer_allocate(&q, &d->buf[k].b)) {
            q.usage &= ~(u64)AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY;
            if (AHardwareBuffer_allocate(&q, &d->buf[k].b)) { d->buf[k].b = 0; d->buf[k].busy = 0; return -2; }
        }
        d->buf[k].w = w; d->buf[k].h = h; d->buf[k].gpu = gpu;
    }
    if (gpu) return k;
    AHardwareBuffer_Desc q;
    AHardwareBuffer_describe(d->buf[k].b, &q);
    void *at = 0;
    if (AHardwareBuffer_lock(d->buf[k].b, AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN, -1, 0, &at) || !at) { d->buf[k].busy = 0; return -2; }
    *px = at; *stride = (int)q.stride;
    return k;
}
static void direct_cancel(Direct *d, int k) { if (!d->buf[k].gpu) AHardwareBuffer_unlock(d->buf[k].b, 0); pthread_mutex_lock(&d->mu); d->buf[k].busy = 0; pthread_mutex_unlock(&d->mu); }
/* fence: what to wait for before showing it, or -1; it is taken over */
static void direct_end(Direct *d, int k, int vw, int vh, float rate, s64 born, int fence) {
    if (!d->buf[k].gpu) AHardwareBuffer_unlock(d->buf[k].b, 0);
    ASurfaceTransaction *t = sc.create();
    DirectSent *s = malloc(sizeof *s);
    if (!t || !s) { free(s); if (t) sc.destroy(t); if (fence >= 0) close(fence); d->buf[k].busy = 0; return; }
    ARect from = {0, 0, d->buf[k].w, d->buf[k].h}, to = {0, 0, vw, vh};
    sc.buffer(t, d->c, d->buf[k].b, fence);
    sc.geometry(t, d->c, &from, &to, 0);
    sc.opaque(t, d->c, 2);
    if (rate != d->rate) { sc.rate(t, d->c, rate, 0); d->rate = rate; }
    pthread_mutex_lock(&d->mu);
    *s = (DirectSent){d, d->last, born, d->prompt ? now_ns() : 0};
    d->last = k; d->buf[k].used = ++d->seq; d->refs++;
    pthread_mutex_unlock(&d->mu);
    sc.on_complete(t, s, direct_done);
    sc.apply(t);
    sc.destroy(t);
}
