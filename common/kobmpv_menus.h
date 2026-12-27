#pragma once

#include <stdbool.h>

struct stream;

// Whether calling the top menu of the disc in a bd:// stream would be carried out now.
bool kobmpv_top_menu(struct stream *s);

// Whether that is news since the last time this was asked. For one thread.
bool kobmpv_top_menu_changed(struct stream *s);
