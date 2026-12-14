/* default.dol: starts game.dol next to it, the way gcsh does. Swiss cannot start the game itself
 * (black screen); started through gcsh's loader it runs. */
#include <gccore.h>
#include <fat.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include "dolfile.h"

static const char *const roots[] = { "", "sd:", "carda:", "cardb:", "fat:" };
static char logpath[64];

void dlog(const char *msg) {
    FILE *f = fopen(logpath, "a");
    if (f) { fprintf(f, "%s\n", msg); fclose(f); }
}

void dol_before_jump(void) {
    fatUnmount("sd");
    fatUnmount("carda");
    fatUnmount("cardb");
}

static void stop(const char *msg) {
    printf("\n  %s\n  Turn the GameCube off and on.\n", msg);
    for (;;) VIDEO_WaitVSync();
}

int main(int argc, char **argv) {
    VIDEO_Init();
    PAD_Init();
    GXRModeObj *mode = VIDEO_GetPreferredMode(NULL);
    void *fb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
    CON_Init(fb, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(mode);
    VIDEO_SetNextFramebuffer(fb);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();

    if (!fatInitDefault()) stop("SD card not found");
    char game[64];
    for (unsigned i = 0; i < sizeof(roots) / sizeof(*roots); i++) {
        snprintf(game, sizeof(game), "%s/apps/vrbench/game.dol", roots[i]);
        snprintf(logpath, sizeof(logpath), "%s/apps/vrbench/loader.log", roots[i]);
        if (!access(game, R_OK)) {
            /* bewaard over starts heen: zo overschrijft een start via gcsh die van Swiss niet */
            struct stat st;
            if (!stat(logpath, &st) && st.st_size > 8192) remove(logpath);
            char line[128];
            snprintf(line, sizeof(line), "--- start: argv0 %s, video mode %u", argc > 0 && argv && argv[0] ? argv[0] : "(none)", (unsigned)mode->viTVMode);
            dlog(line);
            dolfile_launch(game);       /* only returns when it failed */
            stop("game.dol could not be started");
        }
    }
    stop("/apps/vrbench/game.dol not found");
    return 0;
}
