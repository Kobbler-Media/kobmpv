/*****************************************************************************
 * vsync.h: sample the vsync timeline the app's frames are presented on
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

#ifndef VLC_ANDROID_VSYNC_H
#define VLC_ANDROID_VSYNC_H

#include <stdbool.h>
#include <stdint.h>

bool android_vsync_Hold(void);
void android_vsync_Release(void);

/* A vsync time and period, in nanoseconds on CLOCK_MONOTONIC. */
bool android_vsync_Get(int64_t *time, int64_t *period);

#endif
