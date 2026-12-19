/*****************************************************************************
 * pacing.c: smooth and vsync-align Android video release times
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

/* The release time VLC computes for a picture carries the jitter of its
 * timestamp: Matroska stores milliseconds, so 23.976fps arrives as 41 and
 * 42ms steps. SurfaceFlinger presents a buffer on the first vsync whose
 * expected present time is past the requested one, and the frame rate it
 * grants the app can space those vsyncs a whole frame apart: a request a
 * fraction of a millisecond late then waits a frame, and the next two
 * pictures share a vsync. As Media3's VideoFrameReleaseHelper does, the
 * timestamps are fitted to the detected frame duration and the release is
 * moved onto the vsync it is closest to, ahead of it by most of a period. */

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <stdlib.h>
#include <string.h>

#include "pacing.h"

#define MAX_MATCHING_DIFFERENCE_NS 1000000
#define VSYNC_OFFSET_PERCENT 80

#define CLOCK_JUMP_NS 4000000
#define CLOCK_AVERAGE_FRAMES 32
#define CLOCK_FOLLOW_FRAMES 64

static void MatcherReset(struct android_frame_matcher *m)
{
    memset(m, 0, sizeof(*m));
}

static bool MatcherSynced(const struct android_frame_matcher *m)
{
    return m->count > ANDROID_PACING_SYNC_FRAMES && m->outlier_count == 0;
}

static bool MatcherLastIsOutlier(const struct android_frame_matcher *m)
{
    return m->count > 0
        && m->outliers[(m->count - 1) % ANDROID_PACING_SYNC_FRAMES];
}

static int64_t MatcherDuration(const struct android_frame_matcher *m)
{
    return m->matching_count > 0 ? m->matching_sum / m->matching_count : 0;
}

static void MatcherNext(struct android_frame_matcher *m, int64_t pts)
{
    if (m->count == 0)
        m->first_pts = pts;
    else if (m->count == 1)
    {
        m->first_duration = pts - m->first_pts;
        m->matching_sum = m->first_duration;
        m->matching_count = 1;
    }
    else
    {
        bool *outlier = &m->outliers[m->count % ANDROID_PACING_SYNC_FRAMES];
        if (llabs(pts - m->last_pts - m->first_duration)
                <= MAX_MATCHING_DIFFERENCE_NS)
        {
            m->matching_count++;
            m->matching_sum += pts - m->last_pts;
            if (*outlier)
            {
                *outlier = false;
                m->outlier_count--;
            }
        }
        else if (!*outlier)
        {
            *outlier = true;
            m->outlier_count++;
        }
    }
    m->count++;
    m->last_pts = pts;
}

static void EstimatorNext(struct android_pacing *p, int64_t pts)
{
    MatcherNext(p->current, pts);
    if (MatcherSynced(p->current))
        p->candidate_active = false;
    else if (p->last_pts != INT64_MIN)
    {
        if (!p->candidate_active || MatcherLastIsOutlier(p->candidate))
        {
            MatcherReset(p->candidate);
            MatcherNext(p->candidate, p->last_pts);
        }
        p->candidate_active = true;
        MatcherNext(p->candidate, pts);
    }
    if (p->candidate_active && MatcherSynced(p->candidate))
    {
        struct android_frame_matcher *previous = p->current;
        p->current = p->candidate;
        p->candidate = previous;
        p->candidate_active = false;
    }
    p->last_pts = pts;
}

static void EstimatorReset(struct android_pacing *p)
{
    MatcherReset(&p->matchers[0]);
    MatcherReset(&p->matchers[1]);
    p->current = &p->matchers[0];
    p->candidate = &p->matchers[1];
    p->candidate_active = false;
    p->last_pts = INT64_MIN;
}

void android_pacing_Init(struct android_pacing *p)
{
    EstimatorReset(p);
    p->anchored = false;
    p->clock_locked = false;
    p->cached_pts = INT64_MIN;
}

static int64_t SmoothPts(struct android_pacing *p, int64_t pts)
{
    if (p->last_pts != INT64_MIN && pts <= p->last_pts)
    {
        /* A seek or a new stream: the frame rate has to be found again. */
        EstimatorReset(p);
        p->anchored = false;
    }
    EstimatorNext(p, pts);

    int64_t duration = MatcherSynced(p->current)
                     ? MatcherDuration(p->current) : 0;
    if (duration <= 0)
    {
        p->anchored = false;
        return pts;
    }

    if (p->anchored)
    {
        /* Counted from the timestamps, so pictures dropped before the
         * display keep their slot. */
        int64_t frames = (pts - p->anchor_pts + duration / 2) / duration;
        int64_t smooth = p->anchor_smooth + frames * duration;
        if (frames > 0 && llabs(smooth - pts) <= duration / 4)
        {
            p->anchor_pts = pts;
            p->anchor_smooth = smooth;
            return smooth;
        }
    }
    p->anchored = true;
    p->anchor_pts = pts;
    p->anchor_smooth = pts;
    return pts;
}

/* The date the clock gives a picture moves by a fraction of a millisecond
 * from one picture to the next, and as the frame and refresh rates beat
 * against each other every release passes the middle of two vsyncs in turn:
 * snapped as they came, those near it went back and forth between the two.
 * The distance from the smoothed timestamps to the date is filtered twice,
 * so it follows the clock's drift without its jitter. A step, as after a
 * seek, a pause or at another rate, is taken at once. */
static int64_t SteadyOffset(struct android_pacing *p, int64_t offset)
{
    if (!p->clock_locked || llabs(offset - p->clock_offset) > CLOCK_JUMP_NS)
    {
        p->clock_locked = true;
        p->clock_average = p->clock_offset = offset;
        return offset;
    }

    p->clock_average += (offset - p->clock_average) / CLOCK_AVERAGE_FRAMES;
    p->clock_offset += (p->clock_average - p->clock_offset) / CLOCK_FOLLOW_FRAMES;
    return p->clock_offset;
}

static int64_t SnapToVsync(int64_t release, int64_t vsync_time, int64_t period)
{
    int64_t from_vsync = release - vsync_time + period / 2;
    int64_t count = from_vsync / period - (from_vsync % period < 0);
    return vsync_time + period * count;
}

int64_t android_pacing_Adjust(struct android_pacing *p, int64_t pts,
                              int64_t date, int64_t vsync_time,
                              int64_t vsync_period)
{
    /* The same picture again, redisplayed while paused or forced out. */
    if (pts == p->cached_pts && date == p->cached_date)
        return p->cached_release;

    int64_t release;
    if (pts != p->cached_pts)
    {
        int64_t smooth = SmoothPts(p, pts);
        release = smooth + SteadyOffset(p, date - smooth);
        p->cached_offset = release - date;
    }
    else
        release = date + p->cached_offset;

    if (vsync_period > 0)
        release = SnapToVsync(release, vsync_time, vsync_period)
                - vsync_period * VSYNC_OFFSET_PERCENT / 100;

    p->cached_pts = pts;
    p->cached_date = date;
    p->cached_release = release;
    return release;
}
