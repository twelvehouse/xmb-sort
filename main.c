#include <pspkernel.h>
#include <pspctrl.h>
#include <psprtc.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>

PSP_MODULE_INFO("XmbSort", 0x0800, 1, 0);
PSP_NO_CREATE_MAIN_THREAD();

typedef struct SceModule2 {
    struct SceModule2 *next;
    u16 attribute;
    u8 version[2];
    char modname[27];
    char terminal;
    u16 status;
    u16 padding;
    u32 unk_28;
    SceUID modid;
    SceUID usermod_thid;
    SceUID memid;
    SceUID mpidtext;
    SceUID mpiddata;
    void *ent_top;
    u32 ent_size;
    void *stub_top;
    u32 stub_size;
    int (*module_start)(SceSize, void *);
    int (*module_stop)(SceSize, void *);
    int (*module_bootstart)(SceSize, void *);
    int (*module_reboot_before)(void *);
    int (*module_reboot_phase)(SceSize, void *);
    u32 entry_addr;
    u32 gp_value;
    u32 text_addr;
    u32 text_size;
    u32 data_size;
    u32 bss_size;
} SceModule2;

typedef int (*STMOD_HANDLER)(SceModule2 *);
STMOD_HANDLER sctrlHENSetStartModuleHandler(STMOD_HANDLER handler);
void sctrlFlushCache(void);

int strcasecmp(const char *a, const char *b);
int strncasecmp(const char *a, const char *b, size_t n);

/* firmware 6.60/6.61 game_plugin import stubs, from Categories Lite gcpatches.c */
#define OFF_GETSTAT 0x2A88C
#define OFF_DOPEN   0x2A894
#define OFF_DREAD   0x2A8A4
/* game_plugin named event handler table {name, func, 0}: OnCursorMoveListMS slot */
#define OFF_EVT_CURSOR_MS 0x2E1AC

static STMOD_HANDLER previous;
static char logpath[48] = "ef0:/xmbsort/xmbsort.log";

#define LOGBUF_SIZE (8 * 1024)
static char logbuf[LOGBUF_SIZE];
static int loglen;
static SceUID sema = -1;

static void lock(void) { if (sema >= 0) sceKernelWaitSema(sema, 1, NULL); }
static void unlock(void) { if (sema >= 0) sceKernelSignalSema(sema, 1); }

static void plog(const char *fmt, ...)
{
    char line[300];
    int n = snprintf(line, sizeof(line), "%u ", (unsigned)(sceKernelGetSystemTimeLow() / 1000));
    va_list ap;
    va_start(ap, fmt);
    n += vsnprintf(line + n, sizeof(line) - n, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(line) - 2) n = sizeof(line) - 2;
    line[n++] = '\n';
    lock();
    if (loglen + n <= LOGBUF_SIZE) {
        memcpy(logbuf + loglen, line, n);
        loglen += n;
    }
    unlock();
}

static void flush_log(void)
{
    static char tmp[LOGBUF_SIZE];
    int n;
    lock();
    n = loglen;
    memcpy(tmp, logbuf, n);
    loglen = 0;
    unlock();
    if (n <= 0) return;
    SceUID fd = sceIoOpen(logpath, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_APPEND, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, tmp, n);
        sceIoClose(fd);
    }
}

#define MAX_DIRS 8
#define MAX_VIRT 64
#define PATH_LEN 160

typedef struct {
    SceUID fd;
    char path[PATH_LEN];
    int virt_count;
} DirRec;

typedef struct {
    char path[PATH_LEN];
    char dir[PATH_LEN];
    int ordinal;
    ScePspDateTime ctime;
} VirtRec;

static DirRec dirs[MAX_DIRS];
static int ndirs;
static VirtRec virts[MAX_VIRT];
static int nvirts;
static char focus[PATH_LEN];
static u32 gp_text, gp_end;

static void reset_session(void)
{
    lock();
    ndirs = 0;
    nvirts = 0;
    focus[0] = 0;
    unlock();
}

static int path_join(char *out, const char *dir, const char *name)
{
    if (strlen(dir) + 1 + strlen(name) >= PATH_LEN) return -1;
    strcpy(out, dir);
    strcat(out, "/");
    strcat(out, name);
    return 0;
}

static int ends_with(const char *s, const char *suffix)
{
    int ls = strlen(s), lx = strlen(suffix);
    return ls >= lx && strcasecmp(s + ls - lx, suffix) == 0;
}

static u32 tr_getstat[2] __attribute__((aligned(16)));
static u32 tr_dopen[2] __attribute__((aligned(16)));
static u32 tr_dread[2] __attribute__((aligned(16)));

#define J_OP(addr) (0x08000000 | (((u32)(addr) & 0x0FFFFFFC) >> 2))

static int is_stub(u32 w0, u32 w1)
{
    int is_syscall = (w0 == 0x03E00008 && (w1 & 0xFC00003F) == 0x0000000C);
    int is_jump = ((w0 >> 26) == 2 && w1 == 0);
    return is_syscall || is_jump;
}

static int wrap_stub(u32 stub, u32 *tramp, void *hook)
{
    u32 w0 = _lw(stub), w1 = _lw(stub + 4);
    if (!is_stub(w0, w1)) {
        plog("stub %08X unexpected %08X %08X", (unsigned)stub, (unsigned)w0, (unsigned)w1);
        return -1;
    }
    tramp[0] = w0;
    tramp[1] = w1;
    _sw(J_OP(hook), stub);
    _sw(0, stub + 4);
    return 0;
}

/* game_plugin stats a game's EBOOT.PBP when the cursor lands on it */
static int hook_getstat(const char *file, SceIoStat *stat)
{
    int r = ((int (*)(const char *, SceIoStat *))tr_getstat)(file, stat);
    if (r >= 0 && ends_with(file, "/EBOOT.PBP")) {
        int n = strlen(file) - 10;
        lock();
        if (n > 0 && n < PATH_LEN) {
            memcpy(focus, file, n);
            focus[n] = 0;
        }
        unlock();
    }
    return r;
}

static SceUID hook_dopen(const char *dirname)
{
    SceUID r = ((SceUID (*)(const char *))tr_dopen)(dirname);
    if (r < 0 || strlen(dirname) >= PATH_LEN) return r;
    lock();
    int k = 0;
    for (int i = 0; i < nvirts; i++)
        if (strcasecmp(virts[i].dir, dirname) != 0) virts[k++] = virts[i];
    nvirts = k;
    int i;
    for (i = 0; i < ndirs; i++)
        if (dirs[i].fd == r || strcasecmp(dirs[i].path, dirname) == 0) break;
    if (i == ndirs && ndirs < MAX_DIRS) ndirs++;
    if (i < MAX_DIRS) {
        dirs[i].fd = r;
        strcpy(dirs[i].path, dirname);
        dirs[i].virt_count = 0;
    }
    unlock();
    return r;
}

static int hook_dread(SceUID fd, SceIoDirent *d)
{
    int r = ((int (*)(SceUID, SceIoDirent *))tr_dread)(fd, d);
    if (r > 0 && strncmp(d->d_name, "@ISOGAME@", 9) == 0) {
        lock();
        for (int i = 0; i < ndirs; i++) {
            if (dirs[i].fd != fd) continue;
            if (nvirts < MAX_VIRT && path_join(virts[nvirts].path, dirs[i].path, d->d_name) == 0) {
                VirtRec *v = &virts[nvirts++];
                strcpy(v->dir, dirs[i].path);
                v->ordinal = dirs[i].virt_count;
                v->ctime = d->d_stat.sce_st_ctime;
            }
            dirs[i].virt_count++;
            break;
        }
        unlock();
    }
    return r;
}

#define MAX_ITEMS 256

typedef struct {
    char path[PATH_LEN];
    char dir[PATH_LEN];
    ScePspDateTime ctime;
    int is_iso;
    int iso_ordinal;
} Item;

static Item items[MAX_ITEMS];
static int nitems;
static int order[MAX_ITEMS];

static int is_game_folder(const SceIoDirent *d)
{
    /* ARK's IO hooks also inject @ISOGAME@ entries into our own directory reads */
    return FIO_S_ISDIR(d->d_stat.st_mode) && d->d_name[0] != '.' &&
           strncasecmp(d->d_name, "CAT_", 4) != 0 && strncmp(d->d_name, "@ISOGAME@", 9) != 0;
}

static int is_iso(const SceIoDirent *d)
{
    if (!FIO_S_ISREG(d->d_stat.st_mode)) return 0;
    if (d->d_name[0] == '.' && d->d_stat.st_size < 0x8000) return 0;
    static const char *const exts[] = { ".iso", ".img", ".cso", ".zso", ".dax", ".jso" };
    int n = strlen(d->d_name);
    if (n < 5) return 0;
    for (int i = 0; i < (int)(sizeof(exts) / sizeof(exts[0])); i++)
        if (strcasecmp(d->d_name + n - 4, exts[i]) == 0) return 1;
    return 0;
}

static void add_items(const char *dir, int want_iso)
{
    SceUID d = sceIoDopen(dir);
    if (d < 0) return;
    SceIoDirent e;
    int iso_ord = 0;
    memset(&e, 0, sizeof(e));
    while (sceIoDread(d, &e) > 0 && nitems < MAX_ITEMS) {
        int keep = want_iso ? is_iso(&e) : is_game_folder(&e);
        if (keep && path_join(items[nitems].path, dir, e.d_name) == 0) {
            Item *it = &items[nitems++];
            strcpy(it->dir, dir);
            it->ctime = e.d_stat.sce_st_ctime;
            it->is_iso = want_iso;
            it->iso_ordinal = want_iso ? iso_ord++ : -1;
        }
        memset(&e, 0, sizeof(e));
    }
    sceIoDclose(d);
}

static int iso_dir_of(const char *gamedir, char *out)
{
    const char *p = strstr(gamedir, "/PSP/GAME");
    if (!p || p - gamedir > 8) return -1;
    int dev = p - gamedir;
    memcpy(out, gamedir, dev);
    out[dev] = 0;
    strcat(out, "/ISO");
    strcat(out, p + 9);
    return 0;
}

static u64 tick_of(const ScePspDateTime *t)
{
    u64 tick = 0;
    sceRtcGetTick(t, &tick);
    return tick;
}

static void build_list(char gamedirs[][PATH_LEN], int n)
{
    nitems = 0;
    for (int i = 0; i < n; i++) {
        char isodir[PATH_LEN];
        add_items(gamedirs[i], 0);
        if (iso_dir_of(gamedirs[i], isodir) == 0) add_items(isodir, 1);
    }
    /* XMB order: newest creation time first */
    for (int i = 0; i < nitems; i++) order[i] = i;
    for (int i = 1; i < nitems; i++) {
        int k = order[i];
        u64 tk = tick_of(&items[k].ctime);
        int j = i - 1;
        while (j >= 0 && tick_of(&items[order[j]].ctime) < tk) {
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = k;
    }
}

static int same_time(const ScePspDateTime *a, const ScePspDateTime *b)
{
    return a->year == b->year && a->month == b->month && a->day == b->day &&
           a->hour == b->hour && a->minute == b->minute && a->second == b->second;
}

static int find_target(const char *fpath, const VirtRec *vr)
{
    if (!vr) {
        for (int i = 0; i < nitems; i++)
            if (!items[i].is_iso && strcasecmp(items[i].path, fpath) == 0) return i;
        return -1;
    }
    char isodir[PATH_LEN];
    if (iso_dir_of(vr->dir, isodir) < 0) return -1;
    /* ARK numbers @ISOGAME@N in directory read order */
    for (int i = 0; i < nitems; i++)
        if (items[i].is_iso && items[i].iso_ordinal == vr->ordinal &&
            strcasecmp(items[i].dir, isodir) == 0)
            return i;
    int found = -1;
    for (int i = 0; i < nitems; i++) {
        if (items[i].is_iso && same_time(&items[i].ctime, &vr->ctime)) {
            if (found >= 0) return -1;
            found = i;
        }
    }
    return found;
}

enum { MOVE_UP, MOVE_DOWN, MOVE_TOP, MOVE_BOTTOM };

static int category_dirs(const char *fpath, char gamedirs[][PATH_LEN], int n)
{
    char parent[PATH_LEN];
    strcpy(parent, fpath);
    char *slash = strrchr(parent, '/');
    if (!slash) return 0;
    *slash = 0;
    /* a category can span ms0 and ef0 */
    const char *b = strchr(parent, ':');
    int m = 0;
    for (int i = 0; i < n; i++) {
        const char *a = strchr(gamedirs[i], ':');
        if (a && b && strcasecmp(a, b) == 0) {
            if (m != i) strcpy(gamedirs[m], gamedirs[i]);
            m++;
        }
    }
    if (m == 0) {
        strcpy(gamedirs[0], parent);
        m = 1;
    }
    return m;
}

static int new_position(int kind, int pos)
{
    switch (kind) {
    case MOVE_UP: return pos > 0 ? pos - 1 : pos;
    case MOVE_DOWN: return pos < nitems - 1 ? pos + 1 : pos;
    case MOVE_TOP: return 0;
    default: return nitems - 1;
    }
}

#define CHSTAT_CTIME 0x08
#define CHSTAT_MTIME 0x20

static void set_times(const char *path, SceIoStat *st)
{
    /* ARK's ISO cache is keyed on mtime */
    int r = sceIoChstat(path, st, CHSTAT_CTIME | CHSTAT_MTIME);
    if (r < 0) plog("chstat %s r=%08X", path, r);
}

static void write_order(const int *neworder)
{
    /* FAT timestamps have 2-second granularity */
    ScePspDateTime now;
    u64 base;
    sceRtcGetCurrentClockLocalTime(&now);
    now.microsecond = 0;
    now.second &= ~1;
    sceRtcGetTick(&now, &base);
    for (int i = 0; i < nitems; i++) {
        Item *it = &items[neworder[i]];
        u64 tick = base - (u64)i * 2 * 1000000ULL;
        SceIoStat st;
        memset(&st, 0, sizeof(st));
        sceRtcSetTick(&st.sce_st_ctime, &tick);
        st.sce_st_ctime.microsecond = 0;
        st.sce_st_mtime = st.sce_st_ctime;
        set_times(it->path, &st);
        char eboot[PATH_LEN];
        if (!it->is_iso && path_join(eboot, it->path, "EBOOT.PBP") == 0) set_times(eboot, &st);
    }
}

static int do_move(int kind)
{
    char fpath[PATH_LEN];
    char gamedirs[MAX_DIRS][PATH_LEN];
    VirtRec vr;
    const VirtRec *pvr = NULL;
    int n = 0;

    lock();
    strcpy(fpath, focus);
    for (int i = 0; i < ndirs; i++) strcpy(gamedirs[n++], dirs[i].path);
    for (int i = 0; i < nvirts; i++) {
        if (strcasecmp(virts[i].path, fpath) == 0) {
            vr = virts[i];
            pvr = &vr;
            break;
        }
    }
    unlock();

    if (!fpath[0] || n == 0) {
        plog("move %d: no focus", kind);
        return 0;
    }
    if (strstr(fpath, "@ISOGAME@") && !pvr) {
        plog("move %d: unknown virtual %s", kind, fpath);
        return 0;
    }

    int m = category_dirs(fpath, gamedirs, n);
    if (m == 0) return 0;
    build_list(gamedirs, m);
    int t = find_target(fpath, pvr);
    if (t < 0) {
        plog("move %d: target not found %s", kind, fpath);
        return 0;
    }
    int pos = 0;
    while (pos < nitems && order[pos] != t) pos++;
    int newpos = new_position(kind, pos);
    plog("move %d: %s pos %d -> %d of %d", kind, items[t].path, pos, newpos, nitems);
    if (newpos == pos) return 0;

    int neworder[MAX_ITEMS], k = 0;
    for (int i = 0; i < nitems; i++) {
        if (k == newpos) neworder[k++] = t;
        if (order[i] != t) neworder[k++] = order[i];
    }
    if (k == newpos) neworder[k++] = t;
    write_order(neworder);
    return 1;
}

typedef int (*EventFn)(void *, void *, void *, void *);
static EventFn orig_cursor_ms;
static volatile int force_unload;

/* L/R + Up/Down also moves the XMB cursor, so this UI-thread event catches the combo */
static int evt_cursor_ms(void *a0, void *a1, void *a2, void *a3)
{
    int r = orig_cursor_ms(a0, a1, a2, a3);
    SceCtrlData pad;
    if (sceCtrlPeekBufferPositive(&pad, 1) <= 0) return r;
    u32 b = pad.Buttons;
    int l = (b & PSP_CTRL_LTRIGGER) != 0, rt = (b & PSP_CTRL_RTRIGGER) != 0;
    if (!l && !rt) return r;
    int kind;
    if (b & PSP_CTRL_UP) kind = (l && rt) ? MOVE_TOP : MOVE_UP;
    else if (b & PSP_CTRL_DOWN) kind = (l && rt) ? MOVE_BOTTOM : MOVE_DOWN;
    else return r;
    if (do_move(kind)) force_unload = 1;
    /* writes happen only while the game list is on screen, so never in USB mode */
    flush_log();
    return r;
}

/* vshmain UnloadModule, offset from Categories Lite gcpatches.c: skip = -1 drops
 * game_plugin when the list is left, so entering it again reads the new order */
#define OFF_VSH_UNLOAD_MODULE 0x16E64
static u32 unload_stub[4] __attribute__((aligned(16)));

static int unload_module_hook(int skip)
{
    if (force_unload) {
        skip = -1;
        force_unload = 0;
    }
    return ((int (*)(int))unload_stub)(skip);
}

static void hook_entry(u32 addr, u32 *stub, void *hook)
{
    stub[0] = _lw(addr);
    stub[1] = _lw(addr + 4);
    stub[2] = J_OP(addr + 8);
    stub[3] = 0;
    _sw(J_OP(hook), addr);
    _sw(0, addr + 4);
}

static void hook_event(u32 slot, EventFn *orig, void *hook)
{
    u32 f = _lw(slot);
    if (f < gp_text || f >= gp_end) {
        plog("event slot %08X unexpected %08X", (unsigned)slot, (unsigned)f);
        return;
    }
    *orig = (EventFn)f;
    _sw((u32)hook, slot);
}

static int OnModuleStart(SceModule2 *mod)
{
    int ret = previous ? previous(mod) : 0;
    if (strcmp(mod->modname, "vsh_module") == 0) {
        hook_entry(mod->text_addr + OFF_VSH_UNLOAD_MODULE, unload_stub, unload_module_hook);
        sctrlFlushCache();
    } else if (strcmp(mod->modname, "game_plugin_module") == 0) {
        reset_session();
        u32 t = mod->text_addr;
        gp_text = t;
        gp_end = t + mod->text_size;
        orig_cursor_ms = NULL;
        wrap_stub(t + OFF_GETSTAT, tr_getstat, hook_getstat);
        wrap_stub(t + OFF_DOPEN, tr_dopen, hook_dopen);
        wrap_stub(t + OFF_DREAD, tr_dread, hook_dread);
        hook_event(t + OFF_EVT_CURSOR_MS, &orig_cursor_ms, evt_cursor_ms);
        sctrlFlushCache();
    }
    return ret;
}

int module_start(SceSize args, void *argp)
{
    SceIoStat st;
    if (sceIoGetstat("ef0:/", &st) < 0) memcpy(logpath, "ms0", 3);
    sceIoMkdir(logpath[0] == 'm' ? "ms0:/xmbsort" : "ef0:/xmbsort", 0777);
    sema = sceKernelCreateSema("xmbsort", 0, 1, 1, NULL);
    plog("xmbsort start");
    previous = sctrlHENSetStartModuleHandler(OnModuleStart);
    return 0;
}
