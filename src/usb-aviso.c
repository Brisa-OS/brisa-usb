/*
 * usb-aviso 0.1 (24/12, A14 "modos USB", docs/28): o aviso "Conectado ao computador" e o vigia do cabo.
 *   usb-aviso --vigia   no fundo (gancho /usr/lib/estacao/servicos/usb-aviso, instância única por flock): dorme em
 *                       poll() no estado do UDC (/sys/class/udc/<udc>/state, sysfs_notify: custo zero parado). Quando
 *                       um computador configura o gadget (o carregador de parede nunca chega a "configured"), aplica o
 *                       modo lembrado (usb_padrao, padrão "rede") e, com usb_avisar=1 (padrão), abre o painel. A
 *                       reconexão causada por uma troca de modo (/tmp/usb-modo.troca, < 10 s) não conta.
 *   usb-aviso           o painel: flutuante sobre a tela escurecida (como o menu do Power), 4 escolhas grandes
 *                       (Carregar / Arquivos / Rede / Teclado e touchpad), a atual marcada. Tocar troca ao vivo
 *                       (usb-modo) e, em Teclado e touchpad, abre o app. Fora/Fechar/30 s fecha.
 *                       USB_AVISO_ESTADO=arquivo publica as zonas (teste automático).
 * 0.2 (25/12, usb_padrao virou "carga" sozinho 2×): a escolha vale SÓ PARA ESTA CONEXÃO; o padrão só muda com a chave
 *   "Sempre usar este modo" ligada (desligada a cada abertura). Toque só curto e parado (est_gesto: ≤ 12 px, ≤ 400 ms, sem
 *   emenda de rolagem) e nada nos primeiros 800 ms (USB_AVISO_ESPERA_MS) depois de abrir: o painel aparece por cima do
 *   que o dedo estava fazendo. O vigia que (re)começa com o cabo já ligado (X reiniciado) não trata isso como conexão nova.
 */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <cairo/cairo-xlib.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <time.h>
#include <unistd.h>
#include "estacao.h"
#include "idioma.h"

static const char *MODOS[4] = {"carga", "arquivos", "rede", "hid"};
static const char *ROT[4] = {N_("Carregar"), N_("Arquivos"), N_("Rede"), N_("Teclado e touchpad")};
static const char *DESC[4] = {N_("só carrega a bateria"), N_("fotos e documentos (MTP)"), N_("SSH e internet pelo cabo"), N_("controlar o computador")};
static const char *ICO[4] = {"energia", "pasta", "globo", "teclado"};

static void modo_atual(char *m, size_t n) {
    m[0] = 0; FILE *f = fopen("/tmp/usb-modo", "r");
    if (f) { if (fgets(m, n, f)) m[strcspn(m, "\n")] = 0; fclose(f); }
}
static double uptime(void) { double u = 0; FILE *f = fopen("/proc/uptime", "r"); if (f) { if (fscanf(f, "%lf", &u) != 1) u = 0; fclose(f); } return u; }

/* ------------------------------------------------------------------ vigia */
static int vigia(void) {
    int lk = open("/tmp/usb-aviso-vigia.lock", O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lk >= 0 && flock(lk, LOCK_EX | LOCK_NB) < 0) return 0;   /* já rodando */
    char p[160] = ""; FILE *l = popen("ls -d /sys/class/udc/* 2>/dev/null | head -1", "r");
    if (l) { if (fgets(p, sizeof p, l)) p[strcspn(p, "\n")] = 0; pclose(l); }
    if (!p[0]) return 0;
    strncat(p, "/state", sizeof p - strlen(p) - 1);
    int fd = open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return 0;
    char ant[32] = "", est[32];
    int primeira = access("/tmp/usb-aviso.visto", F_OK) != 0;   /* cabo já ligado no boot: avisa uma vez por boot */
    if (!primeira) {   /* 25/12: vigia religado (X reiniciado, teste) com o cabo já ligado: o estado atual não é conexão nova */
        ssize_t n = read(fd, ant, sizeof ant - 1); ant[n > 0 ? n : 0] = 0; ant[strcspn(ant, "\n")] = 0;
    }
    for (;;) {
        lseek(fd, 0, SEEK_SET); ssize_t n = read(fd, est, sizeof est - 1); est[n > 0 ? n : 0] = 0; est[strcspn(est, "\n")] = 0;
        int ligou = !strcmp(est, "configured") && (strcmp(ant, "configured") || primeira);
        if (primeira) { primeira = 0; FILE *v = fopen("/tmp/usb-aviso.visto", "w"); if (v) fclose(v); if (strcmp(est, "configured")) ligou = 0; }
        if (ligou) {
            double t = 0; FILE *f = fopen("/tmp/usb-modo.troca", "r"); if (f) { if (fscanf(f, "%lf", &t) != 1) t = 0; fclose(f); }
            if (!t || uptime() - t > 10) {
                char m[32]; modo_atual(m, sizeof m);
                const char *pad = conf_le("usb_padrao", "rede");
                FILE *lg = fopen("/tmp/usb-modo.log", "a");
                if (lg) { fprintf(lg, "%.0f usb-aviso: computador conectado (modo %s, padrão %s)\n", uptime(), m, pad); fclose(lg); }
                if (strcmp(m, pad)) {
                    char c[96]; snprintf(c, sizeof c, "usb-modo %s >/dev/null 2>&1", pad);
                    for (int i = 0; i < 4; i++) if (!strcmp(pad, MODOS[i])) { est_sistema(c); break; }
                }
                if (conf_le_int("usb_avisar", 1)) est_executa("usb-aviso");
            }
        }
        snprintf(ant, sizeof ant, "%s", est);
        struct pollfd pf = {fd, POLLPRI | POLLERR, 0};
        if (poll(&pf, 1, -1) < 0) sleep(1);
    }
}

/* ------------------------------------------------------------------ painel */
static Display *d; static Window win; static int W = 800, H = 480;
static cairo_surface_t *sup, *fundo; static cairo_t *cr;
static int apertado, trocando = -1, sempre; static char atual[32];
enum { Z_FORA = 1, Z_FECHAR = 2, Z_SEMPRE = 3, Z_MODO = 10 };
static void publica(double px, double py, double pw, double ph) {
    const char *p = getenv("USB_AVISO_ESTADO"); if (!p || !*p) return;
    FILE *f = fopen(p, "w"); if (!f) return;
    fprintf(f, "W=%d\nH=%d\npainel=%.0f %.0f %.0f %.0f\natual=%s\nsempre=%d\nversao=0.2\n", W, H, px, py, pw, ph, atual, sempre);
    for (int i = 0; i < est_nz; i++) fprintf(f, "zona=%d %.0f %.0f %.0f %.0f\n", est_z[i].id, est_z[i].x, est_z[i].y, est_z[i].w, est_z[i].h);
    fclose(f);
}
static void desenha(void) {
    cairo_push_group(cr); zonas_limpa(); tema_carrega();
    if (fundo) { cairo_set_source_surface(cr, fundo, 0, 0); cairo_paint(cr); } else { cairo_set_source_rgb(cr, 0, 0, 0); cairo_paint(cr); }
    cairo_set_source_rgba(cr, 0, 0, 0, 0.62); cairo_paint(cr);
    zona(0, 0, W, H, Z_FORA);
    int ret = W < 600;
    double pw = ret ? W - 24 : 620, bh = ret ? 76 : 96, ph = 92 + (ret ? 4 * (bh + 10) : 2 * (bh + 12)) + 64;
    if (ph > H - 16) ph = H - 16;
    double px = (W - pw) / 2, py = (H - ph) / 2;
    est_ret(cr, px + 4, py + 8, pw, ph, 24); cairo_set_source_rgba(cr, 0, 0, 0, 0.35); cairo_fill(cr);
    est_ret(cr, px, py, pw, ph, 24); est_cor(cr, T.cartao, 0.98); cairo_fill(cr);
    zona(px, py, pw, ph, 0);
    est_glifo(cr, "pendrive", px + 40, py + 40, 30, T.destaque, 1);
    est_cor(cr, T.texto, 1); est_texto(cr, _("Conectado ao computador"), px + 70, py + 38, 19, 1, 0, pw - 90);
    est_cor(cr, T.texto2, 1); est_texto(cr, _("Usar o cabo USB para:"), px + 70, py + 62, 13, 0, 0, pw - 90);
    double y0 = py + 84, bw = ret ? pw - 32 : (pw - 44) / 2;
    for (int i = 0; i < 4; i++) {
        double bx = ret ? px + 16 : px + 16 + (i % 2) * (bw + 12), by = ret ? y0 + i * (bh + 10) : y0 + (i / 2) * (bh + 12);
        int eh = !strcmp(atual, MODOS[i]), z = Z_MODO + i;
        est_ret(cr, bx, by, bw, bh, 16);
        est_cor(cr, eh ? T.destaque : T.cartao_ap, apertado == z ? 0.7 : (eh ? 0.95 : 1)); cairo_fill(cr);
        const char *ct = eh ? "#ffffff" : T.texto, *c2 = eh ? "#e8eef6" : T.texto2;
        est_glifo(cr, ICO[i], bx + 34, by + bh / 2, 28, ct, 1);
        est_cor(cr, ct, 1); est_texto(cr, trocando == i ? _("Trocando…") : _(ROT[i]), bx + 64, by + bh / 2 - (ret ? 2 : 4), ret ? 16 : 17, 1, 0, bw - 76);
        est_cor(cr, c2, 1); est_texto(cr, eh ? _("em uso") : _(DESC[i]), bx + 64, by + bh / 2 + (ret ? 18 : 20), 12, 0, 0, bw - 76);
        zona(bx, by, bw, bh, z);
    }
    double fy = py + ph - 56;
    {   /* 0.2 (25/12): chave "Sempre usar este modo" (desligada = só esta conexão) no lugar da nota "a escolha fica como padrão" */
        est_interruptor(cr, px + 12, fy + 28, sempre);
        est_cor(cr, T.texto, 1); est_texto(cr, _("Sempre usar este modo"), px + 76, fy + 24, 14, 1, 0, pw - 250);
        est_cor(cr, T.texto2, 1); est_texto(cr, sempre ? _("vira o padrão ao conectar") : _("desligado: vale só para esta conexão"), px + 76, fy + 43, 11.5, 0, 0, pw - 250);
        zona(px + 8, fy, pw - 170, 56, Z_SEMPRE);
    }
    est_pilula(cr, px + pw - 146, fy + 4, 130, 46, _("Fechar"), "#8a9bb0", apertado == Z_FECHAR, 15);
    zona(px + pw - 150, fy, 138, 56, Z_FECHAR);
    cairo_pop_group_to_source(cr); cairo_paint(cr); cairo_surface_flush(sup); if (d) XFlush(d);
    publica(px, py, pw, ph);
}
static void copia_tela(Window raiz) {   /* mesmo fundo escurecido do menu-energia */
    fundo = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H);
    XImage *im = XGetImage(d, raiz, 0, 0, W, H, AllPlanes, ZPixmap);
    if (!im) { cairo_surface_destroy(fundo); fundo = NULL; return; }
    cairo_surface_flush(fundo);
    unsigned char *dst = cairo_image_surface_get_data(fundo); int ds = cairo_image_surface_get_stride(fundo);
    for (int y = 0; y < H; y++) {
        uint32_t *o = (uint32_t *)(dst + y * ds);
        if (im->bits_per_pixel == 16) {
            const uint16_t *i16 = (const uint16_t *)(im->data + y * im->bytes_per_line);
            for (int x = 0; x < W; x++) { unsigned v = i16[x]; o[x] = ((v >> 11 & 31) * 255 / 31) << 16 | ((v >> 5 & 63) * 255 / 63) << 8 | (v & 31) * 255 / 31; }
        } else if (im->bits_per_pixel == 32) memcpy(o, im->data + y * im->bytes_per_line, W * 4);
        else for (int x = 0; x < W; x++) o[x] = XGetPixel(im, x, y) & 0xffffff;
    }
    cairo_surface_mark_dirty(fundo); XDestroyImage(im);
}
static int painel(void) {
    int lk = open("/tmp/usb-aviso.lock", O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lk >= 0 && flock(lk, LOCK_EX | LOCK_NB) < 0) return 0;
    if (!(d = XOpenDisplay(NULL))) return 1;
    tema_carrega(); idioma_inicia("usb-aviso");
    modo_atual(atual, sizeof atual);
    int scr = DefaultScreen(d); Window raiz = RootWindow(d, scr); W = DisplayWidth(d, scr); H = DisplayHeight(d, scr);
    copia_tela(raiz);
    XSetWindowAttributes at = {0}; at.override_redirect = True; at.background_pixel = BlackPixel(d, scr);
    win = XCreateWindow(d, raiz, 0, 0, W, H, 0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixel, &at);
    XClassHint ch = {"usb-aviso", "usb-aviso"}; XSetClassHint(d, win, &ch);
    XSelectInput(d, win, ExposureMask | ButtonPressMask | ButtonReleaseMask | Button1MotionMask | KeyPressMask);
    XMapRaised(d, win);
    XGrabPointer(d, win, False, ButtonPressMask | ButtonReleaseMask | Button1MotionMask, GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
    sup = cairo_xlib_surface_create(d, win, DefaultVisual(d, scr), W, H); cr = cairo_create(sup);
    time_t fim = time(NULL) + 30; int alvo = -1; EstGesto g = {0};
    const char *em = getenv("USB_AVISO_ESPERA_MS"); double aberto = uptime(), espera = (em && *em ? atoi(em) : 800) / 1000.0;
    for (;;) {
        while (XPending(d)) {
            XEvent e; XNextEvent(d, &e);
            if (e.type == KeyPress) return 0;
            if (e.type == Expose && e.xexpose.count == 0) desenha();
            else if (e.type == ButtonPress && e.xbutton.button == 1) {
                if (uptime() - aberto < espera) { alvo = -1; continue; }   /* o dedo que já vinha tocando outra coisa */
                est_gesto_aperta(&g, &e.xbutton);
                alvo = zona_em(e.xbutton.x, e.xbutton.y); apertado = alvo; desenha(); fim = time(NULL) + 30;
            }
            else if (e.type == MotionNotify) est_gesto_move(&g, e.xmotion.x, e.xmotion.y);
            else if (e.type == ButtonRelease && e.xbutton.button == 1) {
                int z = zona_em(e.xbutton.x, e.xbutton.y), clique = alvo >= 0 && est_gesto_clique(&g, &e.xbutton); apertado = 0;
                if (alvo >= 0 && z == alvo && (clique || z == Z_FORA)) {
                    if (z == Z_FORA || z == Z_FECHAR) return 0;
                    if (z == Z_SEMPRE) { sempre = !sempre; alvo = -1; desenha(); continue; }
                    if (z >= Z_MODO && z < Z_MODO + 4) {
                        int i = z - Z_MODO; char c[160];
                        trocando = i; desenha(); XSync(d, False);
                        if (sempre) snprintf(c, sizeof c, "usb-modo %s >/dev/null 2>&1; usb-modo padrao %s", MODOS[i], MODOS[i]);
                        else snprintf(c, sizeof c, "usb-modo %s >/dev/null 2>&1", MODOS[i]);
                        est_sistema(c);
                        if (i == 3) est_executa("touchpad-pc");
                        return 0;
                    }
                }
                alvo = -1; desenha();
            }
        }
        if (time(NULL) >= fim) return 0;
        struct pollfd p = {ConnectionNumber(d), POLLIN, 0}; poll(&p, 1, 1000);
    }
}

int main(int argc, char **argv) {
    EST_TEXTO_RESPONSIVO = 1;   /* F6 (24/12): rótulos com limite → curta/piso/"…" */
    if (argc > 1 && !strcmp(argv[1], "--vigia")) return vigia();
    if (getenv("USB_AVISO_PNG")) {   /* F6 (24/12): prévia sem X (fundo preto); USB_AVISO_W/_H */
        tema_carrega(); idioma_inicia("usb-aviso"); snprintf(atual, sizeof atual, "rede");
        if (getenv("USB_AVISO_W")) W = atoi(getenv("USB_AVISO_W"));
        if (getenv("USB_AVISO_H")) H = atoi(getenv("USB_AVISO_H"));
        sup = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H); cr = cairo_create(sup);
        desenha(); cairo_surface_write_to_png(sup, getenv("USB_AVISO_PNG")); return 0;
    }
    return painel();
}
