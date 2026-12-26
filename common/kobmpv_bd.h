#pragma once

// Makes bd://[title|menu|mpls/N]/http(s)://… open a Blu-ray image over HTTP range requests.
// Call once per process, before the first such load. tls_ca_file may be NULL.
void kobmpv_bd_install(const char *tls_ca_file);
