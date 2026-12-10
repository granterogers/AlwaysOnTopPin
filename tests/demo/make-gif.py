"""Turns a record-demo.ps1 capture into the README GIF.

    python3 tests/demo/make-gif.py <frames-dir> <frames.csv> <out.gif> [--width 1000] [--fps 20] [--scale 1.25]

Draws the mouse pointer (BitBlt never captures it) and a ripple on each click from the CSV,
resamples to a constant frame rate, crossfades the end into the start so the loop is seamless,
and encodes with an ffmpeg-generated palette. Needs Pillow and ffmpeg.
"""
import argparse, csv, math, os, shutil, subprocess, tempfile
from PIL import Image, ImageDraw, ImageFilter

ap = argparse.ArgumentParser()
ap.add_argument('frames'); ap.add_argument('csv'); ap.add_argument('out')
ap.add_argument('--width', type=int, default=1000)
ap.add_argument('--fps', type=int, default=20)
ap.add_argument('--scale', type=float, default=1.25, help='display scale of the capture (cursor size)')
ap.add_argument('--fade', type=float, default=0.6, help='loop crossfade, seconds')
ap.add_argument('--ripple', default='0,120,212')
a = ap.parse_args()

rows = [dict(frame=int(r['frame']), ms=int(r['ms']), x=int(r['cx']), y=int(r['cy']), down=r['down'] == '1')
        for r in csv.DictReader(open(a.csv))]

# Windows' standard arrow pointer, as an outline polygon at 100 %.
ARROW = [(0, 0), (0, 16.5), (3.9, 12.8), (6.6, 19.2), (9.0, 18.2), (6.4, 12.0), (11.8, 12.0)]
SS = 4  # supersampling for a smooth outline


def cursor_sprite(scale):
    s = scale * 1.15 * SS
    pts = [(1.5 * SS + x * s, 1.5 * SS + y * s) for x, y in ARROW]
    w = int(16 * s + 4 * SS); h = int(22 * s + 4 * SS)
    img = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    shadow = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    ImageDraw.Draw(shadow).polygon([(x + 1.2 * SS, y + 1.6 * SS) for x, y in pts], fill=(0, 0, 0, 70))
    shadow = shadow.filter(ImageFilter.GaussianBlur(1.4 * SS))
    img.alpha_composite(shadow)
    d = ImageDraw.Draw(img)
    d.polygon(pts, fill=(0, 0, 0, 255))
    # White body inset by the outline width.
    cx = sum(x for x, _ in pts) / len(pts); cy = sum(y for _, y in pts) / len(pts)
    inner = []
    for x, y in pts:
        dx, dy = x - cx, y - cy; n = math.hypot(dx, dy) or 1
        k = max(0.0, 1 - 1.25 * SS * scale / n)
        inner.append((cx + dx * k, cy + dy * k))
    d.polygon(inner, fill=(255, 255, 255, 255))
    return img.resize((w // SS, h // SS), Image.LANCZOS), (1.5 * SS / SS, 1.5 * SS / SS)


cur, hot = cursor_sprite(a.scale)
rgb = tuple(int(v) for v in a.ripple.split(','))

# Click moments (press edges) in ms.
clicks = [r['ms'] for p, r in zip(rows, rows[1:]) if r['down'] and not p['down']]

src0 = Image.open(os.path.join(a.frames, 'f%05d.png' % rows[0]['frame']))
W, H = src0.size
scale = a.width / W
out_w, out_h = a.width, int(round(H * scale / 2) * 2)


def frame_at(t):
    """Nearest captured frame at or before t, plus the interpolated cursor position."""
    i = 0
    while i + 1 < len(rows) and rows[i + 1]['ms'] <= t:
        i += 1
    r = rows[i]
    if i + 1 < len(rows):
        n = rows[i + 1]; f = (t - r['ms']) / max(1, n['ms'] - r['ms'])
        x = r['x'] + (n['x'] - r['x']) * f; y = r['y'] + (n['y'] - r['y']) * f
    else:
        x, y = r['x'], r['y']
    return r, x, y


def render(t):
    r, x, y = frame_at(t)
    im = Image.open(os.path.join(a.frames, 'f%05d.png' % r['frame'])).convert('RGBA')
    over = Image.new('RGBA', im.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(over)
    for c in clicks:
        dt = t - c
        if 0 <= dt <= 450:
            p = dt / 450
            rad = (10 + 26 * (1 - (1 - p) ** 3)) * a.scale
            alpha = int(150 * (1 - p))
            d.ellipse([x - rad, y - rad, x + rad, y + rad], fill=rgb + (alpha // 3,), outline=rgb + (alpha,), width=max(2, int(2 * a.scale)))
    im.alpha_composite(over)
    press = r['down']
    sprite = cur if not press else cur.resize((int(cur.width * 0.9), int(cur.height * 0.9)), Image.LANCZOS)
    im.alpha_composite(sprite, (int(round(x - hot[0])), int(round(y - hot[1]))))
    return im.convert('RGB').resize((out_w, out_h), Image.LANCZOS)


tmp = tempfile.mkdtemp()
try:
    total = rows[-1]['ms']
    step = 1000 / a.fps
    n = int(total // step)
    fade_n = int(a.fade * a.fps)
    frames = [render(i * step) for i in range(n)]
    # Crossfade the tail into the head; the head frames covered by the fade are dropped.
    if fade_n:
        for k in range(fade_n):
            f = (k + 1) / (fade_n + 1)
            frames[n - fade_n + k] = Image.blend(frames[n - fade_n + k], frames[k], f)
        frames = frames[fade_n:]
    for i, f in enumerate(frames):
        f.save(os.path.join(tmp, 'g%05d.png' % i))
    pal = os.path.join(tmp, 'pal.png')
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-framerate', str(a.fps), '-i', os.path.join(tmp, 'g%05d.png'),
                    '-vf', 'palettegen=max_colors=256:stats_mode=full', pal], check=True)
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-framerate', str(a.fps), '-i', os.path.join(tmp, 'g%05d.png'), '-i', pal,
                    '-lavfi', 'paletteuse=dither=sierra2_4a:diff_mode=rectangle', '-loop', '0', a.out], check=True)
    print(a.out, os.path.getsize(a.out) // 1024, 'KiB', len(frames), 'frames', out_w, 'x', out_h)
finally:
    shutil.rmtree(tmp)
