#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef const void *(*find_enc_fn)(const char *);
typedef int (*opt_set_fn)(void *, const char *, const char *, int);
typedef int (*open2_fn)(void *, const void *, void **);
typedef int (*send_frame_fn)(void *, const void *);
typedef void (*free_ctx_fn)(void **);

typedef int (*is_enc_fn)(const void *);
typedef int (*get_pix_fmt_fn)(const char *);
typedef void (*buf_unref_fn)(void **);
typedef void *(*frame_alloc_fn)(void);
typedef void (*frame_free_fn)(void **);
typedef int (*hw_xfer_fn)(void *, const void *, int);
typedef int (*frame_copy_props_fn)(void *, const void *);

#define MAX_TRACK 64
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static void *g_track[MAX_TRACK];

static void track_add(void *ctx) {
    int empty = -1;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_TRACK; i++) {
        if (g_track[i] == ctx) {
            pthread_mutex_unlock(&g_lock);
            return;
        }
        if (empty < 0 && g_track[i] == NULL)
            empty = i;
    }
    if (empty >= 0)
        g_track[empty] = ctx;
    pthread_mutex_unlock(&g_lock);
}

static int track_has(void *ctx) {
    int found = 0;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_TRACK; i++) {
        if (g_track[i] == ctx) {
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return found;
}

static void track_del(void *ctx) {
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_TRACK; i++) {
        if (g_track[i] == ctx)
            g_track[i] = NULL;
    }
    pthread_mutex_unlock(&g_lock);
}

static int get_pix_fmt_cached(const char *name, int *cache) {
    if (*cache >= 0)
        return *cache;
    get_pix_fmt_fn fn = (get_pix_fmt_fn)dlsym(RTLD_DEFAULT, "av_get_pix_fmt");
    if (!fn)
        return -1;
    *cache = fn(name);
    return *cache;
}

const void *avcodec_find_encoder_by_name(const char *name) {
    static find_enc_fn real_fn = NULL;
    static int logged264 = 0, logged265 = 0;
    if (!real_fn)
        real_fn = (find_enc_fn)dlsym(RTLD_NEXT, "avcodec_find_encoder_by_name");
    if (!real_fn)
        return NULL;

    const char *target = name;
    if (name && strcmp(name, "libamvenc264") == 0) {
        const char *env = getenv("OES_G12B_ENC264");
        target = (env && env[0]) ? env : "h264_v4l2m2m";
        if (!logged264) {
            logged264 = 1;
            fprintf(stderr, "[g12b-enc-shim] redirect %s -> %s\n", name, target);
        }
    } else if (name && strcmp(name, "libamvenc265") == 0) {
        const char *env = getenv("OES_G12B_ENC265");
        if (env && env[0]) {
            target = env;
            if (!logged265) {
                logged265 = 1;
                fprintf(stderr, "[g12b-enc-shim] redirect %s -> %s\n", name, target);
            }
        } else {
            if (!logged265) {
                logged265 = 1;
                fprintf(stderr, "[g12b-enc-shim] disable libamvenc265 (force HCODEC H.264)\n");
            }
            return NULL;
        }
    }
    return real_fn(target);
}

int av_opt_set(void *obj, const char *name, const char *val, int search_flags) {
    static opt_set_fn real_opt = NULL;
    static int logged_dev = 0;
    if (!real_opt)
        real_opt = (opt_set_fn)dlsym(RTLD_NEXT, "av_opt_set");
    if (!real_opt)
        return -1;

    if (name && strcmp(name, "v4l2_device") == 0 && val &&
        (strcmp(val, "/dev/amvenc_avc") == 0 || strcmp(val, "/dev/HevcEnc") == 0)) {
        if (!logged_dev) {
            logged_dev = 1;
            fprintf(stderr, "[g12b-enc-shim] rewrite v4l2_device %s -> /dev/video0\n", val);
        }
        val = "/dev/video0";
    }
    return real_opt(obj, name, val, search_flags);
}

int avcodec_open2(void *avctx, const void *codec, void **opts) {
    static open2_fn real_open2 = NULL;
    static is_enc_fn p_is_enc = NULL;
    static buf_unref_fn p_buf_unref = NULL;
    static int fmt_vulkan = -1, fmt_nv12 = -1;
    static int logged_bridge = 0;

    if (!real_open2)
        real_open2 = (open2_fn)dlsym(RTLD_NEXT, "avcodec_open2");
    if (!real_open2)
        return -1;
    if (!p_is_enc)
        p_is_enc = (is_enc_fn)dlsym(RTLD_DEFAULT, "av_codec_is_encoder");
    if (!p_buf_unref)
        p_buf_unref = (buf_unref_fn)dlsym(RTLD_DEFAULT, "av_buffer_unref");

    int vk = get_pix_fmt_cached("vulkan", &fmt_vulkan);
    int nv12 = get_pix_fmt_cached("nv12", &fmt_nv12);

    const void *c = codec ? codec : (avctx ? *(const void *const *)((const char *)avctx + 16) : NULL);
    if (avctx && c && p_is_enc && p_is_enc(c) && vk >= 0 && nv12 >= 0) {
        const char *cname = *(const char *const *)c;
        if (cname && (strcmp(cname, "h264_v4l2m2m") == 0 || strcmp(cname, "hevc_v4l2m2m") == 0)) {
            int *ppix = (int *)((char *)avctx + 136);
            void **phw = (void **)((char *)avctx + 552);
            if (*ppix == vk || *phw != NULL) {
                if (*phw != NULL && p_buf_unref)
                    p_buf_unref(phw);
                *ppix = nv12;
                track_add(avctx);
                if (!logged_bridge) {
                    logged_bridge = 1;
                    fprintf(stderr, "[g12b-enc-shim] %s open2: vulkan hwframes -> CPU nv12 download bridge enabled\n", cname);
                }
            }
        }
    }

    int rc = real_open2(avctx, codec, opts);
    if (rc < 0 && avctx)
        track_del(avctx);
    return rc;
}

int avcodec_send_frame(void *avctx, const void *frame) {
    static send_frame_fn real_send = NULL;
    static frame_alloc_fn p_alloc = NULL;
    static frame_free_fn p_free = NULL;
    static hw_xfer_fn p_xfer = NULL;
    static frame_copy_props_fn p_copy = NULL;
    static int fmt_vulkan = -1, fmt_nv12 = -1;

    if (!real_send)
        real_send = (send_frame_fn)dlsym(RTLD_NEXT, "avcodec_send_frame");
    if (!real_send)
        return -1;

    if (!avctx || !frame || !track_has(avctx))
        return real_send(avctx, frame);

    int vk = get_pix_fmt_cached("vulkan", &fmt_vulkan);
    int nv12 = get_pix_fmt_cached("nv12", &fmt_nv12);
    int ffmt = *(const int *)((const char *)frame + 116);
    if (vk < 0 || nv12 < 0 || ffmt != vk)
        return real_send(avctx, frame);

    if (!p_alloc) p_alloc = (frame_alloc_fn)dlsym(RTLD_DEFAULT, "av_frame_alloc");
    if (!p_free)  p_free  = (frame_free_fn)dlsym(RTLD_DEFAULT, "av_frame_free");
    if (!p_xfer)  p_xfer  = (hw_xfer_fn)dlsym(RTLD_DEFAULT, "av_hwframe_transfer_data");
    if (!p_copy)  p_copy  = (frame_copy_props_fn)dlsym(RTLD_DEFAULT, "av_frame_copy_props");
    if (!p_alloc || !p_free || !p_xfer || !p_copy)
        return -12;

    void *sw = p_alloc();
    if (!sw)
        return -12;

    *(int *)((char *)sw + 116) = nv12;
    int rc = p_xfer(sw, frame, 0);
    if (rc == 0)
        rc = p_copy(sw, frame);
    if (rc == 0)
        rc = real_send(avctx, sw);

    p_free(&sw);
    return rc;
}

void avcodec_free_context(void **pavctx) {
    static free_ctx_fn real_free = NULL;
    if (!real_free)
        real_free = (free_ctx_fn)dlsym(RTLD_NEXT, "avcodec_free_context");
    if (pavctx && *pavctx)
        track_del(*pavctx);
    if (real_free)
        real_free(pavctx);
}
