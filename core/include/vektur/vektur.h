/* C interface to Vektur Core, for Swift, Objective-C and tools. */
#ifndef VEKTUR_H
#define VEKTUR_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct vk_engine vk_engine;
typedef enum { VK_AUDIO, VK_CV, VK_GATE, VK_CLOCK, VK_MIDI } vk_signal;
typedef enum { VK_LINEAR, VK_LOG, VK_STEPPED } vk_curve;
typedef struct { int32_t id; const char *name; const char *unit; float min, max, def; vk_curve curve; } vk_param_info;
typedef struct { const char *name; vk_signal signal; } vk_port_info;
typedef struct { uint32_t id, from, to; int32_t out_port, in_port; bool feedback; } vk_cable_info;

/* Control thread */
vk_engine *vk_create(void);
void vk_destroy(vk_engine *);
void vk_prepare(vk_engine *, double sample_rate); /* only while stopped */
void vk_start(vk_engine *);
void vk_stop(vk_engine *);
void vk_commit(vk_engine *);
bool vk_pump(vk_engine *); /* call every display frame */

int32_t vk_type_count(const vk_engine *);
const char *vk_type_id(const vk_engine *, int32_t index); /* valid until vk_destroy */

uint32_t vk_add(vk_engine *, const char *type_id); /* 0 on failure */
bool vk_remove(vk_engine *, uint32_t device);
int32_t vk_device_count(const vk_engine *);
uint32_t vk_device_at(const vk_engine *, int32_t index);
const char *vk_device_type(const vk_engine *, uint32_t device);
const char *vk_device_name(const vk_engine *, uint32_t device);
int32_t vk_param_count(const vk_engine *, uint32_t device);
bool vk_param_at(const vk_engine *, uint32_t device, int32_t index, vk_param_info *);
int32_t vk_port_count(const vk_engine *, uint32_t device, bool output);
bool vk_port_at(const vk_engine *, uint32_t device, bool output, int32_t index, vk_port_info *);

/* Returns NULL on success, otherwise a message to show the user. */
const char *vk_connect(vk_engine *, uint32_t from, int32_t out_port, uint32_t to, int32_t in_port, uint32_t *cable);
const char *vk_check(const vk_engine *, uint32_t from, int32_t out_port, uint32_t to, int32_t in_port);
bool vk_disconnect(vk_engine *, uint32_t cable);
int32_t vk_cable_count(const vk_engine *);
bool vk_cable_at(const vk_engine *, int32_t index, vk_cable_info *);

bool vk_set_param(vk_engine *, uint32_t device, int32_t param_id, float value);
float vk_get_param(const vk_engine *, uint32_t device, int32_t param_id);
void vk_set_playing(vk_engine *, bool);
void vk_set_tempo(vk_engine *, double bpm);
void vk_locate(vk_engine *, double ppq);
bool vk_send_midi(vk_engine *, uint8_t status, uint8_t data1, uint8_t data2);
bool vk_play(vk_engine *, uint32_t device, uint8_t status, uint8_t data1, uint8_t data2); /* plays one device by hand */
int32_t vk_latency(const vk_engine *);
void vk_take_meter(vk_engine *, float *left, float *right);

double vk_song_position(const vk_engine *); /* quarter notes */
double vk_tempo(const vk_engine *);

/* Text results stay valid until the next call that returns text. */
const char *vk_choice_name(vk_engine *, uint32_t device, int32_t param_index, int32_t value); /* "" if none */
const char *vk_type_name(vk_engine *, int32_t index);
bool vk_set_label(vk_engine *, uint32_t device, const char *label);
const char *vk_label(vk_engine *, uint32_t device);
bool vk_move(vk_engine *, uint32_t device, int32_t new_index);

/* Pattern and curve data */
int32_t vk_data_size(const vk_engine *, uint32_t device);
bool vk_set_data(vk_engine *, uint32_t device, int32_t index, float value);
float vk_get_data(const vk_engine *, uint32_t device, int32_t index);

/* Samples. Audio is copied. */
int32_t vk_sample_slots(const vk_engine *, uint32_t device);
const char *vk_sample_name(vk_engine *, uint32_t device, int32_t slot); /* "" if empty */
int32_t vk_sample_slices(const vk_engine *, uint32_t device, int32_t slot);
bool vk_set_sample(vk_engine *, uint32_t device, int32_t slot, const char *name, double rate, const float *left, const float *right, int32_t frames);
const char *vk_load_wav(vk_engine *, uint32_t device, int32_t slot, const char *path); /* NULL on success */
bool vk_clear_sample(vk_engine *, uint32_t device, int32_t slot);

/* The song: tracks of note clips, automation and a loop, as JSON in the project format.
   Positions are in quarter notes. Setting it replaces the whole song; it is tidied on the way in. */
const char *vk_song_text(vk_engine *);
bool vk_set_song_text(vk_engine *, const char *json);
double vk_song_length(const vk_engine *);
int32_t vk_split_clip(vk_engine *, int32_t clip, double at);        /* id of the right part, or 0 */
bool vk_quantise_clip(vk_engine *, int32_t clip, double grid, float strength);
bool vk_transpose_clip(vk_engine *, int32_t clip, int32_t semitones);
void vk_set_count_in(vk_engine *, int32_t beats);
void vk_set_click(vk_engine *, bool on);
/* Recording notes: switch capture on, read them out regularly, feed them to a take, then finish it. */
void vk_set_recording(vk_engine *, bool on);
int32_t vk_captured(vk_engine *, double *out, int32_t max);          /* position, note, velocity; velocity 0 is a release */
void vk_take_begin(vk_engine *);
void vk_take_note(vk_engine *, double at, int32_t note, float velocity);
int32_t vk_take_finish(vk_engine *, int32_t track, double now);      /* the clip's id, or 0 when nothing was played */
/* Automation: positions and control positions (0..1) in pairs, replacing what lies under them. */
void vk_write_automation(vk_engine *, uint32_t device, int32_t param, const double *pairs, int32_t count);
float vk_position_of(const vk_engine *, uint32_t device, int32_t param, float value);
float vk_value_at(const vk_engine *, uint32_t device, int32_t param, float position);
/* Rendering to audio, faster than real time. Begin returns the length in frames. */
int64_t vk_bounce_begin(vk_engine *, double sample_rate, double from, double to, double tail_seconds);
int32_t vk_bounce_next(vk_engine *, float *left, float *right, int32_t max);
void vk_bounce_end(vk_engine *);

/* On/off switch. Off passes audio through effects and silences sources. */
bool vk_can_switch(const vk_engine *, uint32_t device);
bool vk_set_on(vk_engine *, uint32_t device, bool on);
bool vk_is_on(const vk_engine *, uint32_t device);

/* Containers: devices folded and saved together. Group 0 means none. */
int32_t vk_add_group(vk_engine *, const char *name);
bool vk_set_group(vk_engine *, uint32_t device, int32_t group);
int32_t vk_group_of(const vk_engine *, uint32_t device);
const char *vk_group_name(vk_engine *, int32_t group);
bool vk_rename_group(vk_engine *, int32_t group, const char *name);
bool vk_group_open(vk_engine *, int32_t group);
bool vk_set_group_open(vk_engine *, int32_t group, bool open);
const char *vk_group_text(vk_engine *, int32_t group);
const char *vk_insert_text(vk_engine *, const char *json); /* adds beside what is there; NULL on success */
int32_t vk_combo_count(void);
const char *vk_combo_name(int32_t index);
const char *vk_combo_note(int32_t index);
void vk_insert_combo(vk_engine *, int32_t index);

/* Presets for one device */
int32_t vk_preset_count(const vk_engine *, uint32_t device);
const char *vk_preset_name(const vk_engine *, uint32_t device, int32_t index);
const char *vk_preset_kind(const vk_engine *, uint32_t device, int32_t index);
bool vk_apply_preset(vk_engine *, uint32_t device, int32_t index);
const char *vk_device_text(vk_engine *, uint32_t device);
const char *vk_apply_device_text(vk_engine *, uint32_t device, const char *json); /* NULL on success */

/* Values for meters and displays */
int32_t vk_readouts(const vk_engine *, uint32_t device, float *out, int32_t max); /* returns how many exist */

/* Finished takes from an AUDIO RECORDER. Pointers stay valid until released. */
const float *vk_recording(const vk_engine *, uint32_t device, int32_t channel, int32_t *frames, double *rate);
void vk_release_recording(vk_engine *, uint32_t device);
bool vk_keep_recording(vk_engine *, uint32_t device); /* copies the take into the device's sample slot */

/* Macro links from a CV output to any control. low and high are positions 0..1. */
typedef struct { uint32_t id, source, target; int32_t output, param_id; float low, high; } vk_macro_info;
uint32_t vk_add_macro(vk_engine *, uint32_t source, int32_t output, uint32_t target, int32_t param_id, float low, float high);
bool vk_remove_macro(vk_engine *, uint32_t macro);
int32_t vk_macro_count(const vk_engine *);
bool vk_macro_at(const vk_engine *, int32_t index, vk_macro_info *);

/* Every sample seen this session, by project file name. Project text finds its samples here,
   so a second engine can follow the first by receiving new library entries, then the text. */
int32_t vk_library_count(vk_engine *);
const char *vk_library_file(vk_engine *, int32_t index);
const float *vk_library_audio(const vk_engine *, int32_t index, int32_t channel, int32_t *frames, double *rate);
const char *vk_library_name(const vk_engine *, int32_t index);
bool vk_library_add(vk_engine *, const char *name, double rate, const float *left, const float *right, int32_t frames);
void vk_library_add_factory(vk_engine *);

/* Undo. Call vk_checkpoint before each edit the user could want to take back. */
void vk_checkpoint(vk_engine *);
bool vk_undo(vk_engine *);
bool vk_redo(vk_engine *);

/* Projects. The text form leaves samples out; the folder form includes them. */
const char *vk_project_text(vk_engine *);
const char *vk_open_project_text(vk_engine *, const char *json); /* NULL on success */
const char *vk_save_project(vk_engine *, const char *folder);    /* NULL on success */
const char *vk_open_project(vk_engine *, const char *folder);    /* NULL on success */
const char *vk_notes(vk_engine *); /* what the last open could not restore, one per line */
int32_t vk_template_count(void);
const char *vk_template_name(int32_t index);
const char *vk_template_note(int32_t index);
void vk_open_template(vk_engine *, int32_t index);

/* Audio thread */
void vk_host_transport(vk_engine *, bool playing, double bpm, double ppq);
void vk_host_midi(vk_engine *, uint8_t status, uint8_t data1, uint8_t data2, int32_t frame);
void vk_host_param(vk_engine *, uint32_t device, int32_t param_index, float value, int32_t frame);
void vk_render(vk_engine *, const float *const *in, float *const *out, int32_t frames);

#ifdef __cplusplus
}
#endif
#endif
