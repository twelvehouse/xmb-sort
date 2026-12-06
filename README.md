# xmbsort

A VSH plugin that reorders games in the XMB game list.

## Tested on

- PSP go (Ark-5, 6.61)
- with Game Categories Lite

## Controls

Put the cursor on a game in the game list, then press:

| Buttons | Action |
| --- | --- |
| L or R + Up | Move up one |
| L or R + Down | Move down one |
| L + R + Up | Move to top |
| L + R + Down | Move to bottom |

The new order shows after you leave the list and enter it again.

## Install

1. Download `xmbsort.prx` from the latest release.
2. Copy it to `SEPLUGINS` on the memory stick or the PSP go internal storage.
3. Add this line to `SEPLUGINS/PLUGINS.TXT`, after the Game Categories Lite line if you use it:

   ```
   vsh, ef0:/SEPLUGINS/xmbsort.prx, on
   ```

   On a memory stick, use `ms0:/SEPLUGINS/xmbsort.prx`.
