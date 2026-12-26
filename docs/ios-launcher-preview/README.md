# iOS launcher preview

Open `index.html` for the throne silhouette or `index.html#storm` for the storm
composition. Both use the title from the game menu. The controls change only
the current page. Resource checks, memory and build details are sample values.

The PNGs are local only. To reproduce the preview from a CUSA01740 copy, run
the following in this directory. Set `GAME` to the game directory and `CAPTURE`
to a 1680 × 720 main menu capture with the first item selected, lightning on
the left and no controls or HUD. The reference capture is `gaia-observe-02.png`
from the Hor+ title ABI run. The CSS uses the title strip at the top of that
frame. For the throne composition, FFmpeg reads two stills from the opening
sequence in keyframe order.

```sh
cp "${CAPTURE:?}" menu.png
ffmpeg -v error -skip_frame nokey -i "${GAME:?}/EXEC/CINEMATICS/OPENINGCREDITS.BSF" \
  -vf 'select=eq(n\,37)' -frames:v 1 throne.png \
  -vf 'select=eq(n\,41)' -frames:v 1 temples.png
```

Keep captures and screenshots out of Git.
