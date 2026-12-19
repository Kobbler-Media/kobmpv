/*****************************************************************************
 * pacing.h: smooth and vsync-align Android video release times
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

#ifndef VLC_ANDROID_PACING_H
#define VLC_ANDROID_PACING_H

#include <stdbool.h>
#include <stdint.h>

#define ANDROID_PACING_SYNC_FRAMES 15

struct android_frame_matcher
{
    int64_t first_pts;
    int64_t first_duration;
    int64_t last_pts;
    int64_t count;
    int64_t matching_count;
    int64_t matching_sum;
    bool outliers[ANDROID_PACING_SYNC_FRAMES];
    unsigned outlier_count;
};

struct android_pacing
{
    struct android_frame_matcher matchers[2];
    struct android_frame_matcher *current, *candidate;
    bool candidate_active;
    int64_t last_pts;

    bool anchored;
    int64_t anchor_pts;
    int64_t anchor_smooth;

    bool clock_locked;
    int64_t clock_average;
    int64_t clock_offset;

    int64_t cached_pts;
    int64_t cached_date;
    int64_t cached_offset;
    int64_t cached_release;
};

void android_pacing_Init(struct android_pacing *);

/* All times in nanoseconds on CLOCK_MONOTONIC, except pts which is the
 * picture timestamp in nanoseconds. vsync_period <= 0 disables snapping. */
int64_t android_pacing_Adjust(struct android_pacing *, int64_t pts,
                              int64_t date, int64_t vsync_time,
                              int64_t vsync_period);

#endif
