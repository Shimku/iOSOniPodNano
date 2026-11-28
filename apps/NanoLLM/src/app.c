/* NanoLLM for iOS on iPod nano: a story-writing language model app.
 * Plain C over the Objective-C runtime, so it builds on Linux or macOS with
 * clang + ld64 and no iPhone SDK. Targets iPhone OS 3.1 (armv6) and later. */
#include "objc_c.h"
#include "llm_sys.h"
#include "llm.h"

/* ---- mach memory stats (Darwin 32-bit ABI) ---- */
typedef unsigned int mach_port_t;
extern mach_port_t mach_task_self_;
mach_port_t mach_host_self(void);
int task_info(mach_port_t, int, int *, unsigned *);
int host_statistics(mach_port_t, int, int *, unsigned *);

static void mem_stats(unsigned *rss_kb, unsigned *free_kb)
{
    int ti[8]; unsigned n = 8;
    *rss_kb = 0; *free_kb = 0;
    if (task_info(mach_task_self_, 4 /* TASK_BASIC_INFO */, ti, &n) == 0) *rss_kb = (unsigned)ti[2] / 1024u;
    int vm[15]; unsigned c = 15;
    if (host_statistics(mach_host_self(), 2 /* HOST_VM_INFO */, vm, &c) == 0) *free_kb = (unsigned)vm[0] * 4u;
}

/* ---- debug log to the kernel console (shows in NanoEmu's output) ---- */
long write(int, const void *, size_t);
static int g_dbg_fd = -2;
static void dbg(const char *fmt, ...)
{
    char b[200];
    va_list ap;
    if (g_dbg_fd == -2) g_dbg_fd = open("/dev/console", 1);
    if (g_dbg_fd < 0) return;
    va_start(ap, fmt);
    int vsnprintf(char *, size_t, const char *, va_list);
    int n = vsnprintf(b, sizeof b - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof b - 2) n = (int)sizeof b - 2;
    b[n++] = '\n';
    write(g_dbg_fd, b, (size_t)n);
}

/* ---- shared state (main thread <-> worker) ---- */
#define OUT_MAX 12288
static char g_out[OUT_MAX];
static volatile int g_out_len;
static volatile int g_running, g_stop;
static volatile double g_tps;
static volatile int g_ntok;
static char g_prompt[256];
static char g_status[160];
static char g_err[128];
static int g_model_sel;              /* index into g_models */
static llm_t *g_llm; static int g_llm_sel = -1;

typedef struct { const char *file, *label; int kv16, max_seq; } model_def_t;
static const model_def_t g_models[] = {
    { "stories260K", "260K", 0, 0 },     /* tiny, custom 512-token vocab */
    { "stories15M", "15M", 1, 256 },
    { "stories42M", "42M", 1, 256 },
};
#define NMODELS (int)(sizeof g_models / sizeof g_models[0])
static int g_have[NMODELS];

static id g_window, g_field, g_text, g_status_lbl, g_button, g_seg, g_delegate;

static const char *const k_starts[] = {
    "Once upon a time, a little robot",
    "The cat found a tiny door",
    "Tom and Mia went to the beach",
    "A small dragon wanted to fly",
    "One day, the sun did not come up",
};

static void out_reset(void) { g_out_len = 0; g_out[0] = 0; }
static void out_append(const char *s)
{
    int n = g_out_len;
    for (; *s && n < OUT_MAX - 1; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '\n' || c == '\t' || (c >= 32 && c < 127)) g_out[n++] = (char)c;
    }
    g_out[n] = 0;
    __sync_synchronize();
    g_out_len = n;
}

static const char *bundle_path(const char *name, const char *ext)
{
    id b = MSG0(CLS("NSBundle"), "mainBundle");
    id p = ((id (*)(id, SEL, id, id))objc_msgSend)(b, SL("pathForResource:ofType:"), NSSTR(name), NSSTR(ext));
    return p ? (const char *)MSG0(p, "UTF8String") : 0;
}

static void set_status(void)
{
    unsigned rss, fre;
    llm_info_t in;
    mem_stats(&rss, &fre);
    unsigned heap_kb = 0;
    if (g_llm) { llm_info(g_llm, &in); heap_kb = (unsigned)(in.heap_bytes / 1024u); }
    if (g_running)
        snprintf(g_status, sizeof g_status, "%s  %d tok  %d.%d tok/s  free %u KB",
                 g_models[g_model_sel].label, g_ntok, (int)g_tps, (int)(g_tps * 10) % 10, fre);
    else if (g_llm)
        snprintf(g_status, sizeof g_status, "%s  %d tok  %d.%d tok/s  heap %u KB  free %u KB",
                 g_models[g_model_sel].label, g_ntok, (int)g_tps, (int)(g_tps * 10) % 10, heap_kb, fre);
    else
        snprintf(g_status, sizeof g_status, "%s model ready  free %u KB", g_models[g_model_sel].label, fre);
    MSG1(g_status_lbl, "setText:", NSSTR(g_status));
}

/* ---- worker thread ---- */
static int on_token(const char *piece, int n, double tps, void *user)
{
    (void)user;
    out_append(piece);
    g_ntok = n; g_tps = tps;
    if (n <= 3 || (n % 16) == 0) dbg("NanoLLM: tok %d %.2f tok/s", n, tps);
    id pool = MSG0(MSG0(CLS("NSAutoreleasePool"), "alloc"), "init");
    ((void (*)(id, SEL, SEL, id, BOOL))objc_msgSend)(g_delegate, SL("performSelectorOnMainThread:withObject:waitUntilDone:"),
                                                     SL("refresh:"), nil, NO);
    MSG0(pool, "release");
    return g_stop;
}

static void worker(id self, SEL _cmd, id arg)
{
    (void)self; (void)_cmd; (void)arg;
    id pool = MSG0(MSG0(CLS("NSAutoreleasePool"), "alloc"), "init");
    int sel = g_model_sel;
    dbg("NanoLLM: worker start model=%d prompt='%s'", sel, g_prompt);
    if (g_llm_sel != sel) {
        if (g_llm) { llm_close(g_llm); g_llm = 0; g_llm_sel = -1; }
        const char *mp = bundle_path(g_models[sel].file, "bin");
        const char *tp = bundle_path(sel == 0 ? "tok512" : "tokenizer", "bin");
        if (!mp) snprintf(g_err, sizeof g_err, "The %s model is not installed in this app.", g_models[sel].label);
        else if (!tp) snprintf(g_err, sizeof g_err, "The tokenizer file is missing from this app.");
        else {
            g_llm = llm_open(mp, tp, g_models[sel].kv16, g_models[sel].max_seq, g_err, sizeof g_err);
            if (g_llm) g_llm_sel = sel;
        }
        dbg("NanoLLM: open %s -> %p (%s)", g_models[sel].file, (void *)g_llm, g_llm ? "ok" : g_err);
    }
    if (g_llm) {
        /* the prompt is echoed through on_token as it is fed to the model */
        llm_generate(g_llm, g_prompt, 0, 0.8f, 0.9f, (uint64_t)(llm_now() * 1000.0), on_token, 0);
    } else {
        out_reset();
        out_append("Could not start: ");
        out_append(g_err);
    }
    g_running = 0;
    ((void (*)(id, SEL, SEL, id, BOOL))objc_msgSend)(g_delegate, SL("performSelectorOnMainThread:withObject:waitUntilDone:"),
                                                     SL("refresh:"), nil, NO);
    MSG0(pool, "release");
}

/* ---- UI actions ---- */
static void refresh(id self, SEL _cmd, id arg)
{
    (void)self; (void)_cmd; (void)arg;
    static char snap[OUT_MAX];
    int n = g_out_len;                    /* worker publishes the length last */
    __sync_synchronize();
    if (n < 0 || n >= OUT_MAX) n = 0;
    memcpy(snap, g_out, (size_t)n);
    snap[n] = 0;
    MSG1(g_text, "setText:", NSSTR(snap));
    if (n > 0) {
        NSRange r = { (unsigned)n - 1u, 1u };
        ((void (*)(id, SEL, NSRange))objc_msgSend)(g_text, SL("scrollRangeToVisible:"), r);
    }
    ((void (*)(id, SEL, id, int))objc_msgSend)(g_button, SL("setTitle:forState:"), NSSTR(g_running ? "Stop" : "Write"), 0);
    set_status();
}

static void start_story(void)
{
    if (g_running) { g_stop = 1; return; }
    const char *t = (const char *)MSG0(MSG0(g_field, "text"), "UTF8String");
    size_t n = 0;
    if (t) for (; t[n] && n < sizeof g_prompt - 1; n++) g_prompt[n] = t[n];
    g_prompt[n] = 0;
    while (n && g_prompt[n - 1] == ' ') g_prompt[--n] = 0;
    if (!n) {
        static unsigned k;
        const char *s = k_starts[(k++ + (unsigned)llm_now()) % 5u];
        for (n = 0; s[n] && n < sizeof g_prompt - 1; n++) g_prompt[n] = s[n];
        g_prompt[n] = 0;
        MSG1(g_field, "setText:", NSSTR(g_prompt));
    }
    out_reset();
    g_stop = 0; g_ntok = 0; g_tps = 0; g_running = 1;
    MSG0(g_field, "resignFirstResponder");
    ((void (*)(id, SEL, SEL, id, id))objc_msgSend)(CLS("NSThread"), SL("detachNewThreadSelector:toTarget:withObject:"),
                                                   SL("worker:"), g_delegate, nil);
    refresh(nil, 0, nil);
}

static BOOL should_return(id self, SEL _cmd, id field)
{
    (void)self; (void)_cmd; (void)field;
    start_story();
    return NO;
}
static void go_pressed(id self, SEL _cmd, id sender) { (void)self; (void)_cmd; (void)sender; start_story(); }

static void model_changed(id self, SEL _cmd, id sender)
{
    (void)self; (void)_cmd;
    int i = (int)(intptr_t)MSG0(sender, "selectedSegmentIndex");
    if (g_running) {   /* finish the current story first */
        ((void (*)(id, SEL, int))objc_msgSend)(sender, SL("setSelectedSegmentIndex:"), g_model_sel);
        return;
    }
    if (i >= 0 && i < NMODELS) g_model_sel = i;
    set_status();
}

static void mem_warning(id self, SEL _cmd, id app)
{
    (void)self; (void)_cmd; (void)app;
    if (g_running) g_stop = 1;
}

static id label(CGRect r, CGFloat size, id color)
{
    id l = MSGR(MSG0(CLS("UILabel"), "alloc"), "initWithFrame:", r);
    MSG1(l, "setFont:", MSGF(CLS("UIFont"), "systemFontOfSize:", size));
    MSG1(l, "setTextColor:", color);
    MSG1(l, "setBackgroundColor:", MSG0(CLS("UIColor"), "clearColor"));
    return l;
}

static id rgb(float r, float g, float b)
{
    return ((id (*)(id, SEL, CGFloat, CGFloat, CGFloat, CGFloat))objc_msgSend)(CLS("UIColor"),
        SL("colorWithRed:green:blue:alpha:"), r, g, b, 1.0f);
}

static void did_finish(id self, SEL _cmd, id app)
{
    (void)_cmd; (void)app;
    g_delegate = self;
    CGRect sb, af;
    objc_msgSend_stret(&sb, MSG0(CLS("UIScreen"), "mainScreen"), SL("bounds"));
    objc_msgSend_stret(&af, MSG0(CLS("UIScreen"), "mainScreen"), SL("applicationFrame"));
    CGFloat W = af.size.w, H = af.size.h, y0 = af.origin.y;

    g_window = MSGR(MSG0(CLS("UIWindow"), "alloc"), "initWithFrame:", sb);
    MSG1(g_window, "setBackgroundColor:", rgb(0.96f, 0.95f, 0.91f));

    id bar = MSGR(MSG0(CLS("UINavigationBar"), "alloc"), "initWithFrame:", R(0, y0, W, 44));
    id item = MSG1(MSG0(CLS("UINavigationItem"), "alloc"), "initWithTitle:", NSSTR("NanoLLM"));
    ((void (*)(id, SEL, id, BOOL))objc_msgSend)(bar, SL("pushNavigationItem:animated:"), item, NO);
    MSG1(g_window, "addSubview:", bar);

    /* model picker: only models that are in the bundle are enabled */
    id items = ((id (*)(id, SEL, ...))objc_msgSend)(CLS("NSArray"), SL("arrayWithObjects:"),
        NSSTR(g_models[0].label), NSSTR(g_models[1].label), NSSTR(g_models[2].label), nil);
    g_seg = MSG1(MSG0(CLS("UISegmentedControl"), "alloc"), "initWithItems:", items);
    MSGI(g_seg, "setSegmentedControlStyle:", 2);
    MSGR(g_seg, "setFrame:", R(6, y0 + 50, W - 12, 28));
    int first = -1;
    for (int i = 0; i < NMODELS; i++) {
        g_have[i] = bundle_path(g_models[i].file, "bin") != 0;
        ((void (*)(id, SEL, BOOL, int))objc_msgSend)(g_seg, SL("setEnabled:forSegmentAtIndex:"), g_have[i] ? YES : NO, i);
    }
    if (g_have[1]) first = 1;                 /* prefer 15M */
    for (int i = 0; i < NMODELS && first < 0; i++) if (g_have[i]) first = i;
    g_model_sel = first < 0 ? 1 : first;
    MSGI(g_seg, "setSelectedSegmentIndex:", g_model_sel);
    ((void (*)(id, SEL, id, SEL, int))objc_msgSend)(g_seg, SL("addTarget:action:forControlEvents:"), self, SL("modelChanged:"), 1 << 12);
    MSG1(g_window, "addSubview:", g_seg);

    g_field = MSGR(MSG0(CLS("UITextField"), "alloc"), "initWithFrame:", R(6, y0 + 84, W - 76, 30));
    MSGI(g_field, "setBorderStyle:", 3);
    MSG1(g_field, "setPlaceholder:", NSSTR("Start a story..."));
    MSG1(g_field, "setFont:", MSGF(CLS("UIFont"), "systemFontOfSize:", 14));
    MSGI(g_field, "setReturnKeyType:", 1);       /* Go */
    MSGI(g_field, "setAutocorrectionType:", 1);
    MSGI(g_field, "setClearButtonMode:", 1);
    MSG1(g_field, "setDelegate:", self);
    MSG1(g_window, "addSubview:", g_field);

    g_button = MSGI(CLS("UIButton"), "buttonWithType:", 1);
    MSGR(g_button, "setFrame:", R(W - 66, y0 + 84, 60, 30));
    ((void (*)(id, SEL, id, int))objc_msgSend)(g_button, SL("setTitle:forState:"), NSSTR("Write"), 0);
    ((void (*)(id, SEL, id, SEL, int))objc_msgSend)(g_button, SL("addTarget:action:forControlEvents:"), self, SL("goPressed:"), 1 << 6);
    MSG1(g_window, "addSubview:", g_button);

    CGFloat ty = y0 + 120, th = H - (ty - y0) - 22;
    g_text = MSGR(MSG0(CLS("UITextView"), "alloc"), "initWithFrame:", R(0, ty, W, th));
    ((void (*)(id, SEL, BOOL))objc_msgSend)(g_text, SL("setEditable:"), NO);
    MSG1(g_text, "setFont:", ((id (*)(id, SEL, id, CGFloat))objc_msgSend)(CLS("UIFont"), SL("fontWithName:size:"), NSSTR("Georgia"), 14.0f));
    MSG1(g_text, "setBackgroundColor:", MSG0(CLS("UIColor"), "whiteColor"));
    MSG1(g_text, "setText:", NSSTR("Type the start of a story and press Write, or leave it empty for a surprise.\n\n"
                                   "The 15M model is a 15-million-parameter TinyStories model by Andrej Karpathy, "
                                   "running entirely on this iPod."));
    MSG1(g_window, "addSubview:", g_text);

    g_status_lbl = label(R(4, y0 + H - 20, W - 8, 18), 10, rgb(0.35f, 0.35f, 0.35f));
    MSG1(g_window, "addSubview:", g_status_lbl);
    set_status();

    MSG0(g_window, "makeKeyAndVisible");
}

int main(int argc, char **argv)
{
    id pool = MSG0(MSG0(CLS("NSAutoreleasePool"), "alloc"), "init");
    Class c = objc_allocateClassPair((Class)CLS("NSObject"), "NanoLLMDelegate", 0);
    class_addMethod(c, SL("applicationDidFinishLaunching:"), (IMP)did_finish, "v@:@");
    class_addMethod(c, SL("applicationDidReceiveMemoryWarning:"), (IMP)mem_warning, "v@:@");
    class_addMethod(c, SL("textFieldShouldReturn:"), (IMP)should_return, "c@:@");
    class_addMethod(c, SL("goPressed:"), (IMP)go_pressed, "v@:@");
    class_addMethod(c, SL("modelChanged:"), (IMP)model_changed, "v@:@");
    class_addMethod(c, SL("refresh:"), (IMP)refresh, "v@:@");
    class_addMethod(c, SL("worker:"), (IMP)worker, "v@:@");
    objc_registerClassPair(c);
    int r = UIApplicationMain(argc, argv, nil, NSSTR("NanoLLMDelegate"));
    MSG0(pool, "release");
    return r;
}
