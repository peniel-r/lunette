// Plays sounds of an app. A thread of its own opens the device when something is to be heard, decodes music ahead, and
// closes the device after a while of silence, or the PC could not go to sleep.
#ifndef LUNETTE_PLAYER_H
#define LUNETTE_PLAYER_H

#include "audio/mixer.h"
#include "kernel/app.h"

typedef struct Player Player;

// What can be played many times at once. Counted on the main thread
typedef struct {
    App   *app;
    int    users;
    size_t frames;
    float *data; // Decoded. nullptr: `file` is decoded while it plays
    char  *file;
    size_t size;
    double seconds;
} Sound;

// Takes over `data`, two floats for each frame, or `file`. Both are from app_allocate. nullptr without memory, and then
// it frees them
[[nodiscard]] Sound *sound_create(App *app, float *data, size_t frames);
[[nodiscard]] Sound *sound_create_from_file(App *app, char *file, size_t size, double seconds);
void                 sound_release(Sound *sound);

[[nodiscard]] Player *player_start(App *app); // nullptr without memory
void                  player_stop(Player *player);
void                  player_wake(Player *player); // After a change that needs the device
void                  player_set_volume(Player *player, float volume);

// One that plays, or did
typedef struct {
    uint32_t place, turn;
} VoiceId;

// A voice that waits for voice_start, and then player_wake. With a sound, or with a ring of so many frames. nullptr
// with an error
[[nodiscard]] Voice *player_take(Player *player, Sound *sound, bool loops, size_t ring, VoiceId *id, Error *error);
void                 player_give_back(Player *player, VoiceId id); // If it did not start after all
// nullptr if it has ended and its place may be used again
Voice *player_voice(Player *player, VoiceId id);
// As long as it is held, its place stays: for jobs that wait for its events
void player_hold(Player *player, VoiceId id, int change);
// Frees what has ended
void player_sweep(Player *player);

#endif
