/*
 * touchpad-pc 0.1 (24/12, A14 "modos USB", docs/28): o tablet como TECLADO e TOUCHPAD do computador, pelo cabo USB
 * (usb-modo hid: /dev/hidg0, relatório com teclado ID 1 e mouse ID 2; o console ACM e a rede continuam).
 *   - área grande = touchpad (arrastar move o ponteiro, toque curto = clique), faixa à direita = rolagem;
 *   - embaixo: Esquerdo / Arrastar (segura o botão esquerdo) / Direito;
 *   - em cima: teclado na tela (o Brisa Teclados manda as teclas para esta janela e elas vão para o PC), Esc, Tab,
 *     Enter, ⌫, layout do PC (ABNT2/US: o PC interpreta as POSIÇÕES das teclas com o layout dele) e velocidade.
 * Sem o modo hid: aviso e botão "Ligar agora" (usb-modo hid).
 * Linha de comando (testes, docs/13 USB-n): --texto "txt" | --tecla capslock|enter|... | --move dx dy |
 *   --clique [esq|dir] | --roda n   (mandam e saem, sem janela).
 * Testes: TOUCHPAD_SAIDA=arquivo grava os relatórios (9 bytes cada) em vez do /dev/hidg0; TOUCHPAD_ESTADO=arquivo
 * publica zonas e contadores (touchpad-teste).
 * Leveza: dorme em select() (X, hidg0 só quando há fila); status do cabo relido a cada 2 s sem processos.
 */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <cairo/cairo-xlib.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "estacao.h"
#include "idioma.h"
#include "hid-mapa.h"

#define HIDG "/dev/hidg0"
static Display *d; static Window win; static int W = 800, H = 424, scr;
static cairo_surface_t *sup; static cairo_t *cr;
static int fd = -1, saida_arquivo;          /* hidg0 ou arquivo de teste */
static volatile sig_atomic_t sair;
static int br = 1, vel = 2, arrastando, botoes, leds = -1;
static int conectado, modo_hid;              /* do usb-modo / UDC (relidos a cada 2 s) */
static char modo_txt[32];
static long nrel, nperdidos;                 /* relatórios enviados / descartados (PC sumiu) */
static long tot_dx, tot_dy, tot_roda, ncliques, nteclas;

/* ---- fila de relatórios (escrita sem bloquear: o PC lê a cada 1 ms em alta velocidade) ---- */
#define QMAX 512
static uint8_t q[QMAX][9]; static int qlen[QMAX], qi, qn;
static void q_push(const uint8_t *r, int n) {
    if (qn >= QMAX) { nperdidos++; return; }
    int k = (qi + qn) % QMAX; memcpy(q[k], r, n); qlen[k] = n; qn++;
}
static void q_flush(void) {
    while (qn > 0 && fd >= 0) {
        ssize_t w = write(fd, q[qi], saida_arquivo ? 9 : qlen[qi]);
        if (w < 0) {
            if (errno == EAGAIN || errno == EINTR) return;
            nperdidos += qn; qn = 0; return;   /* ESHUTDOWN: cabo fora / modo trocado */
        }
        nrel++; qi = (qi + 1) % QMAX; qn--;
    }
}
static void envia_mouse(int dx, int dy, int roda) {
    while (dx || dy || roda) {
        int x = dx > 127 ? 127 : dx < -127 ? -127 : dx, y = dy > 127 ? 127 : dy < -127 ? -127 : dy;
        int r = roda > 127 ? 127 : roda < -127 ? -127 : roda;
        /* junta com o último relatório de mouse ainda na fila (mesmos botões, sem estourar) */
        if (qn > 0) {
            int k = (qi + qn - 1) % QMAX;
            if (q[k][0] == 2 && q[k][1] == botoes) {
                int nx = (int8_t)q[k][2] + x, ny = (int8_t)q[k][3] + y, nr = (int8_t)q[k][4] + r;
                if (nx >= -127 && nx <= 127 && ny >= -127 && ny <= 127 && nr >= -127 && nr <= 127) {
                    q[k][2] = (uint8_t)(int8_t)nx; q[k][3] = (uint8_t)(int8_t)ny; q[k][4] = (uint8_t)(int8_t)nr;
                    dx -= x; dy -= y; roda -= r; continue;
                }
            }
        }
        uint8_t m[9] = {2, (uint8_t)botoes, (uint8_t)(int8_t)x, (uint8_t)(int8_t)y, (uint8_t)(int8_t)r};
        q_push(m, 5); dx -= x; dy -= y; roda -= r;
    }
}
static void envia_botoes(void) { uint8_t m[9] = {2, (uint8_t)botoes, 0, 0, 0}; q_push(m, 5); }
static void envia_acorde(HidAcorde a) {
    uint8_t k[9] = {1, a.mod, 0, a.uso}; q_push(k, 9);
    uint8_t z[9] = {1, 0}; q_push(z, 9); nteclas++;
}
static int envia_ks(unsigned long ks, uint8_t mods) {
    HidAcorde a[2]; int n = hm_traduz(ks, mods, br, a);
    for (int i = 0; i < n; i++) envia_acorde(a[i]);
    return n;
}
static void solta_tudo(void) {
    botoes = 0; arrastando = 0; envia_botoes();
    uint8_t z[9] = {1, 0}; q_push(z, 9);
}

/* ---- estado do cabo (sem processos) ---- */
static void le_estado(void) {
    FILE *f = fopen("/tmp/usb-modo", "r"); modo_txt[0] = 0;
    if (f) { if (fgets(modo_txt, sizeof modo_txt, f)) modo_txt[strcspn(modo_txt, "\n")] = 0; fclose(f); }
    modo_hid = saida_arquivo || access(HIDG, F_OK) == 0 ? (saida_arquivo || !strcmp(modo_txt, "hid")) : 0;
    char s[32] = ""; conectado = saida_arquivo;
    if (!saida_arquivo) {
        FILE *u = fopen("/sys/class/udc/musb-hdrc.1.auto/state", "r");
        if (u) { if (fgets(s, sizeof s, u)) conectado = !strncmp(s, "configured", 10); fclose(u); }
    }
}
static void abre_hid(void) {
    const char *arq = getenv("TOUCHPAD_SAIDA");
    if (arq && *arq) { fd = open(arq, O_WRONLY | O_CREAT | O_APPEND, 0644); saida_arquivo = 1; return; }
    if (fd < 0 && access(HIDG, F_OK) == 0) fd = open(HIDG, O_RDWR | O_NONBLOCK);
}
static void le_leds(void) {
    if (fd < 0 || saida_arquivo) return;
    uint8_t b[8]; ssize_t n;
    while ((n = read(fd, b, sizeof b)) > 0) if (n >= 2 && b[0] == 1) leds = b[1];
    if (n < 0 && errno != EAGAIN && errno != EINTR) { close(fd); fd = -1; }
}

/* ---- desenho ---- */
enum { Z_TECLADO = 1, Z_ESC, Z_TAB, Z_ENTER, Z_APAGA, Z_LAYOUT, Z_VEL, Z_PAD = 20, Z_ROLA, Z_ESQ = 30, Z_ARRASTA, Z_DIR, Z_LIGAR = 40 };
static double TB = 60, BB = 76, SW = 76;
static struct { double x, y, w, h; } RP, RR;
static int apertado, teclado_aberto;
static void publica(void) {
    const char *p = getenv("TOUCHPAD_ESTADO"); if (!p || !*p) return;
    char t[300]; snprintf(t, sizeof t, "%s.tmp", p); FILE *f = fopen(t, "w"); if (!f) return;
    int ox = 0, oy = 0; Window filho; XTranslateCoordinates(d, win, DefaultRootWindow(d), 0, 0, &ox, &oy, &filho);
    fprintf(f, "W=%d\nH=%d\norigem=%d %d\npad=%.0f %.0f %.0f %.0f\nrola=%.0f %.0f %.0f %.0f\n", W, H, ox, oy,
            RP.x, RP.y, RP.w, RP.h, RR.x, RR.y, RR.w, RR.h);
    fprintf(f, "botoes_y=%.0f\nbarra_y=%.0f\nlayout=%s\nvel=%d\nmodo_hid=%d\nconectado=%d\nleds=%d\nnrel=%ld\nperdidos=%ld\nfila=%d\n",
            H - BB / 2, TB / 2, br ? "br" : "us", vel, modo_hid, conectado, leds, nrel, nperdidos, qn);
    fclose(f); rename(t, p);
}
static void desenha(void) {
    cairo_push_group(cr); zonas_limpa(); tema_carrega();
    est_fundo(cr, W, H);
    /* barra de cima: 7 botões iguais */
    const char *rot[7] = {"", "Esc", "Tab", "Enter", "⌫", br ? "ABNT2" : "US", ""};
    char vt[16]; snprintf(vt, sizeof vt, _("Vel %d"), vel); rot[6] = vt;
    double bw = (W - 16) / 7.0;
    for (int i = 0; i < 7; i++) {
        double x = 8 + i * bw; int z = Z_TECLADO + i;
        est_pilula(cr, x + 3, 8, bw - 6, TB - 14, rot[i], i == 0 && teclado_aberto ? T.destaque : "#5b7894", apertado == z, 14);
        if (i == 0) est_glifo(cr, "teclado", x + bw / 2, 8 + (TB - 14) / 2, 24, "#ffffff", 1);
        zona(x, 0, bw, TB, z);
    }
    /* touchpad */
    RP.x = 8; RP.y = TB + 4; RP.w = W - 16 - SW - 8; RP.h = H - TB - BB - 8;
    RR.x = RP.x + RP.w + 8; RR.y = RP.y; RR.w = SW; RR.h = RP.h;
    est_cor(cr, T.cartao, 1); est_ret(cr, RP.x, RP.y, RP.w, RP.h, 18); cairo_fill(cr);
    est_cor(cr, T.texto2, 0.35); cairo_set_line_width(cr, 2); est_ret(cr, RP.x + 1, RP.y + 1, RP.w - 2, RP.h - 2, 18); cairo_stroke(cr);
    est_cor(cr, T.cartao, apertado == Z_ROLA ? 0.7 : 1); est_ret(cr, RR.x, RR.y, RR.w, RR.h, 18); cairo_fill(cr);
    est_cor(cr, T.texto2, 0.8); est_texto(cr, "▲", RR.x + RR.w / 2, RR.y + 34, 18, 0, 1, 0);
    est_texto(cr, "▼", RR.x + RR.w / 2, RR.y + RR.h - 18, 18, 0, 1, 0);
    est_texto(cr, _("rolar"), RR.x + RR.w / 2, RR.y + RR.h / 2 + 5, 12, 0, 1, RR.w - 6);
    zona(RR.x, RR.y, RR.w + 8, RR.h, Z_ROLA);
    if (!modo_hid) {
        const char *nm = !strcmp(modo_txt, "carga") ? _("Carregar") : !strcmp(modo_txt, "arquivos") ? _("Arquivos") :
                         !strcmp(modo_txt, "rede") ? _("Rede") : modo_txt[0] ? modo_txt : _("desligado");
        char m[160]; snprintf(m, sizeof m, _("O cabo USB está no modo \"%s\"."), nm);
        est_cor(cr, T.texto, 1); est_texto(cr, m, RP.x + RP.w / 2, RP.y + RP.h / 2 - 44, 16, 1, 1, RP.w - 30);
        est_cor(cr, T.texto2, 1); est_texto(cr, _("Para usar o tablet como teclado e touchpad do computador, ligue o modo Teclado e touchpad."),
                                            RP.x + RP.w / 2, RP.y + RP.h / 2 - 16, 12.5, 0, 1, RP.w - 30);
        double lw = 240; est_pilula(cr, RP.x + (RP.w - lw) / 2, RP.y + RP.h / 2 + 8, lw, 52, _("Ligar agora"), T.ok, apertado == Z_LIGAR, 16);
        zona(RP.x + (RP.w - lw) / 2, RP.y + RP.h / 2, lw, 66, Z_LIGAR);
    } else {
        est_cor(cr, conectado ? T.ok : T.perigo, 1);
        est_texto(cr, conectado ? _("Conectado ao computador") : _("Sem computador: ligue o cabo num PC"), RP.x + 18, RP.y + 28, 13, 1, 0, RP.w - 120);
        if (leds >= 0 && (leds & 2)) { est_cor(cr, T.destaque, 1); est_texto(cr, "CAPS", RP.x + RP.w - 18, RP.y + 28, 12, 1, 2, 0); }
        est_cor(cr, T.texto2, 0.6);
        est_texto(cr, _("Arraste para mover o ponteiro · toque para clicar"), RP.x + RP.w / 2, RP.y + RP.h - 18, 12, 0, 1, RP.w - 30);
        zona(RP.x, RP.y, RP.w, RP.h, Z_PAD);
    }
    /* botões de baixo */
    const char *rb[3] = {_("Esquerdo"), arrastando ? _("Arrastando") : _("Arrastar"), _("Direito")};
    double w3 = (W - 16) / 3.0;
    for (int i = 0; i < 3; i++) {
        int z = Z_ESQ + i; int ativo = (i == 0 && (botoes & 1) && !arrastando) || (i == 1 && arrastando) || (i == 2 && (botoes & 2));
        est_pilula(cr, 8 + i * w3 + 4, H - BB + 6, w3 - 8, BB - 14, rb[i], ativo ? T.destaque : "#5b7894", apertado == z, 16);
        zona(8 + i * w3, H - BB, w3, BB, z);
    }
    cairo_pop_group_to_source(cr); cairo_paint(cr); cairo_surface_flush(sup); XFlush(d);
    publica();
}

/* ---- linha de comando (testes): manda e sai ---- */
static void espera_fila(int ms) {
    for (int t = 0; qn > 0 && t < ms; t += 5) { q_flush(); if (qn) { struct pollfd p = {fd, POLLOUT, 0}; poll(&p, 1, 5); } }
}
static int cli(int argc, char **argv) {
    abre_hid(); if (fd < 0) { fprintf(stderr, "touchpad-pc: sem %s (usb-modo hid)\n", HIDG); return 2; }
    const char *a = argv[1];
    if (!strcmp(a, "--texto") && argc > 2) {
        const char *s = argv[2]; int c, falta = 0;
        while ((c = hm_utf8(&s)) != 0) {
            if (c == '\n') envia_ks(XK_Return, 0); else if (c < 0 || !envia_ks((unsigned long)c, 0)) falta++;
            espera_fila(500);
        }
        if (falta) fprintf(stderr, "touchpad-pc: %d caractere(s) sem tecla no layout %s\n", falta, br ? "br" : "us");
    } else if (!strcmp(a, "--tecla") && argc > 2) {
        const char *n = argv[2]; unsigned long ks = 0;
        if (!strcasecmp(n, "capslock")) ks = XK_Caps_Lock; else if (!strcasecmp(n, "enter")) ks = XK_Return;
        else if (!strcasecmp(n, "esc")) ks = XK_Escape; else if (!strcasecmp(n, "tab")) ks = XK_Tab;
        else if (!strcasecmp(n, "apaga")) ks = XK_BackSpace; else ks = XStringToKeysym(n);
        if (!ks || !envia_ks(ks, 0)) { fprintf(stderr, "touchpad-pc: tecla %s?\n", n); return 1; }
    } else if (!strcmp(a, "--move") && argc > 3) envia_mouse(atoi(argv[2]), atoi(argv[3]), 0);
    else if (!strcmp(a, "--roda") && argc > 2) envia_mouse(0, 0, atoi(argv[2]));
    else if (!strcmp(a, "--clique")) {
        int b = argc > 2 && !strcmp(argv[2], "dir") ? 2 : 1;
        botoes = b; envia_botoes(); espera_fila(500); usleep(30000); botoes = 0; envia_botoes();
    } else { fprintf(stderr, "uso: touchpad-pc [--texto T | --tecla NOME | --move DX DY | --roda N | --clique [esq|dir]]\n"); return 1; }
    espera_fila(2000);
    return qn ? 3 : 0;
}

static void ao_sinal(int s) { (void)s; sair = 1; }
static double agora(void) { struct timeval tv; gettimeofday(&tv, NULL); return tv.tv_sec + tv.tv_usec / 1e6; }
static void troca_teclado(void) {
    teclado_aberto = !teclado_aberto;
    if (teclado_aberto) { est_foca(d, win); est_executa("teclado mostrar"); } else est_executa("teclado esconder");
}

int main(int argc, char **argv) {
    { const char *l = conf_le("hid_layout", "br"); br = strcmp(l, "us") != 0; vel = conf_le_int("touchpad_vel", 2); if (vel < 1 || vel > 5) vel = 2; }
    if (getenv("TOUCHPAD_LAYOUT")) br = strcmp(getenv("TOUCHPAD_LAYOUT"), "us") != 0;
    if (argc > 1 && argv[1][0] == '-' && argv[1][1] == '-') return cli(argc, argv);
    if (!(d = XOpenDisplay(NULL))) return 1;
    tema_carrega();
    if (est_ja_aberto(d, "touchpad-pc")) return 0;
    idioma_inicia("touchpad-pc");
    signal(SIGTERM, ao_sinal); signal(SIGINT, ao_sinal); signal(SIGPIPE, SIG_IGN);
    scr = DefaultScreen(d); W = DisplayWidth(d, scr); H = DisplayHeight(d, scr);
    win = XCreateSimpleWindow(d, RootWindow(d, scr), 0, 0, W, H, 0, 0, BlackPixel(d, scr));
    est_janela_app(d, win, _("Teclado e touchpad"), "touchpad-pc");
    XSelectInput(d, win, ExposureMask | ButtonPressMask | ButtonReleaseMask | Button1MotionMask | StructureNotifyMask | KeyPressMask | FocusChangeMask);
    XMapRaised(d, win);
    sup = cairo_xlib_surface_create(d, win, DefaultVisual(d, scr), W, H); cr = cairo_create(sup);
    abre_hid(); le_estado();
    static const double FATOR[5] = {0.8, 1.2, 1.7, 2.3, 3.0};
    int alvo = -1, px = 0, py = 0, ux = 0, uy = 0, movendo = 0; double t0 = 0, fx = 0, fy = 0, rola_acc = 0;
    double prox_estado = agora() + 2;
    while (!sair) {
        while (XPending(d) && !sair) {
            XEvent e; XNextEvent(d, &e);
            if (est_pediu_fechar(&e)) { sair = 1; break; }
            if (e.type == Expose && e.xexpose.count == 0) desenha();
            else if (e.type == ConfigureNotify && (e.xconfigure.width != W || e.xconfigure.height != H)) {
                W = e.xconfigure.width; H = e.xconfigure.height; cairo_xlib_surface_set_size(sup, W, H); desenha();
            } else if (e.type == KeyPress) {
                char b[16]; KeySym ks = 0; XLookupString(&e.xkey, b, sizeof b, &ks, NULL);
                uint8_t m = 0; unsigned st = e.xkey.state;
                if (st & ControlMask) m |= HM_CTRL;
                if (st & Mod1Mask) m |= HM_ALT;
                if (st & Mod4Mask) m |= HM_GUI;
                if (m) { KeySym k0 = XLookupKeysym(&e.xkey, 0); if (k0) ks = k0; }
                if ((st & ShiftMask) && hm_especial(ks)) m |= HM_SHIFT;
                if (ks == XK_Shift_L || ks == XK_Shift_R || ks == XK_Control_L || ks == XK_Control_R || ks == XK_Alt_L ||
                    ks == XK_Alt_R || ks == XK_ISO_Level3_Shift || ks == XK_Super_L) continue;
                envia_ks(ks, m);
            } else if (e.type == ButtonPress && e.xbutton.button == 1) {
                int z = zona_em(e.xbutton.x, e.xbutton.y); alvo = z; px = ux = e.xbutton.x; py = uy = e.xbutton.y;
                t0 = agora(); movendo = 0; fx = fy = 0; rola_acc = 0;
                if (z == Z_ESQ) { botoes |= 1; envia_botoes(); }
                else if (z == Z_DIR) { botoes |= 2; envia_botoes(); }
                if (z != Z_PAD && z != Z_ROLA) { apertado = z; desenha(); }
                else if (z == Z_ROLA) { apertado = z; desenha(); }
            } else if (e.type == MotionNotify) {
                while (XCheckTypedWindowEvent(d, win, MotionNotify, &e)) ;   /* só o último */
                int x = e.xmotion.x, y = e.xmotion.y;
                if (alvo == Z_PAD) {
                    if (!movendo && (abs(x - px) > 6 || abs(y - py) > 6)) movendo = 1;   /* conta desde o aperto: com eventos juntados, o 1º movimento já pode ser o arrasto todo */
                    if (movendo) {
                        double dx = x - ux, dy = y - uy, v = sqrt(dx * dx + dy * dy), f = FATOR[vel - 1] * (v > 10 ? 1.5 : 1);
                        fx += dx * f; fy += dy * f; int ix = (int)fx, iy = (int)fy; fx -= ix; fy -= iy;
                        if (ix || iy) { envia_mouse(ix, iy, 0); tot_dx += ix; tot_dy += iy; }
                        ux = x; uy = y;
                    }
                } else if (alvo == Z_ROLA) {
                    rola_acc += y - uy; uy = y;
                    while (rola_acc >= 18) { envia_mouse(0, 0, -1); rola_acc -= 18; tot_roda--; }
                    while (rola_acc <= -18) { envia_mouse(0, 0, 1); rola_acc += 18; tot_roda++; }
                }
            } else if (e.type == ButtonRelease && e.xbutton.button == 1) {
                int z = zona_em(e.xbutton.x, e.xbutton.y), a = alvo; alvo = -1; apertado = 0;
                if (a == Z_ESQ) { botoes &= ~1; if (arrastando) botoes |= 1; envia_botoes(); desenha(); continue; }
                if (a == Z_DIR) { botoes &= ~2; envia_botoes(); desenha(); continue; }
                if (a == Z_PAD) {
                    if (!movendo && agora() - t0 < 0.3) {   /* toque curto = clique (ou fim do arrastar) */
                        if (arrastando) { arrastando = 0; botoes &= ~1; envia_botoes(); desenha(); }
                        else { botoes |= 1; envia_botoes(); botoes &= ~1; envia_botoes(); ncliques++; }
                    }
                    continue;
                }
                if (a == Z_ROLA) { desenha(); continue; }
                if (z != a || z < 0) { desenha(); continue; }
                switch (z) {
                case Z_TECLADO: troca_teclado(); break;
                case Z_ESC: envia_ks(XK_Escape, 0); break;
                case Z_TAB: envia_ks(XK_Tab, 0); break;
                case Z_ENTER: envia_ks(XK_Return, 0); break;
                case Z_APAGA: envia_ks(XK_BackSpace, 0); break;
                case Z_LAYOUT: br = !br; conf_grava("hid_layout", br ? "br" : "us"); break;
                case Z_VEL: { vel = vel % 5 + 1; char v[4]; snprintf(v, sizeof v, "%d", vel); conf_grava("touchpad_vel", v); break; }
                case Z_ARRASTA: arrastando = !arrastando; if (arrastando) botoes |= 1; else botoes &= ~1; envia_botoes(); break;
                case Z_LIGAR: est_executa("usb-modo hid > /tmp/touchpad-ligar.log 2>&1"); prox_estado = agora() + 1.5; break;
                }
                desenha();
            }
        }
        if (sair) break;
        q_flush();
        double t = agora();
        if (t >= prox_estado) {
            int a = modo_hid, c = conectado, l = leds;
            if (fd < 0) abre_hid();
            le_estado(); le_leds();
            if (a != modo_hid || c != conectado || l != leds) desenha();
            prox_estado = t + 2;
        }
        fd_set rf, wf; FD_ZERO(&rf); FD_ZERO(&wf); int xf = ConnectionNumber(d), mx = xf;
        FD_SET(xf, &rf);
        if (fd >= 0 && !saida_arquivo) { FD_SET(fd, &rf); if (qn) FD_SET(fd, &wf); if (fd > mx) mx = fd; }
        double espera = prox_estado - agora(); if (espera < 0) espera = 0; if (qn && saida_arquivo) espera = 0.005;
        struct timeval tv = {(long)espera, (long)((espera - (long)espera) * 1e6)};
        if (select(mx + 1, &rf, &wf, NULL, &tv) > 0 && fd >= 0 && FD_ISSET(fd, &rf)) {
            int l = leds; le_leds(); if (l != leds) desenha();
        }
    }
    /* sai com tudo solto (nenhum botão ou tecla presa no PC) */
    solta_tudo(); espera_fila(300);
    if (teclado_aberto) est_executa("teclado esconder");
    return 0;
}
