// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
typedef struct G3Audio G3Audio;
G3Audio *g3_audio_open(int channels, int floating, int frames);
void g3_audio_close(G3Audio *audio);
int g3_audio_queued(G3Audio *audio);
int g3_audio_write(G3Audio *audio, const void *samples, int bytes);
