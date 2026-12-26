#pragma once

#include <stdbool.h>

// Makes bd://[title|menu|mpls/N]/http(s)://… open a Blu-ray image over HTTP range requests.
// Call once per process, before the first such load. tls_ca_file may be NULL.
void kobmpv_bd_install(const char *tls_ca_file);

// While a disc's menus run, mpv reads nothing ahead, so an image does.
void kobmpv_bd_menus(bool run);
