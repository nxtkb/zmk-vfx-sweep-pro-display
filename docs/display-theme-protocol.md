# Display theme protocol

This module exposes an encrypted GATT service. Its status widgets and built-in
layout use the Sweep layout schema. The custom text and graphic records use
screen coordinates and can be reused by another monochrome display.

## Discovery and compatibility

All characteristic UUIDs use the prefix `08fd4a2e-33ab-4c69-b829-b7b9f44f`.

| Suffix | Purpose |
| --- | --- |
| `7229` | Service |
| `722a` | Profile: version, layout schema, display width and height, preset and widget masks, active preset and widgets |
| `722b` | Legacy title and logo content |
| `722c` | Legacy status snapshot |
| `722d` | Read the current display frame |
| `722e` | Upload a draft, read the rendered preview, and commit it |
| `722f` | Built-in layout: supported widget mask, slot grid, per-widget dimensions, and active positions |
| `7230` | Resolve the built-in positions for a successful preview ticket |
| `7231` | Read decoration capabilities and the active decorations |

A client uses the characteristics the firmware advertises. Screens whose
firmware omits the theme characteristic have no firmware draft preview.
Screens without the decoration characteristic still accept the legacy formats
they support. A client should keep incompatible saved themes available for
their original devices and expose why they cannot be previewed or applied.

On a different resolution, built-in widgets resolve against the target's
advertised grid. Custom objects retain their pixel coordinates and size.
Always validate and preview again on the target before applying. A display
port also needs a matching LVGL screen renderer and accurate built-in widget
bounds. The existing built-in IDs and preset semantics are part of schema 1.
New built-in IDs or placement rules need a separately negotiated layout
schema. The frame format supports 1–512 pixels per axis when the panel driver
and controller RAM support that configuration.

## Records and rendering

Integers wider than one byte are little-endian. A theme begins with the
429-byte legacy content record (version 2). A custom layout appends ten
built-in slot bytes. Zero hides a component. The other slots are numbered
by row from one.

The optional decoration payload follows the 439-byte custom layout record.
It begins with version `1` and a nonzero component count. Each entry contains
type (`0` text or `1` graphic), clockwise quarter-turns, signed 16-bit X and Y,
8-bit rendered width and height, the UTF-8 byte count, optional text, and the
bitmap. Rendered dimensions include rotation. The bitmap packs rows
MSB-first with 1 meaning black and stride `ceil(width / 8)`.

For `7231`, write the page index, then read the response. The header is
version, page, component limit, 16-bit per-bitmap byte limit, 16-bit total
payload size, and 32-bit active revision. Up to 384 payload bytes follow.
Page zero also reports capabilities for a theme with no custom objects.
Reject reads that mix revisions or capabilities. Versions 1 and 2 use the
same payload. Version 2 advertises safe replacement of an active decorated
theme.

Previews use `722e`. The first byte is the command: begin `0` (legacy) or
`5` (version 2 client), append `1`, render `2`, select preview page `3`,
or commit `4`. The firmware checks support, bounds, and overlap, and returns
a result and a ticket tied to the connection and active revision. A decorated
layout result includes separate overlap and out-of-bounds masks for its
custom objects. Only a successful preview can be committed. Commit includes
the ticket and requires Studio unlock. With decorations on the active theme,
legacy writes cannot silently replace it with a layout that has none.

Current and preview frames share row packing and up to 384 bytes per page.
A frame page begins with version 1, page index, 16-bit width and height, and
a 32-bit capture generation or preview ticket. The client can display a frame
after it has all pages with the same identity.

## Storage and limits

The keyboard stores one active record in Zephyr settings under
`nxtkb/display/profile`. Uploading and previewing use RAM. Only applying an
updated theme writes to flash. Theme names and the theme library belong to
the client. On this build, the active payload is at most 2,703 bytes at the
default limit of six and 3,457 bytes at eight, before settings metadata.

`CONFIG_SWEEP_DISPLAY_DECORATION_COUNT` allows 1–8 decorations. The firmware
advertises this limit and its 320-byte per-bitmap budget. Six is a build
default. The current wire format has 8-bit masks for reporting issues, so a
client and firmware need a new format to support more than eight.

Current firmware reads the legacy 3-byte profile and 429/439-byte themes.
When a stored decoration payload no longer fits, it can render the valid
built-in layout without rewriting the stored record. Before downgrading to
firmware that predates decoration storage, keep a copy of the theme in the
client so it can be reapplied after upgrading again.
