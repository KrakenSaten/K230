# Launcher 2.0 - captures

What is built (DS §69), captured from the SDL simulator shell at the panel's
native resolution: 568 x 1232 in portrait, 1232 x 568 in landscape. These
are the shell's own screenshots (`shell.screenshot`), not mock-ups; the
"before" halves are the same shell built from master `39d37076`. Nothing
here was captured on a unit.

| File | What |
| --- | --- |
| `before-after-portrait.png`, `before-after-landscape.png` | the launcher's page with three favorites set, master beside this branch (scaled to fit one image) |
| `home-portrait.png`, `home-landscape.png` | the launcher's page: Vision, PacketShark and DeskBuddy as favorites, `doors` theme |
| `home-empty-portrait.png` | a new device: three empty favorites |
| `apps-portrait.png` | the Apps folder's wall, nine doors |
| `utilities-landscape.png` | Utilities in landscape: seven doors as four and three |
| `picker-landscape.png` | the favorites' picker, scrolled, the key focus on 2048; the header stays |
| `focus-landscape.png` | the key focus on RIFT |
| `night-portrait.png` | Night: pictures and ink dimmed, true black |
| `neon-landscape.png` | Neon: its signs, and a rim in each app family's colour |
| `noart-portrait.png` | no art installed at all: every place a drawn tile |

How they were taken: the shell started with `--rotation <o> --no-lock`, then
driven over its socket - `shell.favorite`, `shell.folder`, `shell.theme`,
`shell.text_size`, `shell.key`, `shell.tap` and `shell.screenshot`
(docs/api/shell.md). The no-art capture sets `POCKETOS_ART_DIR` to an empty
directory.

The complete set - every theme in both orientations, Outdoor, Medium and
Large text, a held tile, every page of the picker, Utilities and Apps in
both orientations, the Games Hub, and the matching captures of master - is
on the `pr-assets/launcher2` branch, linked from the pull request.
