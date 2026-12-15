// Host-only writer test. All guest calls below operate on synthetic data.
#include <cassert>
#include <cstdio>
#include "../runtime/hle/arabic.cpp"

extern "C" {
#include "../runtime/hle/hooks.c"
Settings g_settings;
bool g_arabic_active;
}

static GameAddrs addresses;
const GameAddrs *g_ga = &addresses;
static float positions[3];
static int drawn, icons;
static constexpr u64 measure = 51, process = 52, glyph = 53;
static u64 tag_methods[5], font_methods[20];
static u64 *tag_object = tag_methods, *font_object = font_methods;

extern "C" void guest_call(Cpu* c, uint64_t pc) {
    if (pc == glyph) {
        assert(c->x[1] == c->sp);
        ((Glyph*)c->x[1])->char_width = 5;
    } else if (pc == measure) {
        assert(c->x[1] == c->sp && c->x[2] == 14);
        ((PrintCtx*)c->x[3])->writer->cursor_x += 4;
    } else if (pc == process) {
        assert(c->x[1] == 14);
        positions[1] = ((PrintCtx*)c->x[2])->writer->cursor_x;
        icons++;
    } else if (pc == GA(AR_CHAR_PRINT)) {
        assert(c->x[0] == c->sp);
        positions[drawn++ * 2] = ((Writer*)c->x[0])->cursor_x;
    } else if (pc == GA(AR_PRINT_IMPL)) {
        Writer w = {};
        w.font = (void**)&font_object;
        w.scale_x = 2;
        w.cursor_x = 20;
        u16 body[] = {4, 2, 0};
        PrintCtx ctx = {&w, body};
        for (int i = 0; i < 2; i++) {
            c->x[0] = (u64)&w;
            c->x[1] = i ? 0xfe90 : 0xfe91;
            assert(arabic_hook(c, GA(AR_GLYPH)) == 1);
            if (!i) {
                c->x[0] = (u64)&tag_object;
                c->x[1] = 14;
                c->x[2] = (u64)&ctx;
                c->x[8] = process;
                assert(arabic_hook(c, GA(AR_TAG)) == 1);
            }
        }
        assert(w.cursor_x == 44 && !drawn && !icons);
        assert(arabic_hook(c, GA(AR_FLUSH1)) == 1);
        c->v[0] = 123;
    } else assert(pc == GA(AR_SUBMIT));
}

// A zero result executes the original instruction in gen.py. Check the inputs to
// that instruction too, including reader position, alignment and cursor metrics.
static void test_passthrough() {
    const u16 sample[] = {'H', 'i', ' ', 14, 0, 3, 2, 0x628, 0xe9, 0x65e5, 15, 0, 3,
                          14, 4, 2, 2, 1, '!', 0};
    u16 text[sizeof sample / sizeof *sample];
    memcpy(text, sample, sizeof text);
    Reader reader = {text};
    Writer w = {};
    w.cursor_x = 17;
    w.scale_x = 2;
    Writer original;
    memcpy(&original, &w, sizeof w);
    Cpu c = {};
    c.x[1] = (u64)text;
    c.x[2] = sizeof text / sizeof *text - 1;
    c.x[4] = 1;
    c.x[8] = 7;
    // The test assigns consecutive IDs to the table in declaration order.
    int checked = 0;
    for (u64 site = GA(AR_ALIGN1); site <= GA(AR_FLUSH8); site += 4) {
        c.x[0] = site == GA(AR_READER) ? (u64)&reader : (u64)&w;
        Cpu before;
        memcpy(&before, &c, sizeof c);
        assert(rt_hook(&c, site) == 0);
        assert(!memcmp(&c, &before, sizeof c));
        assert(reader.p == text && !memcmp(text, sample, sizeof text));
        assert(!memcmp(&w, &original, sizeof w));
        checked++;
    }
    assert(checked == 50 && !drawn && !icons);
    // Even in the pack, an Arabic-looking tag parameter must not start replay.
    g_arabic_active = true;
    assert(rt_hook(&c, GA(AR_PRINT1)) == 0);
    assert(rt_hook(&c, GA(AR_ALIGN1)) == 1 && c.x[8] == 2);
}

int main() {
    u64 index = 1;
#define GA_ADDR(name, value) addresses.name = index++ * 4;
#include "../runtime/game_addresses/patches_v1_0_0.h"
#undef GA_ADDR
    test_passthrough();
    u32 count = 0;
    addresses.AR_QUAD_COUNT = (u64)&count;
    tag_methods[4] = measure;
    font_methods[19] = glyph;
    Cpu c = {};
    alignas(16) u8 stack[512];
    c.sp = (u64)(stack + sizeof stack);
    u16 text[] = {0x628, 0x64e, 14, 2, 1, 0, 0x628, 0};
    Reader reader = {text};
    auto read = [&]() {
        c.x[0] = (u64)&reader;
        assert(arabic_hook(&c, GA(AR_READER)) == 2);
        return c.x[0];
    };
    assert(read() == 0xfe91 && reader.p == text + 2);
    assert(read() == 14);
    reader.p += 3;
    assert(read() == 0xfe90);

    // The bitmap fonts lack marks, zero-width space and lam-alef ligatures.
    u16 marked[] = {0x644, 0x64e, 0x651, 0x627, 0x650, 0};
    reader.p = marked;
    assert(read() == 0xfedf && reader.p == marked + 3);
    assert(read() == 0xfe8e && reader.p == marked + 5);
    u16 trailing[] = {14, 2, 1, 0, 0x64e, 0x651, 0};
    reader.p = trailing;
    assert(read() == 14);
    reader.p += 3;
    assert(read() == 0 && reader.p == trailing + 7);

    assert(arabic_hook(&c, GA(AR_ALIGN27)) == 1 && c.x[8] == 2);
    assert(arabic_hook(&c, GA(AR_GLYPH)) == 0);
    c.x[1] = (u64)text;
    c.x[2] = 7;
    assert(arabic_hook(&c, GA(AR_PRINT1)) == 0);  // measurement
    c.x[4] = 1;
    assert(arabic_hook(&c, GA(AR_PRINT1)) == 1);
    assert(c.sp == (u64)(stack + sizeof stack) && c.v[0] == 123);
    assert(drawn == 2 && icons == 1);
    assert(positions[0] == 34 && positions[1] == 30 && positions[2] == 20);
    assert(arabic_hook(&c, GA(AR_FLUSH1)) == 0);
    assert(arabic_hook(&c, 0) == 0);
    assert(rtl::bidi_class(0x00b2) == rtl::EN);
    u16 codes[] = {0xfe8f, '(', '1', '2', ')'};
    float start[] = {4, 6, 8, 10, 12}, end[] = {6, 8, 10, 12, 14};
    rtl::LineScratch scratch = {line.types, line.levels, line.order, line.width, line.gap};
    assert(rtl::reorder_line(codes, start, end, 5, 1, scratch, line.nx0, line.flip));
    assert(line.nx0[0] == 12 && line.nx0[2] < line.nx0[3] && line.nx0[4] == 4);
    assert(line.flip[1] && line.flip[4]);
    puts("Arabic reader, layout, icon measurement and replay passed");
}
