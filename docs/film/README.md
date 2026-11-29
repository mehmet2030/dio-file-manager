# The film

The 54-second film at the top of the main README (`docs/media/film.mp4`), made with HyperFrames from `index.html` and the scenes in `compositions/`.

Before a render, copy `SegUIVar.ttf`, `CascadiaMono.ttf` and `consola.ttf` from `C:\Windows\Fonts\` into `assets\fonts\`. They are Microsoft's fonts and are not in this repository.

Then, in this folder:

    python build_audio.py
    npx --yes hyperframes@0.9.104 render --fps 30 --output out\film.mp4

The WebP in `docs/media/film.webp` is that MP4 at 24 frames per second, 1280 px wide (`ffmpeg -i film.mp4 -an -vf "fps=24,scale=1280:-2:flags=lanczos" -vcodec libwebp_anim -compression_level 4 -quality 78 -loop 0 film.webp`).
