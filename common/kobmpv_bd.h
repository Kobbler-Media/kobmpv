#pragma once

// Makes bd://[title|mpls/N]/http(s)://… open a Blu-ray image over HTTP range requests.
// A "#playlist=N" suffix on the device makes BDMV/PLAYLIST list only that playlist, so
// libbluray reads one rather than every playlist on the disc; the suffix isn't sent.
// Call once per process, before the first such load. tls_ca_file may be NULL.
void kobmpv_bd_install(const char *tls_ca_file);
