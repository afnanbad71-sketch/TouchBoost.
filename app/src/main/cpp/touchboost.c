/*
 * TouchBoost native engine.
 *
 * Runs inside the Shizuku user-service process (shell privileges).
 *  1. Creates a virtual touchscreen with /dev/uinput that copies the real one's capabilities.
 *  2. Takes exclusive control (EVIOCGRAB) of the real touchscreen.
 *  3. Forwards every event to the virtual touchscreen, but scales each finger's movement
 *     relative to where that finger first touched down.
 *
 * Safety: the virtual device is created BEFORE the grab. If this process dies for any
 * reason the kernel closes the file descriptors, which releases the grab automatically.
 */
#include <jni.h>
#include <android/log.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <dirent.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <time.h>

#define TAG "TouchBoost"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define MAXSLOT 32
#define OUTCAP 512

typedef struct {
    int active;
    int gotX, gotY;
    int downX, downY;
    int scale;
} Slot;

static int g_pfd = -1;   /* physical touchscreen */
static int g_ufd = -1;   /* virtual touchscreen (uinput) */
static int g_slots = 10;
static int g_cur = 0;
static int g_minX, g_maxX, g_minY, g_maxY;
static atomic_int g_scale = 1000;
static atomic_int g_stop = 0;
static Slot g_s[MAXSLOT];

static int testbit(const unsigned char *a, int bit) {
    return (a[bit >> 3] >> (bit & 7)) & 1;
}

static void append(char *buf, size_t cap, size_t *n, const char *fmt, ...) {
    if (*n >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(buf + *n, cap - *n, fmt, ap);
    va_end(ap);
    if (w > 0) {
        *n += (size_t) w;
        if (*n > cap) *n = cap;
    }
}

static int open_uinput(int *err) {
    const char *paths[] = {"/dev/uinput", "/dev/input/uinput", "/dev/misc/uinput"};
    int first = 0;
    for (int i = 0; i < 3; i++) {
        int fd = open(paths[i], O_WRONLY | O_CLOEXEC);
        if (fd >= 0) return fd;
        if (i == 0) first = errno;
    }
    *err = first;
    return -1;
}

static void grab(int fd, int on) {
    ioctl(fd, EVIOCGRAB, (unsigned long) on);
}

static void cleanup(void) {
    if (g_pfd >= 0) {
        grab(g_pfd, 0);
        close(g_pfd);
        g_pfd = -1;
    }
    if (g_ufd >= 0) {
        ioctl(g_ufd, UI_DEV_DESTROY);
        close(g_ufd);
        g_ufd = -1;
    }
}

static jstring jstr(JNIEnv *env, const char *s) {
    return (*env)->NewStringUTF(env, s);
}

/* ------------------------------------------------------------------ probe */

JNIEXPORT jstring JNICALL
Java_com_touchboost_app_Native_probe(JNIEnv *env, jclass cls, jboolean testGrab) {
    char out[6144];
    size_t n = 0;
    out[0] = 0;

    DIR *d = opendir("/dev/input");
    if (!d) {
        append(out, sizeof out, &n, "error|cannot list /dev/input: %s\n", strerror(errno));
    } else {
        struct dirent *e;
        int grabTested = 0;
        while ((e = readdir(d)) != NULL) {
            if (strncmp(e->d_name, "event", 5) != 0) continue;
            char path[64];
            snprintf(path, sizeof path, "/dev/input/%s", e->d_name);
            int fd = open(path, O_RDONLY | O_CLOEXEC);
            if (fd < 0) {
                append(out, sizeof out, &n, "%s|open failed: %s|0|0|0|0|0\n", path, strerror(errno));
                continue;
            }
            char name[80] = "?";
            ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
            for (char *p = name; *p; p++) if (*p == '|' || *p == '\n') *p = '_';

            unsigned char abs[ABS_MAX / 8 + 1];
            memset(abs, 0, sizeof abs);
            ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs), abs);
            unsigned char prop[INPUT_PROP_MAX / 8 + 1];
            memset(prop, 0, sizeof prop);
            ioctl(fd, EVIOCGPROP(sizeof prop), prop);

            int touch = testbit(abs, ABS_MT_POSITION_X) && testbit(abs, ABS_MT_POSITION_Y) &&
                        testbit(abs, ABS_MT_SLOT);
            int direct = testbit(prop, INPUT_PROP_DIRECT);
            struct input_absinfo ax, ay, as;
            memset(&ax, 0, sizeof ax);
            memset(&ay, 0, sizeof ay);
            memset(&as, 0, sizeof as);
            if (touch) {
                ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &ax);
                ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &ay);
                ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &as);
            }
            append(out, sizeof out, &n, "%s|%s|%d|%d|%d|%d|%d\n", path, name, touch, direct,
                   as.maximum + 1, ax.maximum, ay.maximum);

            if (testGrab && touch && direct && !grabTested) {
                grabTested = 1;
                int r = ioctl(fd, EVIOCGRAB, (unsigned long) 1);
                int er = errno;
                if (r == 0) grab(fd, 0);
                append(out, sizeof out, &n, "grab|%s\n", r == 0 ? "ok" : strerror(er));
            }
            close(fd);
        }
        closedir(d);
    }

    int uerr = 0;
    int u = open_uinput(&uerr);
    if (u >= 0) {
        close(u);
        append(out, sizeof out, &n, "uinput|ok\n");
    } else {
        append(out, sizeof out, &n, "uinput|%s\n", strerror(uerr));
    }
    return jstr(env, out);
}

/* ------------------------------------------------------------------ setup */

JNIEXPORT jstring JNICALL
Java_com_touchboost_app_Native_setup(JNIEnv *env, jclass cls, jstring jpath, jint scale) {
    char err[200];
    err[0] = 0;
    const char *path = (*env)->GetStringUTFChars(env, jpath, NULL);

    cleanup();
    atomic_store(&g_scale, scale);
    atomic_store(&g_stop, 0);
    memset(g_s, 0, sizeof g_s);

    g_pfd = open(path, O_RDONLY | O_CLOEXEC);
    if (g_pfd < 0) {
        snprintf(err, sizeof err, "cannot open %s: %s", path, strerror(errno));
        goto fail;
    }

    unsigned char abs[ABS_MAX / 8 + 1];
    memset(abs, 0, sizeof abs);
    ioctl(g_pfd, EVIOCGBIT(EV_ABS, sizeof abs), abs);
    if (!(testbit(abs, ABS_MT_POSITION_X) && testbit(abs, ABS_MT_POSITION_Y) &&
          testbit(abs, ABS_MT_SLOT))) {
        snprintf(err, sizeof err, "%s is not a type-B multitouch screen", path);
        goto fail;
    }

    struct input_absinfo ax, ay, as;
    memset(&ax, 0, sizeof ax);
    memset(&ay, 0, sizeof ay);
    memset(&as, 0, sizeof as);
    ioctl(g_pfd, EVIOCGABS(ABS_MT_POSITION_X), &ax);
    ioctl(g_pfd, EVIOCGABS(ABS_MT_POSITION_Y), &ay);
    ioctl(g_pfd, EVIOCGABS(ABS_MT_SLOT), &as);
    g_minX = ax.minimum;
    g_maxX = ax.maximum;
    g_minY = ay.minimum;
    g_maxY = ay.maximum;
    g_slots = as.maximum + 1;
    if (g_slots < 1) g_slots = 1;
    if (g_slots > MAXSLOT) g_slots = MAXSLOT;
    g_cur = (as.value >= 0 && as.value < MAXSLOT) ? as.value : 0;

    int uerr = 0;
    g_ufd = open_uinput(&uerr);
    if (g_ufd < 0) {
        snprintf(err, sizeof err, "cannot open /dev/uinput: %s", strerror(uerr));
        goto fail;
    }

    ioctl(g_ufd, UI_SET_EVBIT, EV_SYN);
    ioctl(g_ufd, UI_SET_EVBIT, EV_KEY);
    ioctl(g_ufd, UI_SET_EVBIT, EV_ABS);

    unsigned char key[KEY_MAX / 8 + 1];
    memset(key, 0, sizeof key);
    ioctl(g_pfd, EVIOCGBIT(EV_KEY, sizeof key), key);
    for (int code = 0; code <= KEY_MAX; code++) {
        if (testbit(key, code)) ioctl(g_ufd, UI_SET_KEYBIT, code);
    }
    ioctl(g_ufd, UI_SET_KEYBIT, BTN_TOUCH);

    struct uinput_user_dev uidev;
    memset(&uidev, 0, sizeof uidev);
    snprintf(uidev.name, UINPUT_MAX_NAME_SIZE, "TouchBoost Virtual Touchscreen");
    uidev.id.bustype = BUS_VIRTUAL;
    uidev.id.vendor = 0x1d6b;
    uidev.id.product = 0x0104;
    uidev.id.version = 1;

    for (int code = 0; code <= ABS_MAX; code++) {
        if (!testbit(abs, code)) continue;
        ioctl(g_ufd, UI_SET_ABSBIT, code);
        struct input_absinfo ai;
        memset(&ai, 0, sizeof ai);
        if (ioctl(g_pfd, EVIOCGABS(code), &ai) == 0) {
            uidev.absmin[code] = ai.minimum;
            uidev.absmax[code] = ai.maximum;
            uidev.absfuzz[code] = ai.fuzz;
            uidev.absflat[code] = ai.flat;
        }
    }
    ioctl(g_ufd, UI_SET_PROPBIT, INPUT_PROP_DIRECT);

    if (write(g_ufd, &uidev, sizeof uidev) != (ssize_t) sizeof uidev) {
        snprintf(err, sizeof err, "uinput setup write failed: %s", strerror(errno));
        goto fail;
    }
    if (ioctl(g_ufd, UI_DEV_CREATE) < 0) {
        snprintf(err, sizeof err, "UI_DEV_CREATE failed: %s", strerror(errno));
        goto fail;
    }

    /* Give the system time to register the virtual screen before we take the real one. */
    usleep(500000);

    if (ioctl(g_pfd, EVIOCGRAB, (unsigned long) 1) < 0) {
        snprintf(err, sizeof err, "cannot grab touchscreen: %s", strerror(errno));
        goto fail;
    }

    (*env)->ReleaseStringUTFChars(env, jpath, path);
    LOGI("engine ready on %s (%dx%d, %d slots)", path, g_maxX, g_maxY, g_slots);
    return jstr(env, "");

fail:
    (*env)->ReleaseStringUTFChars(env, jpath, path);
    cleanup();
    return jstr(env, err);
}

/* ------------------------------------------------------------------- loop */

static int xf(int down, int cur, int scale, int mn, int mx) {
    long long v = (long long) down + ((long long) (cur - down) * scale) / 1000;
    if (v < mn) v = mn;
    if (v > mx) v = mx;
    return (int) v;
}

static int active_count(void) {
    int c = 0;
    for (int i = 0; i < g_slots; i++) c += g_s[i].active ? 1 : 0;
    return c;
}

static long elapsed_ms(const struct timespec *t0) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (t.tv_sec - t0->tv_sec) * 1000L + (t.tv_nsec - t0->tv_nsec) / 1000000L;
}

static int flush(struct input_event *ob, int *on) {
    int ok = 1;
    if (*on > 0) {
        ssize_t w = write(g_ufd, ob, (size_t) *on * sizeof(struct input_event));
        if (w < 0 && errno != EAGAIN && errno != EINTR) ok = 0;
        *on = 0;
    }
    return ok;
}

/* Lift every finger on the virtual screen (used after the kernel reports dropped events). */
static void release_all(struct input_event *ob, int *on) {
    int any = 0;
    for (int i = 0; i < g_slots; i++) {
        if (!g_s[i].active) continue;
        any = 1;
        struct input_event e;
        memset(&e, 0, sizeof e);
        e.type = EV_ABS; e.code = ABS_MT_SLOT; e.value = i;
        ob[(*on)++] = e;
        e.code = ABS_MT_TRACKING_ID; e.value = -1;
        ob[(*on)++] = e;
        g_s[i].active = 0;
    }
    if (any) {
        struct input_event s;
        memset(&s, 0, sizeof s);
        s.type = EV_SYN; s.code = SYN_REPORT; s.value = 0;
        ob[(*on)++] = s;
        flush(ob, on);
    }
    memset(g_s, 0, sizeof g_s);
}

JNIEXPORT void JNICALL
Java_com_touchboost_app_Native_loop(JNIEnv *env, jclass cls) {
    struct input_event ib[64];
    struct input_event ob[OUTCAP];
    int on = 0;
    int skip = 0;
    int stopping = 0;
    struct timespec t0;
    struct pollfd p;
    p.fd = g_pfd;
    p.events = POLLIN;
    p.revents = 0;

    for (;;) {
        if (atomic_load(&g_stop)) {
            if (!stopping) {
                stopping = 1;
                clock_gettime(CLOCK_MONOTONIC, &t0);
            }
            /* Wait (max 1 s) for fingers to lift so no touch is left hanging. */
            if (active_count() == 0 || elapsed_ms(&t0) > 1000) break;
        }

        int r = poll(&p, 1, 40);
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (r == 0) continue;
        if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) break;

        ssize_t n = read(g_pfd, ib, sizeof ib);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            break;
        }
        int cnt = (int) (n / (ssize_t) sizeof(ib[0]));
        int bad = 0;

        for (int i = 0; i < cnt; i++) {
            struct input_event e = ib[i];

            if (e.type == EV_SYN) {
                if (e.code == SYN_DROPPED) {
                    on = 0;
                    skip = 1;
                    release_all(ob, &on);
                    continue;
                }
                if (skip) {          /* discard the damaged packet */
                    if (e.code == SYN_REPORT) skip = 0;
                    on = 0;
                    continue;
                }
                if (on < OUTCAP) ob[on++] = e;
                if (e.code == SYN_REPORT) {
                    if (!flush(ob, &on)) bad = 1;
                }
                continue;
            }
            if (skip) continue;

            if (e.type == EV_ABS) {
                Slot *st = &g_s[g_cur < MAXSLOT ? g_cur : 0];
                switch (e.code) {
                    case ABS_MT_SLOT:
                        if (e.value >= 0 && e.value < MAXSLOT) g_cur = e.value;
                        break;
                    case ABS_MT_TRACKING_ID:
                        if (e.value >= 0) {
                            st->active = 1;
                            st->gotX = 0;
                            st->gotY = 0;
                            st->scale = atomic_load(&g_scale);
                        } else {
                            st->active = 0;
                        }
                        break;
                    case ABS_MT_POSITION_X:
                        if (!st->gotX) {
                            st->gotX = 1;
                            st->downX = e.value;
                            if (!st->active) {
                                st->active = 1;
                                st->scale = atomic_load(&g_scale);
                            }
                        } else {
                            e.value = xf(st->downX, e.value, st->scale, g_minX, g_maxX);
                        }
                        break;
                    case ABS_MT_POSITION_Y:
                        if (!st->gotY) {
                            st->gotY = 1;
                            st->downY = e.value;
                            if (!st->active) {
                                st->active = 1;
                                st->scale = atomic_load(&g_scale);
                            }
                        } else {
                            e.value = xf(st->downY, e.value, st->scale, g_minY, g_maxY);
                        }
                        break;
                    default:
                        break;
                }
            }
            if (on < OUTCAP - 1) ob[on++] = e;
        }
        if (bad) break;
    }
}

JNIEXPORT void JNICALL
Java_com_touchboost_app_Native_teardown(JNIEnv *env, jclass cls) {
    cleanup();
    LOGI("engine stopped");
}

JNIEXPORT void JNICALL
Java_com_touchboost_app_Native_requestStop(JNIEnv *env, jclass cls) {
    atomic_store(&g_stop, 1);
}

JNIEXPORT void JNICALL
Java_com_touchboost_app_Native_setScale(JNIEnv *env, jclass cls, jint scale) {
    atomic_store(&g_scale, scale);
}
