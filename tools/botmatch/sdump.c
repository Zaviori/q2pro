// every trail's samples from ACTION! on, for the movement score:
// trail frame x y z pitch yaw viewheight weapon shot file round team
#include "shared/shared.h"
#include "shared/mvdpath.h"
#include <stdio.h>
#include <stdlib.h>
void Com_LPrintf(print_type_t t, const char *f, ...) { (void)t; (void)f; }
void Com_Error(error_type_t t, const char *f, ...) { (void)t; (void)f; exit(1); }
int main(int argc, char **argv)
{
    int id = 0;
    for (int i = 1; i < argc; i++) {
        FILE *f = fopen(argv[i], "rb"); if (!f) continue;
        fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
        byte *d = malloc(len); if (fread(d, 1, len, f) != (size_t)len) return 1; fclose(f);
        char err[128]; mvp_demo_t *m = MvdPath_Parse(d, len, err, sizeof err); free(d);
        if (!m) { fprintf(stderr, "%s: %s\n", argv[i], err); continue; }
        fprintf(stderr, "%s: %d rounds %d trails\n", argv[i], m->round_count, m->trail_count);
        for (int t = 0; t < m->trail_count; t++, id++) {
            mvp_trail_t *tr = &m->trails[t];
            for (int k = MVP_ACTION_FRAMES; k < tr->count; k++) {
                const mvp_sample_t *s = &m->samples[tr->first + k];
                float p = s->pitch * (360.0f / 65536); if (p > 180) p -= 360;
                printf("%d %d %.1f %.1f %.1f %.1f %.1f %d %d %d %d %d %d\n", id, k, s->origin[0] * 0.125f, s->origin[1] * 0.125f, s->origin[2] * 0.125f,
                       p, s->yaw * (360.0f / 65536), s->viewheight, s->weapon, s->flags & MVP_SHOT, i, tr->round, tr->team);
            }
        }
        MvdPath_Free(m);
    }
    return 0;
}
