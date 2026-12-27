// The property disc-top-menu, beside mpv's disc-menu-active: whether "discnav menu" would take the disc
// to its top menu now. It joins mpv's table of properties as mpv sorts that, and its changes are told
// where mpv tells those of disc-menu-active.
#include <string.h>

#include "kobmpv_menus.h"
#include "mpv_talloc.h"
#include "options/m_property.h"
#include "player/command.h"

#define PROPERTY "disc-top-menu"

// As in player/core.h, which needs the headers of everything mpv links.
struct stream *disc_nav_get_stream(struct MPContext *mpctx);
void __real_disc_nav_update(struct MPContext *mpctx);

void __real_m_property_list_sort(struct m_property_list *list);

static int top_menu(void *ctx, struct m_property *prop, int action, void *arg) {
    struct stream *s = disc_nav_get_stream(ctx);
    return s ? m_property_bool_ro(action, arg, kobmpv_top_menu(s)) : M_PROPERTY_UNAVAILABLE;
}

void __wrap_m_property_list_sort(struct m_property_list *list) {
    // Freed along with the table it replaces.
    struct m_property *props = talloc_array(list->props, struct m_property, list->num + 1);
    memcpy(props, list->props, list->num * sizeof(*props));
    props[list->num] = (struct m_property){.name = PROPERTY, .call = top_menu};
    *list = (struct m_property_list){props, list->num + 1};
    __real_m_property_list_sort(list);
}

void __wrap_disc_nav_update(struct MPContext *mpctx) {
    __real_disc_nav_update(mpctx);
    struct stream *s = disc_nav_get_stream(mpctx);
    if (s && kobmpv_top_menu_changed(s)) mp_notify_property(mpctx, PROPERTY);
}
