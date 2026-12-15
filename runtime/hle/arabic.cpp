// The nw4r writer measures in logical order. During an Arabic draw pass,
// record glyphs and tags, then replay each line at visual positions inside
// its original extent. The engine still controls wrapping and typewriter timing.
// Picture tags need a separate measurement pass because they flush immediately.
#include "rtl_core.h"
#include "../game_addresses.h"

extern "C" {
#include "../cpu.h"
void guest_call(Cpu*, uint64_t);
}

namespace {
using namespace rtl;

// Tag commands as dTagProcessor_c::ProcessTags reads them: the u32 at the tag body.
static const u32 kTagIcon = 0x20004;           // picture-font icon: drawIcon draws and flushes it at once
static const u32 kTagButton = 0x20005;         // HD button: the manager draws it later at the x set here

struct Writer {                // nw4r::ut::TextWriterBase<wchar_t> as ported (0x70 bytes)
    u8 pad0[0x24];
    float scale_x, scale_y;    // 0x24
    float cursor_x, cursor_y;  // 0x2C
    float cursor_z;            // 0x34
    u8 pad1[0x43 - 0x38];
    u8 width_fixed;            // 0x43
    float fixed_width;         // 0x44
    void** font;               // 0x48 (object: vtable first)
    float width_limit;         // 0x50
    float char_space;          // 0x54
    u8 pad2[0x60 - 0x58];
    u32 draw_flags;            // 0x60
    u8 pad3[4];
    void* tag_processor;       // 0x68
};
static_assert(sizeof(Writer) == 0x70, "Writer size");
static_assert(__builtin_offsetof(Writer, cursor_x) == 0x2C, "Writer::cursor_x");
static_assert(__builtin_offsetof(Writer, width_fixed) == 0x43, "Writer::width_fixed");
static_assert(__builtin_offsetof(Writer, fixed_width) == 0x44, "Writer::fixed_width");
static_assert(__builtin_offsetof(Writer, font) == 0x48, "Writer::font");
static_assert(__builtin_offsetof(Writer, tag_processor) == 0x68, "Writer::tag_processor");

struct Quad {                  // one batched glyph quad (0x34 bytes)
    float x0, y0, x1, y1;      // 0x00
    u32 z;                     // 0x10
    float u0, v0, u1, v1;      // 0x14
    u8 colors[0x34 - 0x24];
};
static_assert(sizeof(Quad) == 0x34, "Quad size");

struct Glyph {                 // what Font::GetGlyph fills (charWidth at +0x10)
    u8 pad[0x10];
    float char_width;          // 0x10
    u8 rest[0x30];
};

struct PrintCtx {               // nw4r::ut::PrintContext<wchar_t> as ported (PrintImpl's sp+0x58)
    Writer* writer;
    const u16* str;             // the tag body, just after 0x0E
    float x, y;
    u32 flags;
    u32 pad;
};
static_assert(sizeof(PrintCtx) == 0x20, "PrintCtx");

struct Rect { float left, top, right, bottom; };

enum { kGlyph = 0, kIcon = 1, kButton = 2 };
struct Elem { u16 kind; u16 code; u16 icon; float x0, x1, y; };

static const int kMaxElems = 1024;
static const int kMaxIcons = 64;

struct IconRec {               // a tag 2/4 or 2/5 of the logged line (Elem::icon indexes it)
    PrintCtx ctx;              // as PrintImpl passed it (str at the tag)
    void* tp;
    u64 process;               // TagProcessor::Process
    float* button_x;           // tag 2/5: the x the manager draws the button at, or 0
    float logical_x;           // ... as the tag processor set it
};

struct ThreadLog {
    bool replaying;
    s32 n;
    u8 defer;                  // glyphs of this thread are logged instead of drawn
    s32 n_icons;
    Elem e[kMaxElems];
    Writer snap[kMaxElems];    // writer state for each logged glyph or icon
    IconRec icons[kMaxIcons];
    // scratch for reorder, per thread
    u16 codes[kMaxElems];
    u16 order[kMaxElems];
    u8 types[kMaxElems];
    u8 levels[kMaxElems];
    float width[kMaxElems];
    float gap[kMaxElems];
    float x0[kMaxElems];
    float x1[kMaxElems];
    float nx0[kMaxElems];
    u8 flip[kMaxElems];
};

// The host thread runs nested guest calls synchronously. Leave the caller's
// registers intact and put temporary output structures on the guest stack.
static thread_local ThreadLog line;

static u64 call(Cpu* c, u64 pc, u64 x0 = 0, u64 x1 = 0, u64 x2 = 0, u64 x3 = 0) {
    Cpu sub = *c;
    sub.x[0] = x0;
    sub.x[1] = x1;
    sub.x[2] = x2;
    sub.x[3] = x3;
    guest_call(&sub, pc);
    return sub.x[0];
}

template<class T> struct Scratch {
    Cpu* cpu;
    T* ptr;
    explicit Scratch(Cpu* c) : cpu(c) {
        cpu->sp -= (sizeof(T) + 15) & ~size_t(15);
        ptr = (T*)cpu->sp;
    }
    ~Scratch() { cpu->sp += (sizeof(T) + 15) & ~size_t(15); }
};

struct Reader { const u16* p; };

// Looked up by the reader's address, so nested or interleaved passes on one
// thread keep separate states. A new reader takes the least recently used entry.
static const int kReaderSlots = 64;
static thread_local ReaderState g_readers[kReaderSlots];
static thread_local u64 g_reader_used[kReaderSlots];
static thread_local u64 g_reader_tick;
static ShapeOptions g_opt = {1, 1, 0};   // the fonts have no lam-alef ligatures

static ReaderState& reader_state(const void* key) {
    int slot = 0;
    for (int i = 0; i < kReaderSlots; ++i) {
        if (g_readers[i].key == key) { slot = i; break; }
        if (g_reader_used[i] < g_reader_used[slot]) slot = i;
    }
    g_reader_used[slot] = ++g_reader_tick;
    return g_readers[slot];
}

static u32 rtl_read_char(Reader* r) {
    const u16* p = r->p;
    u32 c = *p;

    // One state per reader object; a pass continues while reads are
    // sequential or separated only by complete MSBT tags.
    ReaderState& st = reader_state(r);
    bool continues = st.key == r && (st.next == p || only_tags(st.next, p));
    if (!continues) { st.key = r; st.prev_joins = 0; st.skip_alef = 0; }

    // Harakat cut off from their letter (by a tag) have no glyph to draw:
    // what follows them is read in their place.
    if (is_mark(c)) {
        const u16* q = p + 1;
        while (is_mark(*q)) ++q;
        p = q;
        c = *q;  // Include the terminator so trailing marks never emit U+200B.
    }
    r->p = p + 1;

    if (c == 0x0E || c == 0x0F) {   // the tag processor will skip the tag body
        st.next = p;
        return c;
    }
    st.next = p + 1;

    // Only letters with presentation forms can be shaped for the bitmap fonts.
    // Arabic Supplement and Extended-A (U+0750.., U+08A0..) have none: unchanged.
    if (c < 0x0600 || (c > 0x06FF && c < 0xFB50) || c > 0xFEFC) {
        st.prev_joins = 0;
        st.skip_alef = 0;
        return c;
    }
    u32 form = shape_at(st, p, c, g_opt);
    u32 n = consumed_units(st, p, form, g_opt);
    r->p = p + n;
    st.next = p + n;
    return form;
}

static u32* batch_count() { return (u32*)GA(AR_QUAD_COUNT); }

static float advance_of(Cpu* cpu, Writer* w, u32 code) {
    if (w->width_fixed) return w->fixed_width;
    Scratch<Glyph> g(cpu);
    g.ptr->char_width = 0;
    call(cpu, (*(u64**)w->font)[0x98 / 8], (u64)w->font, (u64)g.ptr, code);
    return g.ptr->char_width * w->scale_x;
}

static void make_room(ThreadLog* L, Cpu* cpu);

static float rtl_print_glyph(Cpu* cpu, Writer* w, u32 code, u32 base_y) {
    ThreadLog* L = &line;
    if (L->n >= kMaxElems) make_room(L, cpu);
    int i = L->n++;
    memcpy(&L->snap[i], w, sizeof(Writer));
    Elem& e = L->e[i];
    float adv = advance_of(cpu, w, code);
    e.kind = kGlyph;
    e.code = (u16)code;
    e.x0 = w->cursor_x;
    e.x1 = w->cursor_x + adv;
    union { u32 u; float f; } by = {base_y};
    e.y = by.f;
    w->cursor_x += adv;
    return w->cursor_x;
}

static inline u32 tag_cmd(const u16* s) {   // ProcessTags: ldr w9, [str]
    u32 v;
    memcpy(&v, s, 4);
    return v;
}

// The x of the HD button a tag 2/5 has just placed, or 0. ProcessTags places it only
// outside shadow text (+0xEF9), with a parameter (the button, clamped to 0x13) and the manager.
static float* button_x(void* tp, const u16* s) {
    u64 mgr = *(u64*)(GA(AR_BUTTON_MANAGER));
    const u8* b = (const u8*)s;
    if (!mgr || ((const u8*)tp)[0xEF9] || ((b[4] + 6) & 0xFF) <= 6) return 0;
    u32 id = b[6] < 0x13 ? b[6] : 0x13;
    u64 obj = *(u64*)(mgr + 0x7D8 + id * 8);
    return obj ? (float*)(obj + 0x58) : 0;
}

// The tag processor of a logged line. Icon tags become elements covering the
// cursor advance they make; every other tag runs as usual.
static s32 rtl_process(Cpu* cpu, void* tp, u32 code, PrintCtx* ctx, u64 fn) {
    ThreadLog* L = &line;
    const u16* s = ctx->str;
    u32 cmd = tag_cmd(s);
    if (cmd != kTagIcon && cmd != kTagButton) return call(cpu, fn, (u64)tp, code, (u64)ctx);
    if (L->n >= kMaxElems || L->n_icons >= kMaxIcons) make_room(L, cpu);

    Writer* w = ctx->writer;
    int i = L->n;
    IconRec& rec = L->icons[L->n_icons];
    memcpy(&L->snap[i], w, sizeof(Writer));
    memcpy(&rec.ctx, ctx, sizeof(PrintCtx));
    rec.tp = tp;
    rec.process = fn;
    rec.button_x = 0;
    rec.logical_x = 0.0f;
    float x0 = w->cursor_x, y = w->cursor_y;
    s32 r;
    if (cmd == kTagIcon) {
        // CalcRect moves the cursor by the icon's width without drawing it
        Scratch<Rect> rect(cpu);
        *rect.ptr = {x0, y, x0, y};
        r = call(cpu, (*(u64**)tp)[0x20 / 8], (u64)tp, (u64)rect.ptr, code, (u64)ctx);
    } else {
        r = call(cpu, fn, (u64)tp, code, (u64)ctx);
        rec.button_x = button_x(tp, s);
        if (rec.button_x) rec.logical_x = *rec.button_x;
    }
    Elem& e = L->e[L->n++];
    e.kind = cmd == kTagIcon ? kIcon : kButton;
    e.code = 0xE000;              // a strong LTR object for the bidi algorithm
    e.icon = (u16)L->n_icons++;
    e.x0 = x0;
    e.x1 = w->cursor_x > x0 ? w->cursor_x : x0;
    e.y = y;
    return r;
}

static void draw_line(ThreadLog* L, int first, int count, Cpu* cpu) {
    u16* codes = L->codes;
    for (int k = 0; k < count; ++k) {
        const Elem& e = L->e[first + k];
        codes[k] = e.code;
        L->x0[k] = e.x0;
        L->x1[k] = e.x1;
        L->nx0[k] = e.x0;
        L->flip[k] = 0;
    }
    // Icons do not set the paragraph direction: a line that opens with one
    // follows its first strong letter.
    int strong = -1;
    for (int k = 0; k < count && strong < 0; ++k)
        if (L->e[first + k].kind == kGlyph) strong = first_strong(&codes[k], 1);
    int para = strong == 0 ? 0 : 1;
    LineScratch s = {L->types, L->levels, L->order, L->width, L->gap};
    reorder_line(codes, L->x0, L->x1, count, para, s, L->nx0, L->flip);

    Quad* q = (Quad*)(batch_count() + 1);
    for (int k = 0; k < count; ++k) {      // icons first, at their visual places
        const Elem& e = L->e[first + k];
        if (e.kind == kGlyph) continue;
        const IconRec& rec = L->icons[e.icon];
        if (e.kind == kButton) {
            if (rec.button_x) *rec.button_x = rec.logical_x + (L->nx0[k] - e.x0);
            continue;
        }
        // the tag processor draws the icon from a copy of the line's writer at
        // its cursor; PrintImpl flushes the batch before every tag
        Scratch<Writer> tmp(cpu);
        *tmp.ptr = L->snap[first + k];
        tmp.ptr->cursor_x = L->nx0[k];
        Scratch<PrintCtx> ctx(cpu);
        *ctx.ptr = rec.ctx;
        ctx.ptr->writer = tmp.ptr;
        call(cpu, GA(AR_SUBMIT));
        call(cpu, rec.process, (u64)rec.tp, 0x0E, (u64)ctx.ptr);
    }
    for (int k = 0; k < count; ++k) {
        const Elem& e = L->e[first + k];
        if (e.kind != kGlyph) continue;
        Scratch<Writer> tmp(cpu);
        *tmp.ptr = L->snap[first + k];
        tmp.ptr->cursor_x = L->nx0[k];
        call(cpu, GA(AR_CHAR_PRINT), (u64)tmp.ptr, e.code);
        if (L->flip[k]) {
            u32 n = *batch_count();
            if (n > 0 && n <= 256) { Quad& g = q[n - 1]; float t = g.u0; g.u0 = g.u1; g.u1 = t; }
        }
    }
}

static void draw_lines(ThreadLog* L, int end, Cpu* cpu) {
    int i = 0;
    while (i < end) {
        int j = i + 1;
        while (j < end && L->e[j].y == L->e[i].y) ++j;
        draw_line(L, i, j - i, cpu);
        i = j;
    }
}

static void replay(ThreadLog* L, Cpu* cpu) {
    draw_lines(L, L->n, cpu);
    L->n = 0;
    L->n_icons = 0;
}

// The log is full in the middle of a print: draw its finished lines now and
// keep the line still being written, so nothing of this print is drawn
// outside the replay path. A single line that fills the log is drawn as it is.
static void make_room(ThreadLog* L, Cpu* cpu) {
    int keep = L->n;
    while (keep > 0 && L->e[keep - 1].y == L->e[L->n - 1].y) --keep;
    L->defer = false;          // nested draws of the replay are not logged
    L->replaying = true;
    if (keep == 0) {
        replay(L, cpu);
    } else {
        draw_lines(L, keep, cpu);
        int m = 0, icons = 0;
        for (int k = keep; k < L->n; ++k, ++m) {
            L->e[m] = L->e[k];
            memcpy(&L->snap[m], &L->snap[k], sizeof(Writer));
            if (L->e[m].kind == kGlyph) continue;
            if (L->e[m].icon != icons) L->icons[icons] = L->icons[L->e[m].icon];
            L->e[m].icon = (u16)icons++;
        }
        L->n = m;
        L->n_icons = icons;
        if (L->n_icons >= kMaxIcons) replay(L, cpu);
    }
    L->replaying = false;
    L->defer = true;
}

static bool has_arabic(const u16* s, s32 len) {
    if (!s) return false;
    for (s32 i = 0; i < len; ++i) {
        u32 c = s[i];
        if (c == 0x0E) { if (i + 3 < len) i += 3 + (s[i + 3] >> 1); continue; }
        if (c == 0x0F) { i += 2; continue; }
        if ((c >= 0x0621 && c <= 0x06FF) || (c >= 0xFB50 && c <= 0xFEFC)) return true;
    }
    return false;
}

} // namespace

extern "C" int arabic_hook(Cpu* c, uint64_t site) {
    if (site == GA(AR_READER)) {
        c->x[0] = rtl_read_char((Reader*)c->x[0]);
        return 2;  // reader ret
    }
    if (site == GA(AR_GLYPH)) {
        if (!line.defer) return 0;
        // PrintImpl keeps the line Y in w25 before applying the glyph baseline.
        float x = rtl_print_glyph(c, (Writer*)c->x[0], c->x[1], c->x[25]);
        c->v[0] = 0;
        memcpy(&c->v[0], &x, sizeof x);
    } else if (site == GA(AR_TAG)) {
        PrintCtx* ctx = (PrintCtx*)c->x[2];
        if (!line.defer || (u32)c->x[1] != 14 || !ctx->str) return 0;
        c->x[0] = (u32)rtl_process(c, (void*)c->x[0], 14, ctx, c->x[8]);
    } else if (site >= GA(AR_FLUSH1) && site <= GA(AR_FLUSH8)) {
        if (!line.defer || *batch_count() >= 192) return 0;
    } else if (site >= GA(AR_ALIGN1) && site <= GA(AR_ALIGN27)) {
        c->x[8] = 2;  // right-align message windows
        return 1;
    } else if (site == GA(AR_MODE)) {
        c->x[20] = 1;
        return 1;
    } else if (site == GA(AR_SCALE) || site == GA(AR_VECTOR)) {
        return 1;  // keep unscaled text metrics
    } else if (site == GA(AR_PRINT1) || site == GA(AR_PRINT2) || site == GA(AR_PRINT3) ||
               site == GA(AR_PRINT4) || site == GA(AR_PRINT5) || site == GA(AR_PRINT6) ||
               site == GA(AR_PRINT7) || site == GA(AR_PRINT8) || site == GA(AR_PRINT9)) {
        // The nine calls of PrintImpl. Nested values
        // contribute to the same line, and replay must never reopen the log.
        if (line.defer || line.replaying || (u32)c->x[4] != 1 ||
            !has_arabic((const u16*)c->x[1], c->x[2])) return 0;
        line.defer = true;
        guest_call(c, GA(AR_PRINT_IMPL));
        line.defer = false;
        line.replaying = true;
        replay(&line, c);
        line.replaying = false;
    } else return 0;
    c->x[30] = site + 4;
    return 1;
}
