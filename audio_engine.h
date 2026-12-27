#ifndef AUDIO_ENGINE_H
#define AUDIO_ENGINE_H

#include <stdbool.h>
#include <stddef.h>

#define MAX_PLAYLIST_TRACKS 128
#define MAX_SFX_ENTRIES 64

typedef struct {
    char title[64];
    char path[128];
    char context[16];
    float gain;
    bool enabled;
} AudioTrack;

#ifdef NO_AUDIO

static inline void load_audio_data(void) {}
static inline void set_term_audio_mute(bool muted) { (void)muted; }
static inline void init_term_audio(void) {}
static inline void update_term_audio(float dt, bool in_exped, bool in_combat, bool is_boss) {
    (void)dt;
    (void)in_exped;
    (void)in_combat;
    (void)is_boss;
}
static inline void shutdown_term_audio(void) {}

static inline int audio_get_track_count(void) { return 0; }
static inline const AudioTrack* audio_get_track(int idx) {
    (void)idx;
    return NULL;
}
static inline void audio_toggle_track(int idx) { (void)idx; }
static inline void audio_play_track(int idx) { (void)idx; }
static inline void audio_next_track(void) {}
static inline const char* audio_get_now_playing(void) { return "Audio Disabled"; }
static inline void audio_apply_volume(void) {}
static inline void audio_play_sfx(const char* event_id) { (void)event_id; }

#else

void load_audio_data(void);
void set_term_audio_mute(bool muted);
void init_term_audio(void);
void update_term_audio(float dt, bool in_exped, bool in_combat, bool is_boss);
void shutdown_term_audio(void);

int audio_get_track_count(void);
const AudioTrack* audio_get_track(int idx);
void audio_toggle_track(int idx);
void audio_play_track(int idx);
void audio_next_track(void);
const char* audio_get_now_playing(void);
void audio_apply_volume(void);
void audio_play_sfx(const char* event_id);

#endif

#endif