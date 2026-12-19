/*****************************************************************************
 * vsync_fit.c: fit the vsync timeline from sparse Choreographer samples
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

/* The frame timelines are spaced by the nominal period of the rate the app is
 * granted, 16.667ms at 60Hz, while a Pixel 6 Pro panel set to 60Hz runs at
 * 60.3Hz. Extrapolated half a second from a sample, that put the vsyncs 2.6ms
 * off, and each sample's own prediction moves by a few hundred microseconds.
 * Either is enough to move a release that sits near the middle of two vsyncs
 * onto the other one. A line fitted through the last eight seconds of samples
 * has neither error. Over half a minute it fell 2ms behind, as the panel's
 * rate wanders by about one part in ten thousand. */

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <stdlib.h>

#include "vsync_fit.h"

/* Beyond these the samples are not on the timeline being fitted: the rate
 * changed, or the period it started from was never right. */
#define MAX_PERIOD_DEVIATION 50 /* 2% */
#define MAX_PHASE_ERROR .25

void android_vsync_fit_Init(struct android_vsync_fit *f)
{
    f->count = 0;
    f->newest = 0;
}

static const struct android_vsync_sample *Newest(const struct android_vsync_fit *f)
{
    return &f->samples[f->newest];
}

/* Least squares through the samples, relative to the newest, which keeps the
 * sums small enough for doubles over any length of playback. */
static void Fit(const struct android_vsync_fit *f, double *period, double *at_newest)
{
    const struct android_vsync_sample *newest = Newest(f);
    double mean_n = 0., mean_t = 0.;
    for (unsigned i = 0; i < f->count; i++)
    {
        mean_n += f->samples[i].index - newest->index;
        mean_t += f->samples[i].time - newest->time;
    }
    mean_n /= f->count;
    mean_t /= f->count;

    double nn = 0., nt = 0.;
    for (unsigned i = 0; i < f->count; i++)
    {
        double n = f->samples[i].index - newest->index - mean_n;
        double t = f->samples[i].time - newest->time - mean_t;
        nn += n * n;
        nt += n * t;
    }
    *period = nt / nn;
    *at_newest = mean_t - *period * mean_n;
}

static void Add(struct android_vsync_fit *f, int64_t index, int64_t time)
{
    if (f->count > 0)
        f->newest = (f->newest + 1) % ANDROID_VSYNC_FIT_SAMPLES;
    if (f->count < ANDROID_VSYNC_FIT_SAMPLES)
        f->count++;
    f->samples[f->newest].index = index;
    f->samples[f->newest].time = time;
}

void android_vsync_fit_Sample(struct android_vsync_fit *f, int64_t time,
                              int64_t timeline_period,
                              int64_t *vsync, int64_t *period)
{
    *vsync = time;
    *period = timeline_period;
    if (timeline_period <= 0)
    {
        android_vsync_fit_Init(f);
        return;
    }

    if (f->count > 0 && time > Newest(f)->time)
    {
        double fitted = timeline_period, at_newest = 0.;
        if (f->count >= 2)
            Fit(f, &fitted, &at_newest);
        double position = (time - Newest(f)->time - at_newest) / fitted;
        int64_t count = (int64_t)(position + .5);
        double error = position - count;
        if (count > 0 && error > -MAX_PHASE_ERROR && error < MAX_PHASE_ERROR)
        {
            Add(f, Newest(f)->index + count, time);
            Fit(f, &fitted, &at_newest);
            if (llabs((int64_t) fitted - timeline_period) * MAX_PERIOD_DEVIATION
                    < timeline_period)
            {
                *vsync = time + (int64_t) at_newest;
                *period = (int64_t)(fitted + .5);
                return;
            }
        }
    }

    android_vsync_fit_Init(f);
    Add(f, 0, time);
}
