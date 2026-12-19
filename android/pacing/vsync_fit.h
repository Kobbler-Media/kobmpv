/*****************************************************************************
 * vsync_fit.h: fit the vsync timeline from sparse Choreographer samples
 *****************************************************************************
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2.1 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifndef VLC_ANDROID_VSYNC_FIT_H
#define VLC_ANDROID_VSYNC_FIT_H

#include <stdint.h>

#define ANDROID_VSYNC_FIT_SAMPLES 16

struct android_vsync_sample
{
    int64_t index;
    int64_t time;
};

struct android_vsync_fit
{
    struct android_vsync_sample samples[ANDROID_VSYNC_FIT_SAMPLES];
    unsigned count;
    unsigned newest;
};

void android_vsync_fit_Init(struct android_vsync_fit *);

/* Folds in a vsync time and the spacing of the frame timelines it came with,
 * both in nanoseconds, and gives back a vsync and period from the timeline
 * fitted through the samples so far. */
void android_vsync_fit_Sample(struct android_vsync_fit *, int64_t time,
                              int64_t timeline_period,
                              int64_t *vsync, int64_t *period);

#endif
