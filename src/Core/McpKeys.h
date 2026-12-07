/*
 * Copyright (c) 2026 The GoldenCheetah project
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation; either version 2 of the License, or (at your option)
 * any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc., 51
 * Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 */

#ifndef _GC_McpKeys_h
#define _GC_McpKeys_h

// Keys inside the athlete's config/athlete-private.ini (QSettings path syntax).
// GC_MCP_ENABLED / GC_MCP_TOKEN / GC_MCP_READONLY in Settings.h are these
// keys with the <athlete-private> store prefix. There is no global MCP token.
// readonly defaults to true when the key is missing.
#define MCP_ATHLETE_ENABLED_KEY  "mcp/enabled"
#define MCP_ATHLETE_TOKEN_KEY    "mcp/token"
#define MCP_ATHLETE_READONLY_KEY "mcp/readonly"

#endif
