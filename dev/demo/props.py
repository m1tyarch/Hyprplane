#!/usr/bin/env python3
"""Painted windows for recording the hyprplane demo.

Columns of the plane are places, rows are times of day, so a sideways swipe
changes the place and a vertical one changes the time: the two axes read
without a caption.

    props.py <place> <time>               open one window (GTK 4)
    props.py --png <dir> [width height]   render every scene to PNG, no GTK
    props.py --icons <dir>                render every scene as an app icon

Each scene has its own app id, so the overview can show the scene itself as
the window's icon (stage.sh writes the .desktop files that point there).
"""

import math
import random
import sys

import cairo

PLACES = ("hills", "sea", "peaks")
TIMES = ("day", "night")
APP_ID = "io.github.m1tyarch.hyprplane.demo"


def rgb(hex_colour):
    h = hex_colour.lstrip("#")
    return tuple(int(h[i:i + 2], 16) / 255 for i in (0, 2, 4))


PALETTE = {
    "day": {
        "sky": ("#8fc7ea", "#f3ead8"),
        "hills": ("#9cc58f", "#6fa36b", "#4a7f52", "#2f5e3d"),
        "sea": ("#4f9cc4", "#1f5f86"),
        "peaks": ("#8a9bb0", "#62758d", "#455a73"),
        "snow": "#f6f8fb",
        "light": "#fff6dc",
    },
    "night": {
        "sky": ("#0c1530", "#2b3a6b"),
        "hills": ("#2c4a5a", "#21394a", "#172a39", "#0e1c28"),
        "sea": ("#1d3557", "#0b1a2e"),
        "peaks": ("#3a4a6a", "#2a3754", "#1c263d"),
        "snow": "#b9c6e0",
        "light": "#f4f1e4",
    },
}


def fill_gradient(cr, w, y0, y1, top, bottom):
    g = cairo.LinearGradient(0, y0, 0, y1)
    g.add_color_stop_rgb(0, *rgb(top))
    g.add_color_stop_rgb(1, *rgb(bottom))
    cr.set_source(g)
    cr.rectangle(0, y0, w, y1 - y0)
    cr.fill()


def sun(cr, x, y, r, colour):
    glow = cairo.RadialGradient(x, y, r * 0.8, x, y, r * 3.2)
    glow.add_color_stop_rgba(0, *rgb(colour), 0.55)
    glow.add_color_stop_rgba(1, *rgb(colour), 0)
    cr.set_source(glow)
    cr.arc(x, y, r * 3.2, 0, 2 * math.pi)
    cr.fill()
    cr.set_source_rgb(*rgb(colour))
    cr.arc(x, y, r, 0, 2 * math.pi)
    cr.fill()


def moon(cr, x, y, r, colour):
    glow = cairo.RadialGradient(x, y, r * 0.8, x, y, r * 3.2)
    glow.add_color_stop_rgba(0, *rgb(colour), 0.3)
    glow.add_color_stop_rgba(1, *rgb(colour), 0)
    cr.set_source(glow)
    cr.arc(x, y, r * 3.2, 0, 2 * math.pi)
    cr.fill()
    # Crescent: the disc minus an offset disc, so the sky shows through the bite.
    cr.save()
    cr.arc(x, y, r, 0, 2 * math.pi)
    cr.clip()
    cr.new_path()
    cr.arc(x, y, r, 0, 2 * math.pi)
    cr.new_sub_path()
    cr.arc(x + r * 0.45, y - r * 0.3, r * 0.92, 0, 2 * math.pi)
    cr.set_fill_rule(cairo.FILL_RULE_EVEN_ODD)
    cr.set_source_rgb(*rgb(colour))
    cr.fill()
    cr.restore()


def stars(cr, w, horizon, seed, keep_clear):
    rnd = random.Random(seed)
    cx, cy, clear = keep_clear
    for _ in range(int(w * horizon / 9000)):
        x, y = rnd.uniform(0, w), rnd.uniform(0, horizon * 0.9)
        if math.hypot(x - cx, y - cy) < clear:
            continue
        cr.set_source_rgba(1, 1, 1, rnd.uniform(0.35, 0.9))
        cr.arc(x, y, rnd.uniform(0.8, 1.9), 0, 2 * math.pi)
        cr.fill()


def ridge(cr, w, h, base, amp, waves, phase, colour):
    cr.move_to(0, h)
    steps = 120
    for i in range(steps + 1):
        x = w * i / steps
        t = i / steps * waves * 2 * math.pi + phase
        cr.line_to(x, base + amp * (math.sin(t) * 0.7 + math.sin(t * 2.3 + 1.1) * 0.3))
    cr.line_to(w, h)
    cr.close_path()
    cr.set_source_rgb(*rgb(colour))
    cr.fill()


def hills(cr, w, h, p):
    for i, colour in enumerate(p["hills"]):
        ridge(cr, w, h, h * (0.56 + 0.11 * i), h * (0.05 - 0.008 * i),
              1.2 + 0.45 * i, i * 1.7, colour)


def sea(cr, w, h, p, light_x):
    horizon = h * 0.62
    fill_gradient(cr, w, horizon, h, *p["sea"])
    # The light's path on the water: short strokes that widen toward us.
    rnd = random.Random(7)
    cr.set_line_cap(cairo.LINE_CAP_ROUND)
    for i in range(26):
        y = horizon + (h - horizon) * (i + 0.5) / 26
        depth = (y - horizon) / (h - horizon)
        half = w * (0.01 + 0.06 * depth) * rnd.uniform(0.5, 1.2)
        x = light_x + rnd.uniform(-1, 1) * w * 0.02 * (1 + depth)
        cr.set_source_rgba(*rgb(p["light"]), 0.55 * (1 - depth * 0.6))
        cr.set_line_width(1.5 + 3 * depth)
        cr.move_to(x - half, y)
        cr.line_to(x + half, y)
        cr.stroke()


def peaks(cr, w, h, p):
    layers = (
        ((0.0, 0.70), (0.22, 0.30), (0.38, 0.55), (0.58, 0.24), (0.80, 0.50), (1.0, 0.36)),
        ((0.0, 0.62), (0.12, 0.48), (0.30, 0.70), (0.50, 0.46), (0.72, 0.72), (0.90, 0.52), (1.0, 0.60)),
        ((0.0, 0.80), (0.25, 0.68), (0.55, 0.86), (0.80, 0.70), (1.0, 0.82)),
    )
    for i, (points, colour) in enumerate(zip(layers, p["peaks"])):
        cr.move_to(0, h)
        for fx, fy in points:
            cr.line_to(fx * w, fy * h)
        cr.line_to(w, h)
        cr.close_path()
        cr.set_source_rgb(*rgb(colour))
        if i == 0:
            path = cr.copy_path()
            cr.fill()
            # Snow caps on the far range, one per summit, with a ragged edge.
            cr.save()
            cr.append_path(path)
            cr.clip()
            cr.set_source_rgb(*rgb(p["snow"]))
            pts = [(fx * w, fy * h) for fx, fy in points]
            for k in range(1, len(pts) - 1):
                (lx, ly), (px, py), (rx, ry) = pts[k - 1], pts[k], pts[k + 1]
                if py >= min(ly, ry):
                    continue
                d = h * 0.08
                left = (px + (lx - px) * d / (ly - py), py + d)
                right = (px + (rx - px) * d / (ry - py), py + d)
                span = right[0] - left[0]
                cr.move_to(px, py)
                cr.line_to(*right)
                cr.line_to(left[0] + span * 0.7, py + d * 1.35)
                cr.line_to(left[0] + span * 0.5, py + d * 0.95)
                cr.line_to(left[0] + span * 0.3, py + d * 1.4)
                cr.line_to(*left)
                cr.close_path()
                cr.fill()
            cr.restore()
        else:
            cr.fill()


def paint(cr, w, h, place, time):
    p = PALETTE[time]
    fill_gradient(cr, w, 0, h, *p["sky"])
    light_x = w * {"hills": 0.72, "sea": 0.5, "peaks": 0.3}[place]
    light_y = h * {"hills": 0.26, "sea": 0.42, "peaks": 0.2}[place]
    r = min(w, h) * 0.055
    if time == "night":
        # Stars first: the moon's bite must cut through them too.
        stars(cr, w, h * 0.65, PLACES.index(place), (light_x, light_y, r * 2.2))
        moon(cr, light_x, light_y, r, p["light"])
    else:
        sun(cr, light_x, light_y, r, p["light"])
    {"hills": lambda: hills(cr, w, h, p),
     "sea": lambda: sea(cr, w, h, p, light_x),
     "peaks": lambda: peaks(cr, w, h, p)}[place]()


def title(place, time):
    return f"{place.capitalize()} · {time.capitalize()}"


def app_id(place, time):
    return f"{APP_ID}.{place}_{time}"


def render_icons(directory, size=256):
    # A rounded square like an app icon, the scene inside it.
    radius = size * 0.22
    for place in PLACES:
        for time in TIMES:
            surface = cairo.ImageSurface(cairo.FORMAT_ARGB32, size, size)
            cr = cairo.Context(surface)
            cr.new_sub_path()
            for cx, cy, start in ((size - radius, radius, -0.5), (size - radius, size - radius, 0),
                                  (radius, size - radius, 0.5), (radius, radius, 1)):
                cr.arc(cx, cy, radius, start * math.pi, (start + 0.5) * math.pi)
            cr.close_path()
            cr.clip()
            paint(cr, size, size, place, time)
            surface.write_to_png(f"{directory}/{place}-{time}.png")


def render_png(directory, w=1600, h=1000):
    for place in PLACES:
        for time in TIMES:
            surface = cairo.ImageSurface(cairo.FORMAT_ARGB32, w, h)
            paint(cairo.Context(surface), w, h, place, time)
            surface.write_to_png(f"{directory}/{place}-{time}.png")


def open_window(place, time):
    import gi
    gi.require_version("Gtk", "4.0")
    from gi.repository import Gio, Gtk

    def activate(app):
        win = Gtk.ApplicationWindow(application=app, title=title(place, time))
        win.set_decorated(False)
        area = Gtk.DrawingArea()
        area.set_draw_func(lambda _a, cr, w, h: paint(cr, w, h, place, time))
        win.set_child(area)
        win.present()

    app = Gtk.Application(application_id=app_id(place, time), flags=Gio.ApplicationFlags.NON_UNIQUE)
    app.connect("activate", activate)
    app.run([])


if __name__ == "__main__":
    args = sys.argv[1:]
    if args[:1] == ["--png"] and len(args) in (2, 4):
        render_png(args[1], *map(int, args[2:]))
    elif args[:1] == ["--icons"] and len(args) == 2:
        render_icons(args[1])
    elif len(args) == 2 and args[0] in PLACES and args[1] in TIMES:
        open_window(*args)
    else:
        sys.exit(__doc__)
