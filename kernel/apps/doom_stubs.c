#include <stddef.h>

#include "doomtype.h"
#include "d_ticcmd.h"
#include "i_endoom.h"
#include "i_joystick.h"
#include "i_sound.h"
#include "s_sound.h"

int sfxVolume = 8;
int musicVolume = 8;
int snd_channels = 8;
int snd_sfxdevice = 0;
int snd_musicdevice = 0;
int snd_samplerate = 11025;
int snd_cachesize = 0;
int snd_maxslicetime_ms = 28;
char *snd_musiccmd = (char *)0;

void I_Endoom(byte *data) { (void)data; }
void I_InitJoystick(void) { }
void I_ShutdownJoystick(void) { }
void I_UpdateJoystick(void) { }
void I_BindJoystickVariables(void) { }

void I_InitSound(boolean use_sfx_prefix) { (void)use_sfx_prefix; }
void I_ShutdownSound(void) { }
int I_GetSfxLumpNum(sfxinfo_t *sfxinfo) { (void)sfxinfo; return 0; }
void I_UpdateSound(void) { }
void I_UpdateSoundParams(int channel, int vol, int sep) { (void)channel; (void)vol; (void)sep; }
int I_StartSound(sfxinfo_t *sfxinfo, int channel, int vol, int sep)
{ (void)sfxinfo; (void)channel; (void)vol; (void)sep; return 0; }
void I_StopSound(int channel) { (void)channel; }
boolean I_SoundIsPlaying(int channel) { (void)channel; return false; }
void I_PrecacheSounds(sfxinfo_t *sounds, int num_sounds) { (void)sounds; (void)num_sounds; }
void I_InitMusic(void) { }
void I_ShutdownMusic(void) { }
void I_SetMusicVolume(int volume) { (void)volume; }
void I_PauseSong(void) { }
void I_ResumeSong(void) { }
void *I_RegisterSong(void *data, int len) { (void)data; (void)len; return NULL; }
void I_UnRegisterSong(void *handle) { (void)handle; }
void I_PlaySong(void *handle, boolean looping) { (void)handle; (void)looping; }
void I_StopSong(void) { }
boolean I_MusicIsPlaying(void) { return false; }
void I_BindSoundVariables(void) { }

void S_Init(int sfxVolume, int musicVolume) { (void)sfxVolume; (void)musicVolume; }
void S_Shutdown(void) { }
void S_Start(void) { }
void S_StartSound(void *origin, int sound_id) { (void)origin; (void)sound_id; }
void S_StopSound(mobj_t *origin) { (void)origin; }
void S_StartMusic(int music_id) { (void)music_id; }
void S_ChangeMusic(int music_id, int looping) { (void)music_id; (void)looping; }
boolean S_MusicPlaying(void) { return false; }
void S_StopMusic(void) { }
void S_PauseSound(void) { }
void S_ResumeSound(void) { }
void S_UpdateSounds(mobj_t *listener) { (void)listener; }
void S_SetMusicVolume(int volume) { (void)volume; }
void S_SetSfxVolume(int volume) { (void)volume; }

