//
// Copyright(C) 2026 Derek Quenneville
//
// You can redistribute and/or modify this program under the terms of the
// GNU General Public License version 2 as published by the Free Software
// Foundation, or any later version. This program is distributed WITHOUT
// ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
// FITNESS FOR A PARTICULAR PURPOSE.
//
//
// Replacement for the autoconf-generated config.h.
//
// The Loopy build is freestanding: no sockets, no windowing system, no
// filesystem. We deliberately leave HAVE_NETINET_IN_H / HAVE_WINSOCK_H
// undefined so sw.h does not define TCPIP and the multiplayer code drops out.
//

#ifndef __CONFIG_H__
#define __CONFIG_H__

// The Loopy port is versioned independently of upstream SDL Sopwith. Its
// version is the newest v* tag in the git history: tools/version.py writes it
// into lp_version.h (generated, never committed), and the title screen shows
// it without the "v". Tag a release; there is nothing to edit here.
// SOPWITH_BASE_VERSION records which upstream release the src/ tree came from;
// keep it accurate when rebasing, as it is the port's statement of provenance.
#include "lp_version.h"

#define PACKAGE_NAME         "Sopwith"
#define PACKAGE_VERSION      LP_VERSION_NUMBER
#define SOPWITH_BASE_VERSION "2.9.0"

#define PACKAGE_STRING                                                         \
	PACKAGE_NAME " " PACKAGE_VERSION " (Casio Loopy port of SDL Sopwith "  \
	             SOPWITH_BASE_VERSION ")"

// picolibc provides stdbool.h.
#define HAVE_STDBOOL_H 1

// There is no OS to exit to, and no windowed mode to toggle.
#define NO_EXIT       1
#define NO_FULLSCREEN 1

#endif
