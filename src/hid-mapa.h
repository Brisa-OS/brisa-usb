/*
 * hid-mapa.h (24/12, A14): tecla/caractere do X → sequência de acordes HID (modificador + código de uso) para o
 * computador do outro lado do cabo, que interpreta as posições com o layout DELE. Dois layouts: "br" (ABNT2, padrão:
 * acentos pelas teclas mortas ´ ` ~ ^ ¨, ç, / e ? na tecla AB11) e "us" (só ASCII).
 * Relatórios (usb-modo hid): teclado ID 1 = [1, mod, 0, k1..k6] (9 bytes); mouse ID 2 = [2, botões, dx, dy, roda].
 */
#ifndef HID_MAPA_H
#define HID_MAPA_H
#include <stdint.h>
#include <X11/keysym.h>

#define HM_CTRL  0x01
#define HM_SHIFT 0x02
#define HM_ALT   0x04
#define HM_GUI   0x08
#define HM_ALTGR 0x40

typedef struct { uint8_t mod, uso; } HidAcorde;

/* teclas especiais (independem do layout) */
static int hm_especial(unsigned long ks) {
    switch (ks) {
    case XK_Return: case XK_KP_Enter: return 0x28;
    case XK_Escape: return 0x29;
    case XK_BackSpace: return 0x2a;
    case XK_Tab: case XK_ISO_Left_Tab: return 0x2b;
    case XK_Caps_Lock: return 0x39;
    case XK_Insert: return 0x49;
    case XK_Home: return 0x4a;
    case XK_Prior: return 0x4b;
    case XK_Delete: return 0x4c;
    case XK_End: return 0x4d;
    case XK_Next: return 0x4e;
    case XK_Right: return 0x4f;
    case XK_Left: return 0x50;
    case XK_Down: return 0x51;
    case XK_Up: return 0x52;
    case XK_Menu: return 0x65;
    }
    if (ks >= XK_F1 && ks <= XK_F12) return 0x3a + (int)(ks - XK_F1);
    return 0;
}

/* ASCII no layout US: uso e se precisa de Shift */
static int hm_ascii_us(int c, uint8_t *mod) {
    static const char *sem = "1234567890";
    *mod = 0;
    if (c >= 'a' && c <= 'z') return 0x04 + c - 'a';
    if (c >= 'A' && c <= 'Z') { *mod = HM_SHIFT; return 0x04 + c - 'A'; }
    for (int i = 0; sem[i]; i++) if (c == sem[i]) return 0x1e + i;
    static const char *shdig = "!@#$%^&*()";
    for (int i = 0; shdig[i]; i++) if (c == shdig[i]) { *mod = HM_SHIFT; return 0x1e + i; }
    switch (c) {
    case ' ': return 0x2c;
    case '-': return 0x2d; case '_': *mod = HM_SHIFT; return 0x2d;
    case '=': return 0x2e; case '+': *mod = HM_SHIFT; return 0x2e;
    case '[': return 0x2f; case '{': *mod = HM_SHIFT; return 0x2f;
    case ']': return 0x30; case '}': *mod = HM_SHIFT; return 0x30;
    case '\\': return 0x31; case '|': *mod = HM_SHIFT; return 0x31;
    case ';': return 0x33; case ':': *mod = HM_SHIFT; return 0x33;
    case '\'': return 0x34; case '"': *mod = HM_SHIFT; return 0x34;
    case '`': return 0x35; case '~': *mod = HM_SHIFT; return 0x35;
    case ',': return 0x36; case '<': *mod = HM_SHIFT; return 0x36;
    case '.': return 0x37; case '>': *mod = HM_SHIFT; return 0x37;
    case '/': return 0x38; case '?': *mod = HM_SHIFT; return 0x38;
    }
    return 0;
}

/* ABNT2: caractere direto (sem tecla morta) */
static int hm_ascii_br(int c, uint8_t *mod) {
    *mod = 0;
    if (c >= 'a' && c <= 'z') return 0x04 + c - 'a';
    if (c >= 'A' && c <= 'Z') { *mod = HM_SHIFT; return 0x04 + c - 'A'; }
    if (c >= '1' && c <= '9') return 0x1e + c - '1';
    if (c == '0') return 0x27;
    switch (c) {
    case '!': *mod = HM_SHIFT; return 0x1e; case '@': *mod = HM_SHIFT; return 0x1f;
    case '#': *mod = HM_SHIFT; return 0x20; case '$': *mod = HM_SHIFT; return 0x21;
    case '%': *mod = HM_SHIFT; return 0x22; case '&': *mod = HM_SHIFT; return 0x24;
    case '*': *mod = HM_SHIFT; return 0x25; case '(': *mod = HM_SHIFT; return 0x26;
    case ')': *mod = HM_SHIFT; return 0x27;
    case ' ': return 0x2c;
    case '-': return 0x2d; case '_': *mod = HM_SHIFT; return 0x2d;
    case '=': return 0x2e; case '+': *mod = HM_SHIFT; return 0x2e;
    case '[': return 0x30; case '{': *mod = HM_SHIFT; return 0x30;
    case ']': return 0x31; case '}': *mod = HM_SHIFT; return 0x31;
    case 0xe7: return 0x33; case 0xc7: *mod = HM_SHIFT; return 0x33;   /* ç Ç */
    case '\'': return 0x35; case '"': *mod = HM_SHIFT; return 0x35;
    case ',': return 0x36; case '<': *mod = HM_SHIFT; return 0x36;
    case '.': return 0x37; case '>': *mod = HM_SHIFT; return 0x37;
    case ';': return 0x38; case ':': *mod = HM_SHIFT; return 0x38;
    case '\\': return 0x64; case '|': *mod = HM_SHIFT; return 0x64;
    case '/': return 0x87; case '?': *mod = HM_SHIFT; return 0x87;
    }
    return 0;
}

/* teclas mortas do ABNT2: 1 = ´ (0x2f), 2 = ` (Shift 0x2f), 3 = ~ (0x34), 4 = ^ (Shift 0x34), 5 = ¨ (Shift 6) */
static const HidAcorde HM_MORTA[6] = {{0, 0}, {0, 0x2f}, {HM_SHIFT, 0x2f}, {0, 0x34}, {HM_SHIFT, 0x34}, {HM_SHIFT, 0x23}};
/* letra acentuada (Latin-1) → tecla morta + letra base */
static int hm_acento(int c, int *base) {
    static const struct { int c, morta; char base; } T[] = {
        {0xe1, 1, 'a'}, {0xe9, 1, 'e'}, {0xed, 1, 'i'}, {0xf3, 1, 'o'}, {0xfa, 1, 'u'}, {0xfd, 1, 'y'},
        {0xc1, 1, 'A'}, {0xc9, 1, 'E'}, {0xcd, 1, 'I'}, {0xd3, 1, 'O'}, {0xda, 1, 'U'}, {0xdd, 1, 'Y'},
        {0xe0, 2, 'a'}, {0xe8, 2, 'e'}, {0xec, 2, 'i'}, {0xf2, 2, 'o'}, {0xf9, 2, 'u'},
        {0xc0, 2, 'A'}, {0xc8, 2, 'E'}, {0xcc, 2, 'I'}, {0xd2, 2, 'O'}, {0xd9, 2, 'U'},
        {0xe3, 3, 'a'}, {0xf5, 3, 'o'}, {0xf1, 3, 'n'}, {0xc3, 3, 'A'}, {0xd5, 3, 'O'}, {0xd1, 3, 'N'},
        {0xe2, 4, 'a'}, {0xea, 4, 'e'}, {0xee, 4, 'i'}, {0xf4, 4, 'o'}, {0xfb, 4, 'u'},
        {0xc2, 4, 'A'}, {0xca, 4, 'E'}, {0xce, 4, 'I'}, {0xd4, 4, 'O'}, {0xdb, 4, 'U'},
        {0xe4, 5, 'a'}, {0xeb, 5, 'e'}, {0xef, 5, 'i'}, {0xf6, 5, 'o'}, {0xfc, 5, 'u'},
        {0xc4, 5, 'A'}, {0xcb, 5, 'E'}, {0xcf, 5, 'I'}, {0xd6, 5, 'O'}, {0xdc, 5, 'U'},
        /* a própria marca sozinha: morta + espaço */
        {0xb4, 1, ' '}, {'`', 2, ' '}, {'~', 3, ' '}, {'^', 4, ' '}, {0xa8, 5, ' '},
    };
    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) if (T[i].c == c) { *base = T[i].base; return T[i].morta; }
    return 0;
}

/* keysym (+ modificadores do X já convertidos em HM_*) → até 2 acordes; devolve quantos (0 = sem tradução) */
static int hm_traduz(unsigned long ks, uint8_t mods, int br, HidAcorde *out) {
    int u = hm_especial(ks);
    if (u) { out[0].mod = mods; out[0].uso = u; return 1; }
    int c = -1;
    if (ks >= 0x20 && ks <= 0xff) c = (int)ks;                       /* Latin-1: keysym = código */
    else if ((ks & 0xff000000UL) == 0x01000000UL && (ks & 0xffffff) <= 0xff) c = (int)(ks & 0xff);
    else if (ks == XK_dead_acute) c = 0xb4; else if (ks == XK_dead_grave) c = '`';
    else if (ks == XK_dead_tilde) c = '~'; else if (ks == XK_dead_circumflex) c = '^'; else if (ks == XK_dead_diaeresis) c = 0xa8;
    if (c < 0) return 0;
    uint8_t m = 0;
    if (!br) { u = hm_ascii_us(c, &m); if (!u) return 0; out[0].mod = m | mods; out[0].uso = u; return 1; }
    u = hm_ascii_br(c, &m);
    if (u) { out[0].mod = m | mods; out[0].uso = u; return 1; }
    int base, morta = hm_acento(c, &base);
    if (!morta) return 0;
    out[0] = HM_MORTA[morta];
    u = hm_ascii_br(base, &m); out[1].mod = m; out[1].uso = u;
    return 2;
}

/* UTF-8 → próximo código (Latin-1 ou ASCII; outros viram -1) */
static int hm_utf8(const char **s) {
    const unsigned char *p = (const unsigned char *)*s; int c;
    if (!*p) return 0;
    if (p[0] < 0x80) { c = p[0]; *s += 1; }
    else if ((p[0] & 0xe0) == 0xc0 && p[1]) { c = ((p[0] & 0x1f) << 6) | (p[1] & 0x3f); *s += 2; }
    else { int n = (p[0] & 0xf0) == 0xe0 ? 3 : 4; c = -1; while (n-- && **s) (*s)++; }
    return c;
}
#endif
