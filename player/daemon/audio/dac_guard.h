/* dac_guard.h - no sound from the codec of NW-A55 without a verified table.
 *
 * MUSICOS_FEATURE_DAC_GUARD, only for DEVICE=a55.  This is the only code there
 * that writes the codec's mixer controls and its tables in /proc.  Whatever
 * fails or cannot be read back leaves "output device" at "off".
 *
 *   dac_guard_prepare()   output off, tables written, controls set and read
 *   snd_pcm_open("hw:0,0"), hw_params, prepare: only if dac_guard_armed(); the
 *                         driver may drop "playback mute" here, not "off"
 *   dac_guard_unmute()    everything read again, then output "headphone"
 *   dac_guard_close()     output off, before snd_pcm_close()
 *
 * Another rate or format means close and all of it again.
 *
 * What is read back are variables of the driver, not the hardware.  Never read
 * the tables: a read that stops half way locks the codec, as does a write.
 *
 * Tables are written by a process of their own, so that a codec which never
 * answers does not take the daemon with it.  After DAC_GUARD_TIMEOUT_MS the
 * codec counts as stuck until the player restarts: nothing asks it anything
 * any more.  The mark in /run tells that to a restarted daemon.
 *
 * Threads: every call may come from any thread.  dac_guard_set_volume(), _ok(),
 * _armed(), _cancel(), _reason(), _message() and _codec_enter() do not wait for a table. */
#ifndef PLAYER_AUDIO_DAC_GUARD_H
#define PLAYER_AUDIO_DAC_GUARD_H

#define DAC_GUARD_PCM "hw:0,0"

/* 0, or -1: silent, do not open the PCM. */
int dac_guard_prepare(void);
/* 1 between a good prepare() and unmute(). */
int dac_guard_armed(void);
/* 0, or -1: silent, close the PCM.  Volume 0 keeps the output off. */
int dac_guard_unmute(void);
/* 1 while the open output is verified; the writer stops when it is not. */
int dac_guard_ok(void);
void dac_guard_close(void);

/* Step 0..120 of the table.  Remembered if nothing is open. */
void dac_guard_set_volume(int step);

/* 1 before and 0 after waiting for a thread that may be inside prepare(), which
 * then gives up at once.  Counted, because two may wait at a time.  Use
 * output_thread_join() of internal.h where there is a thread to join.  A table
 * that is on its way stays so: the next prepare() waits for its end. */
void dac_guard_cancel(int on);

/* Around any other question to the codec (jack.c).  0: it would not answer,
 * do not ask and do not call leave(). */
int dac_guard_codec_enter(void);
void dac_guard_codec_leave(void);

/* Why the last output was refused, "" if it was not. */
const char *dac_guard_reason(void);
/* The same for the screen, a token of shared/i18n/str_daemon.h. */
const char *dac_guard_message(void);

#endif /* PLAYER_AUDIO_DAC_GUARD_H */
