#include <math.h>
#include <stdio.h>
#include <string.h>

#include "vektur/vektur.h"

#define REQUIRE(c) do { if (!(c)) { printf("FAILED line %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main(void) {
    vk_engine *e = vk_create();
    vk_prepare(e, 48000);
    REQUIRE(vk_type_count(e) == 55);
    uint32_t midi = vk_add(e, "io.midi-in"), synth = vk_add(e, "test.synth"), out = vk_add(e, "io.audio-out"), cable = 0;
    REQUIRE(midi && synth && out && vk_device_count(e) == 3);
    REQUIRE(vk_connect(e, midi, 0, synth, 0, &cable) == NULL && cable);
    REQUIRE(vk_connect(e, synth, 0, out, 0, NULL) == NULL);
    REQUIRE(vk_connect(e, midi, 0, out, 0, NULL) != NULL);
    vk_param_info p;
    REQUIRE(vk_param_at(e, synth, 0, &p) && !strcmp(p.name, "Cutoff") && !strcmp(p.unit, "Hz"));
    REQUIRE(!vk_param_at(e, synth, 99, &p) && !vk_param_at(e, 999, 0, &p));
    REQUIRE(vk_set_param(e, synth, 0, 1e9f) && vk_get_param(e, synth, 0) == 16000.f);
    vk_port_info q;
    REQUIRE(vk_port_at(e, synth, false, 1, &q) && q.signal == VK_CV);
    vk_cable_info c;
    REQUIRE(vk_cable_count(e) == 2 && vk_cable_at(e, 0, &c) && c.from == midi && !c.feedback);
    vk_start(e);
    vk_send_midi(e, 0x90, 60, 100);
    static float l[4096], r[4096];
    float *o[2] = {l, r}, ml, mr;
    vk_render(e, NULL, o, 4096);
    vk_take_meter(e, &ml, &mr);
    REQUIRE(ml > 0.05f && ml < 1.f && fabsf(ml - mr) < 1e-6f);
    vk_checkpoint(e);
    vk_remove(e, synth), vk_commit(e);
    REQUIRE(vk_device_count(e) == 2 && vk_undo(e) && vk_device_count(e) == 3 && vk_cable_count(e) == 2 && vk_redo(e) && vk_device_count(e) == 2);
    vk_stop(e);
    for (int t = 0; t < vk_template_count(); ++t) { /* every starter rack opens whole and makes sound */
        vk_prepare(e, 48000);
        vk_open_template(e, t);
        REQUIRE(!strlen(vk_notes(e)));
        for (int k = 0; k < vk_cable_count(e); ++k) { vk_cable_info x; vk_cable_at(e, k, &x); REQUIRE(!x.feedback); }
        vk_set_playing(e, true), vk_start(e);
        vk_send_midi(e, 0x90, 60, 100);
        float loud = 0;
        for (int k = 0; k < 120; ++k) vk_render(e, NULL, o, 4096);
        vk_take_meter(e, &ml, &mr);
        loud = ml > mr ? ml : mr;
        printf("  %s: %d devices, peak %.2f\n", vk_template_name(t), vk_device_count(e), loud);
        REQUIRE(loud > 0.05f && loud < 1.6f);
        static char saved[400000];
        strcpy(saved, vk_project_text(e));
        REQUIRE(vk_open_project_text(e, saved) == NULL && !strcmp(saved, vk_project_text(e)) && !strlen(vk_notes(e)));
        vk_stop(e);
    }
    REQUIRE(vk_open_project_text(e, "{}") != NULL);
    vk_destroy(e);
    puts("C interface: pass");
    return 0;
}
