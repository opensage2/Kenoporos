#include "audio_engine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "ecs_globals.h"
#include "ecs_loaders.h"

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

typedef struct {
    char hq_track[128];
    char explore_base[128];
    char combat_layer[128];
    char combat_boss[128];
    float hq_silence_sec;
    float fade_sec;
} AudioConfig;

#ifdef _WIN32
#include <windows.h>
static unsigned long long sfx_now_ms(void) { return (unsigned long long)GetTickCount64(); }
#else
#include <time.h>
static unsigned long long sfx_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000ULL + (unsigned long long)(ts.tv_nsec / 1000000L);
}
#endif

typedef struct {
    char id[32];
    char path[128];
    unsigned long long last_played_ms;
} SfxEntry;

static AudioConfig gAudio;
static ma_engine g_audio;

static ma_sound g_bgm[2];
static bool g_bgm_used[2] = {false, false};
static int g_bgm_cur = 0;
static ma_sound g_bgm_layer;
static bool g_audio_ready = false;

static bool g_layer_loaded = false;
static bool g_layer_attempted = false;
static char g_cur_base[128] = "";
static float g_base_fade = 1.0f;
static float g_prev_fade = 0.0f;
static float g_base_gain = 1.0f;
static float g_prev_gain = 1.0f;
static float g_layer_vol = 0.0f;
static float g_hq_silence_timer = 0.0f;

static SfxEntry g_sfx[MAX_SFX_ENTRIES];
static int g_sfx_count = 0;

static AudioTrack g_tracks[MAX_PLAYLIST_TRACKS];
static int g_track_count = 0;
static int g_current_track_idx = -1;
static bool g_manual_override = false;
static char g_active_ctx[16] = "";

static void add_track_unique(const char* title, const char* path, const char* ctx, float gain) {
    if (!path || path[0] == '\0' || g_track_count >= MAX_PLAYLIST_TRACKS) return;

    FILE* fp = fopen(path, "rb");
    if (!fp) return;
    fclose(fp);

    for (int i = 0; i < g_track_count; i++) {
        if (strcmp(g_tracks[i].path, path) == 0) {
            snprintf(g_tracks[i].title, sizeof(g_tracks[i].title), "%s", (title && title[0]) ? title : path);
            snprintf(g_tracks[i].context, sizeof(g_tracks[i].context), "%s", (ctx && ctx[0]) ? ctx : "any");
            g_tracks[i].gain = (gain > 0.0f) ? gain : 1.0f;
            return;
        }
    }
    AudioTrack* t = &g_tracks[g_track_count++];
    snprintf(t->title, sizeof(t->title), "%s", (title && title[0]) ? title : path);
    snprintf(t->path, sizeof(t->path), "%s", path);
    snprintf(t->context, sizeof(t->context), "%s", (ctx && ctx[0]) ? ctx : "any");
    t->gain = (gain > 0.0f) ? gain : 1.0f;
    t->enabled = true;
}

static void sync_current_track_idx(const char* path) {
    g_current_track_idx = -1;
    if (!path || path[0] == '\0') return;
    for (int i = 0; i < g_track_count; i++) {
        if (strcmp(g_tracks[i].path, path) == 0) {
            g_current_track_idx = i;
            return;
        }
    }
}

static void set_sfx_entry(const char* id, const char* path) {
    if (!id || !id[0] || !path || !path[0]) return;
    for (int i = 0; i < g_sfx_count; i++) {
        if (strcmp(g_sfx[i].id, id) == 0) {
            snprintf(g_sfx[i].path, sizeof(g_sfx[i].path), "%s", path);
            return;
        }
    }
    if (g_sfx_count < MAX_SFX_ENTRIES) {
        snprintf(g_sfx[g_sfx_count].id, sizeof(g_sfx[g_sfx_count].id), "%s", id);
        snprintf(g_sfx[g_sfx_count].path, sizeof(g_sfx[g_sfx_count].path), "%s", path);
        g_sfx[g_sfx_count].last_played_ms = 0;
        g_sfx_count++;
    }
}

void load_audio_data(void) {
    snprintf(gAudio.hq_track, sizeof(gAudio.hq_track), "data/audio/hq_factorium.flac");
    snprintf(gAudio.explore_base, sizeof(gAudio.explore_base), "data/audio/explore_base.flac");
    snprintf(gAudio.combat_layer, sizeof(gAudio.combat_layer), "data/audio/combat_layer.flac");
    snprintf(gAudio.combat_boss, sizeof(gAudio.combat_boss), "data/audio/combat_boss.flac");
    gAudio.hq_silence_sec = 5.0f;
    gAudio.fade_sec = 1.2f;
    g_track_count = 0;
    g_sfx_count = 0;
    g_current_track_idx = -1;
    g_manual_override = false;

    for (int f = 0; f < path_audio_count; f++) {
        char* buffer = read_file_to_buffer(path_audio[f]);
        if (!buffer) continue;

        cJSON* json = cJSON_Parse(buffer);
        free(buffer);
        if (!json) continue;

        cJSON* n;
        if ((n = cJSON_GetObjectItemCaseSensitive(json, "hq_track")) && cJSON_IsString(n))
            snprintf(gAudio.hq_track, sizeof(gAudio.hq_track), "%s", n->valuestring);
        if ((n = cJSON_GetObjectItemCaseSensitive(json, "explore_base")) && cJSON_IsString(n))
            snprintf(gAudio.explore_base, sizeof(gAudio.explore_base), "%s", n->valuestring);
        if ((n = cJSON_GetObjectItemCaseSensitive(json, "combat_layer")) && cJSON_IsString(n))
            snprintf(gAudio.combat_layer, sizeof(gAudio.combat_layer), "%s", n->valuestring);
        if ((n = cJSON_GetObjectItemCaseSensitive(json, "combat_boss")) && cJSON_IsString(n))
            snprintf(gAudio.combat_boss, sizeof(gAudio.combat_boss), "%s", n->valuestring);
        if ((n = cJSON_GetObjectItemCaseSensitive(json, "hq_silence_sec")) && cJSON_IsNumber(n)) gAudio.hq_silence_sec = (float)n->valuedouble;
        if ((n = cJSON_GetObjectItemCaseSensitive(json, "fade_sec")) && cJSON_IsNumber(n)) gAudio.fade_sec = (float)n->valuedouble;

        cJSON* sfx_obj = cJSON_GetObjectItemCaseSensitive(json, "sfx");
        if (sfx_obj && cJSON_IsObject(sfx_obj)) {
            cJSON* s = NULL;
            cJSON_ArrayForEach(s, sfx_obj) {
                if (s->string && cJSON_IsString(s) && s->valuestring) {
                    set_sfx_entry(s->string, s->valuestring);
                }
            }
        }

        cJSON* pl = cJSON_GetObjectItemCaseSensitive(json, "playlist");
        if (pl && cJSON_IsArray(pl)) {
            cJSON* item;
            cJSON_ArrayForEach(item, pl) {
                if (!cJSON_IsObject(item)) continue;
                cJSON* tf = cJSON_GetObjectItemCaseSensitive(item, "file");
                if (!tf || !cJSON_IsString(tf)) continue;
                cJSON* tt = cJSON_GetObjectItemCaseSensitive(item, "title");
                cJSON* tc = cJSON_GetObjectItemCaseSensitive(item, "context");
                cJSON* tg = cJSON_GetObjectItemCaseSensitive(item, "gain");
                float gain = (tg && cJSON_IsNumber(tg)) ? (float)tg->valuedouble : 1.0f;
                add_track_unique((tt && cJSON_IsString(tt)) ? tt->valuestring : tf->valuestring, tf->valuestring,
                                 (tc && cJSON_IsString(tc)) ? tc->valuestring : "any", gain);
            }
        }
        cJSON_Delete(json);
    }

    add_track_unique("Factorium Ambience", gAudio.hq_track, "hq", 1.0f);
    add_track_unique("Void Drift", gAudio.explore_base, "explore", 1.0f);
    add_track_unique("Panopticon Siege", gAudio.combat_boss, "boss", 1.0f);

    for (int i = 0; i < 2; i++) {
        if (g_bgm_used[i]) {
            ma_sound_uninit(&g_bgm[i]);
            g_bgm_used[i] = false;
        }
    }
    if (g_layer_loaded) {
        ma_sound_uninit(&g_bgm_layer);
        g_layer_loaded = false;
    }
    g_base_fade = 1.0f;
    g_prev_fade = 0.0f;
    g_layer_attempted = false;
    g_layer_vol = 0.0f;
    g_hq_silence_timer = 0.0f;
    g_cur_base[0] = '\0';
    g_active_ctx[0] = '\0';
}

void set_term_audio_mute(bool muted) {
    if (g_audio_ready) {
        ma_engine_set_volume(&g_audio, muted ? 0.0f : 1.0f);
    }
}

void audio_apply_volume(void) {
    if (!g_audio_ready) return;
    float vol = gRules.bgm_volume / 128.0f;
    int prev = 1 - g_bgm_cur;
    if (g_bgm_used[g_bgm_cur]) ma_sound_set_volume(&g_bgm[g_bgm_cur], vol * g_base_gain * g_base_fade);
    if (g_bgm_used[prev]) ma_sound_set_volume(&g_bgm[prev], vol * g_prev_gain * g_prev_fade);
    if (g_layer_loaded) {
        if (g_layer_vol > vol) g_layer_vol = vol;
        ma_sound_set_volume(&g_bgm_layer, g_layer_vol);
    }
}

void init_term_audio(void) {
    if (ma_engine_init(NULL, &g_audio) == MA_SUCCESS) {
        g_audio_ready = true;
        FILE* ef = fopen("errors.log", "a");
        if (ef) {
            ma_device* dev = ma_engine_get_device(&g_audio);
            const char* bname = (dev && dev->pContext) ? ma_get_backend_name(dev->pContext->backend) : "unknown";
            fprintf(ef, "[AUDIO] Backend initialized: %s\n", bname);
            fclose(ef);
        }
    }
}

static void load_base_track(const char* path, bool loop, float vol) {
    (void)vol;
    if (!g_audio_ready || !path || path[0] == '\0') return;
    if (strcmp(g_cur_base, path) == 0) {
        if (g_bgm_used[g_bgm_cur] && (!ma_sound_is_playing(&g_bgm[g_bgm_cur]) || ma_sound_at_end(&g_bgm[g_bgm_cur]))) {
            ma_sound_seek_to_pcm_frame(&g_bgm[g_bgm_cur], 0);
            ma_sound_start(&g_bgm[g_bgm_cur]);
        }
        return;
    }

    int next = 1 - g_bgm_cur;
    if (g_bgm_used[next]) {
        ma_sound_uninit(&g_bgm[next]);
        g_bgm_used[next] = false;
    }

    ma_result res = ma_sound_init_from_file(&g_audio, path, MA_SOUND_FLAG_DECODE, NULL, NULL, &g_bgm[next]);
    if (res == MA_SUCCESS) {
        snprintf(g_cur_base, sizeof(g_cur_base), "%s", path);
        sync_current_track_idx(path);
        float next_gain = (g_current_track_idx >= 0) ? g_tracks[g_current_track_idx].gain : 1.0f;
        g_prev_fade = g_base_fade;
        g_prev_gain = g_base_gain;
        g_bgm_cur = next;
        g_bgm_used[g_bgm_cur] = true;
        g_base_gain = next_gain;
        g_base_fade = (gAudio.fade_sec > 0.05f) ? 0.0f : 1.0f;
        ma_sound_set_looping(&g_bgm[g_bgm_cur], loop ? MA_TRUE : MA_FALSE);
        ma_sound_set_volume(&g_bgm[g_bgm_cur], (gRules.bgm_volume / 128.0f) * g_base_gain * g_base_fade);
        ma_result sres = ma_sound_start(&g_bgm[g_bgm_cur]);
        ma_uint64 len_frames = 0;
        ma_sound_get_length_in_pcm_frames(&g_bgm[g_bgm_cur], &len_frames);
        FILE* ef = fopen("errors.log", "a");
        if (ef) {
            fprintf(ef, "[AUDIO] Started '%s' (start=%d, frames=%llu, vol=%.2f)\n", path, (int)sres, (unsigned long long)len_frames,
                    (gRules.bgm_volume / 128.0f) * g_base_gain);
            fclose(ef);
        }
    } else {
        for (int i = 0; i < g_track_count; i++) {
            if (strcmp(g_tracks[i].path, path) == 0) g_tracks[i].enabled = false;
        }
        FILE* ef = fopen("errors.log", "a");
        if (ef) {
            fprintf(ef, "[AUDIO] Failed to load '%s' (miniaudio err %d)\n", path, (int)res);
            fclose(ef);
        }
    }
}

static int pick_context_track(const char* ctx) {
    int matches[MAX_PLAYLIST_TRACKS];
    int count = 0;
    for (int i = 0; i < g_track_count; i++) {
        if (!g_tracks[i].enabled) continue;
        if (strcmp(g_tracks[i].context, ctx) == 0 || strcmp(g_tracks[i].context, "any") == 0) {
            matches[count++] = i;
        }
    }
    if (count == 0) {
        for (int i = 0; i < g_track_count; i++) {
            if (g_tracks[i].enabled) matches[count++] = i;
        }
    }
    if (count == 0) return -1;
    if (count == 1) return matches[0];

    int pick = matches[rand() % count];
    if (pick == g_current_track_idx) {
        pick = matches[(rand() % (count - 1) + 1) % count];
        if (pick == g_current_track_idx) pick = matches[0] == g_current_track_idx ? matches[1] : matches[0];
    }
    return pick;
}

static const char* find_active_boss_track(void) {
    if (!e_bp_boss_track) return NULL;
    for (int i = 0; i < gRules.combat_slots; i++) {
        int eid = enemy_party[i];
        if (eid <= 0 || eid >= MAX_ENTITIES || c_crew_health[eid] <= 0) continue;
        int bp = c_crew_faction[eid];
        if (bp > 0 && bp < MAX_ENEMIES && e_bp_boss_track[bp][0] != '\0') {
            FILE* fp = fopen(e_bp_boss_track[bp], "rb");
            if (fp) {
                fclose(fp);
                return e_bp_boss_track[bp];
            }
        }
    }
    return NULL;
}

static bool has_context_track(const char* ctx) {
    for (int i = 0; i < g_track_count; i++) {
        if (g_tracks[i].enabled && strcmp(g_tracks[i].context, ctx) == 0) return true;
    }
    return false;
}

void update_term_audio(float dt, bool in_exped, bool in_combat, bool is_boss) {
    if (!g_audio_ready) return;
    float max_vol = gRules.bgm_volume / 128.0f;
    float fade_step = (gAudio.fade_sec > 0.05f) ? (dt / gAudio.fade_sec) : 1.0f;

    int prev = 1 - g_bgm_cur;
    if (g_bgm_used[g_bgm_cur]) {
        g_base_fade = (g_base_fade + fade_step > 1.0f) ? 1.0f : (g_base_fade + fade_step);
        ma_sound_set_volume(&g_bgm[g_bgm_cur], max_vol * g_base_gain * g_base_fade);
    }
    if (g_bgm_used[prev]) {
        g_prev_fade -= fade_step;
        if (g_prev_fade <= 0.0f) {
            ma_sound_uninit(&g_bgm[prev]);
            g_bgm_used[prev] = false;
            g_prev_fade = 0.0f;
        } else {
            ma_sound_set_volume(&g_bgm[prev], max_vol * g_prev_gain * g_prev_fade);
        }
    }

    if (g_manual_override) {
        if (g_bgm_used[g_bgm_cur] && (!ma_sound_is_playing(&g_bgm[g_bgm_cur]) || ma_sound_at_end(&g_bgm[g_bgm_cur]))) {
            audio_next_track();
        }
        return;
    }

    const char* custom_boss = in_combat ? find_active_boss_track() : NULL;
    if (custom_boss) {
        snprintf(g_active_ctx, sizeof(g_active_ctx), "custom_boss");
        g_hq_silence_timer = 0.0f;
        if (g_layer_loaded) {
            ma_sound_uninit(&g_bgm_layer);
            g_layer_loaded = false;
            g_layer_attempted = false;
            g_layer_vol = 0.0f;
        }
        load_base_track(custom_boss, true, max_vol);
        return;
    }

    const char* desired_ctx = "explore";
    if (!in_exped) {
        desired_ctx = "hq";
    } else if (in_combat && is_boss) {
        desired_ctx = "boss";
    } else if (in_combat && has_context_track("combat")) {
        desired_ctx = "combat";
    }

    bool ctx_changed = (strcmp(g_active_ctx, desired_ctx) != 0);
    bool track_ended = (!g_bgm_used[g_bgm_cur] || !ma_sound_is_playing(&g_bgm[g_bgm_cur]) || ma_sound_at_end(&g_bgm[g_bgm_cur]));

    if (ctx_changed) {
        snprintf(g_active_ctx, sizeof(g_active_ctx), "%s", desired_ctx);
        g_hq_silence_timer = 0.0f;
        int next_idx = pick_context_track(desired_ctx);
        if (next_idx >= 0) {
            load_base_track(g_tracks[next_idx].path, false, max_vol);
        }
    } else if (track_ended) {
        if (strcmp(desired_ctx, "hq") == 0 && gAudio.hq_silence_sec > 0.0f) {
            g_hq_silence_timer += dt;
            if (g_hq_silence_timer >= gAudio.hq_silence_sec) {
                g_hq_silence_timer = 0.0f;
                int next_idx = pick_context_track(desired_ctx);
                if (next_idx >= 0) load_base_track(g_tracks[next_idx].path, false, max_vol);
            }
        } else {
            int next_idx = pick_context_track(desired_ctx);
            if (next_idx >= 0) load_base_track(g_tracks[next_idx].path, false, max_vol);
        }
    }

    if (in_exped && strcmp(desired_ctx, "explore") == 0) {
        if (!g_layer_loaded && !g_layer_attempted) {
            g_layer_attempted = true;
            if (ma_sound_init_from_file(&g_audio, gAudio.combat_layer, MA_SOUND_FLAG_STREAM, NULL, NULL, &g_bgm_layer) == MA_SUCCESS) {
                ma_sound_set_looping(&g_bgm_layer, MA_TRUE);
                ma_sound_set_volume(&g_bgm_layer, 0.0f);
                ma_sound_start(&g_bgm_layer);
                g_layer_loaded = true;
            }
        }
        float target = in_combat ? max_vol : ((squad_momentum < 40) ? max_vol * ((40 - squad_momentum) / 40.0f) * 0.6f : 0.0f);
        float speed = 0.8f * dt;
        if (g_layer_vol < target)
            g_layer_vol = (g_layer_vol + speed > target) ? target : g_layer_vol + speed;
        else if (g_layer_vol > target)
            g_layer_vol = (g_layer_vol - speed < target) ? target : g_layer_vol - speed;

        if (g_layer_loaded) ma_sound_set_volume(&g_bgm_layer, g_layer_vol);
    } else if (g_layer_loaded) {
        ma_sound_uninit(&g_bgm_layer);
        g_layer_loaded = false;
        g_layer_attempted = false;
        g_layer_vol = 0.0f;
    }
}

int audio_get_track_count(void) { return g_track_count; }

const AudioTrack* audio_get_track(int idx) {
    if (idx < 0 || idx >= g_track_count) return NULL;
    return &g_tracks[idx];
}

void audio_play_track(int idx) {
    if (!g_audio_ready || idx < 0 || idx >= g_track_count) return;
    g_tracks[idx].enabled = true;
    g_manual_override = true;
    if (g_layer_loaded) {
        ma_sound_uninit(&g_bgm_layer);
        g_layer_loaded = false;
        g_layer_attempted = false;
        g_layer_vol = 0.0f;
    }
    for (int i = 0; i < 2; i++) {
        if (g_bgm_used[i]) {
            ma_sound_uninit(&g_bgm[i]);
            g_bgm_used[i] = false;
        }
    }
    g_prev_fade = 0.0f;
    g_cur_base[0] = '\0';
    load_base_track(g_tracks[idx].path, false, gRules.bgm_volume / 128.0f);
    if (g_bgm_used[g_bgm_cur]) {
        g_base_fade = 1.0f;
        audio_apply_volume();
    }
    g_current_track_idx = idx;
}

void audio_next_track(void) {
    if (g_track_count <= 0) return;
    int start = (g_current_track_idx >= 0) ? g_current_track_idx : -1;
    for (int step = 1; step <= g_track_count; step++) {
        int cand = (start + step) % g_track_count;
        if (g_tracks[cand].enabled) {
            audio_play_track(cand);
            return;
        }
    }
    if (g_bgm_used[g_bgm_cur]) {
        ma_sound_uninit(&g_bgm[g_bgm_cur]);
        g_bgm_used[g_bgm_cur] = false;
    }
    g_cur_base[0] = '\0';
    g_current_track_idx = -1;
}

void audio_toggle_track(int idx) {
    if (idx < 0 || idx >= g_track_count) return;
    g_tracks[idx].enabled = !g_tracks[idx].enabled;
    if (!g_tracks[idx].enabled && idx == g_current_track_idx) {
        if (g_manual_override) {
            audio_next_track();
        } else {
            if (g_bgm_used[g_bgm_cur]) {
                ma_sound_uninit(&g_bgm[g_bgm_cur]);
                g_bgm_used[g_bgm_cur] = false;
            }
            g_cur_base[0] = '\0';
            g_current_track_idx = -1;
            g_active_ctx[0] = '\0';
        }
    }
}

const char* audio_get_now_playing(void) {
    if (g_current_track_idx >= 0 && g_current_track_idx < g_track_count) {
        return g_tracks[g_current_track_idx].title;
    }
    return (g_cur_base[0] != '\0') ? g_cur_base : "Silence";
}

#define SFX_POOL_SIZE 8
static ma_sound g_sfx_pool[SFX_POOL_SIZE];
static bool g_sfx_pool_used[SFX_POOL_SIZE] = {false};
static int g_sfx_pool_cursor = 0;

void audio_play_sfx(const char* event_id) {
    if (!g_audio_ready || !event_id || event_id[0] == '\0') return;
    int entry_idx = -1;
    for (int i = 0; i < g_sfx_count; i++) {
        if (strcmp(g_sfx[i].id, event_id) == 0) {
            entry_idx = i;
            break;
        }
    }
    if (entry_idx < 0) return;
    unsigned long long now = sfx_now_ms();
    if (g_sfx[entry_idx].last_played_ms != 0 && (now - g_sfx[entry_idx].last_played_ms) < 60ULL) return;
    g_sfx[entry_idx].last_played_ms = now;
    const char* path = g_sfx[entry_idx].path;

    int slot = g_sfx_pool_cursor;
    g_sfx_pool_cursor = (g_sfx_pool_cursor + 1) % SFX_POOL_SIZE;

    if (g_sfx_pool_used[slot]) {
        ma_sound_uninit(&g_sfx_pool[slot]);
        g_sfx_pool_used[slot] = false;
    }
    if (ma_sound_init_from_file(&g_audio, path, MA_SOUND_FLAG_DECODE, NULL, NULL, &g_sfx_pool[slot]) == MA_SUCCESS) {
        float pitch = 0.95f + ((float)(rand() % 101) / 1000.0f);
        ma_sound_set_pitch(&g_sfx_pool[slot], pitch);
        ma_sound_start(&g_sfx_pool[slot]);
        g_sfx_pool_used[slot] = true;
    }
}

void shutdown_term_audio(void) {
    for (int i = 0; i < SFX_POOL_SIZE; i++) {
        if (g_sfx_pool_used[i]) {
            ma_sound_uninit(&g_sfx_pool[i]);
            g_sfx_pool_used[i] = false;
        }
    }
    if (g_layer_loaded) {
        ma_sound_uninit(&g_bgm_layer);
        g_layer_loaded = false;
    }
    for (int i = 0; i < 2; i++) {
        if (g_bgm_used[i]) {
            ma_sound_uninit(&g_bgm[i]);
            g_bgm_used[i] = false;
        }
    }
    if (g_audio_ready) {
        ma_engine_uninit(&g_audio);
        g_audio_ready = false;
    }
}