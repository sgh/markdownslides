# markdownslides

An animated slideshow written in C++23. Write slides in Markdown (with a few extras), start
the server, and let your audience connect with the viewer:

```sh
mdslides-server talk.md            # serve the deck on port 2323
mdslides-view your-host            # OpenGL viewer: 3D stage, real fonts, crisp graphics
mdslides-server --local talk.md    # or both on this machine, to preview or present
```

Every viewer gets an independent session with page transitions, content animations,
colours, emoji and live reload when the slide file changes.

## Architecture

The **server** (`mdslides-server`) does all the work: it parses the deck, lays out every
slide, runs transitions and animations, and directs the 3D stage. It speaks **MDS1**, a compact
binary protocol, to its viewers. It lays slides out like presentation software: proportional
fonts measured with FreeType, at the viewer's pixel size. Each slide becomes a zlib-compressed
*display list*: text runs with exact glyph positions, and rounded rectangles for code panels,
tables, boxes, bullets, rules and the progress bar. The font files go to the viewer once, so it
draws exactly what was measured. Each slide is a *layer* with a pose in 3D space. Camera and
layer motions are sent as keyframed tracks that the viewer animates itself, so a 3D flight costs
a few hundred bytes and not a video stream. Images go across as bitmaps (SVG is rasterised at the
displayed size). Scene shapes go across as their geometry plus a pose for each frame.

The **viewer** (`mdslides-view`) is thin and contains no deck logic. It renders each layer
in two passes:
1. **Content:** rectangles as signed distance fields, glyphs from a FreeType atlas, and
   pictures, drawn over transparency.
2. **Composite:** a fragment shader draws the animated background, then the content with the
   slide's shader effects. These effects read the content texture and its mipmaps, so they
   can make the text glow, cast shadows, shimmer, ripple, glitch, or refract the background.

The layers are then drawn as textured quads in a perspective scene. Flat transitions (wipes,
dissolve, iris, matrix…) run as shaders that blend the two slides' textures.

## Building

Requires CMake ≥ 3.28, Ninja, a C++23 compiler (GCC 14+ / Clang 18+), zlib, FreeType and
Fontconfig. Linux/POSIX. The viewer also needs GLFW 3, OpenGL 3.3 with SPIR-V shaders
(`GL_ARB_gl_spirv`, which every OpenGL 4.6 driver has) and, to build, `glslangValidator` or `glslc`
(the `glslang` or `shaderc` package). SVG support needs librsvg
(`librsvg-2.0`); it is optional and detected through pkg-config. Configure with
`-DMDSLIDES_VIEWER=OFF` to build only the server, for example on a headless machine.
Optimised builds use link-time optimisation where the compiler supports it; `-DMDSLIDES_LTO=OFF`
turns it off (debug builds never use it).

```sh
cmake --preset release          # or: cmake --preset debug  (ASan + UBSan)
cmake --build --preset release
ctest --preset release
```

The binaries end up in `build/release/` (`mdslides-server` and `mdslides-view`).

## Running

```sh
mdslides-server examples/demo.md                # serve on 0.0.0.0:2323
mdslides-server -p 4000 -b :: talk.md           # IPv6, port 4000
mdslides-server --local talk.md                 # preview: server + viewer on this machine
mdslides-server --local talk.md -- --fullscreen # ...with options for the viewer
mdslides-server --check talk.md                 # list slides + warnings
mdslides-server talks/2026/                     # every .md/.slides file in the directory, as one deck
mdslides-server --text talk.md                  # text, tables and colours only
mdslides-server --still talk.md                 # serve with no motion at all
mdslides-server --export out talk.md                      # every slide as out/slide-NN.png, 1920x1200
mdslides-server --export out talk.md -- --size 1920x1080  # ... at another size
```

| Option | Meaning |
|---|---|
| `-p, --port` | port for viewers (default 2323) |
| `-b, --bind` | bind address (default `0.0.0.0`) |
| `-m, --max-clients` | simultaneous viewers (default 64) |
| `-s, --shared` | every viewer shows the same slide and build step: a key on any of them moves them all, and a viewer that joins later starts where the others are (default: each viewer goes its own way). Pausing, the overview and effect keys stay per viewer |
| `-l, --local` | serve on 127.0.0.1 only (a free port) and open `mdslides-view` on it; closing the viewer stops the server. Arguments after `--` go to the viewer |
| `-c, --check` | validate the deck (exit code 2 if there are warnings) |
| `--text` | text, tables and colours only: slides render as usual and still (as with `--still`), without pictures, frame animations, scenes, background effects or shader effects (effect sections and pulses included); the theme's colours stay. Every slide is shown whole: → and ← move slide by slide, like PgDn and PgUp. Works with `--local` and `--export` |
| `--still` | no motion: slides cut without transitions or text animations; backgrounds, effects, pulses, scenes, frame animations, marquees and auto-steps stand still; a crawl's content is shown flat |
| `--export DIR` | save every slide, fully built and still, as `DIR/slide-01.png` …: starts the server with `--still` and the viewer locally, which draws off screen (no window appears), saves each slide and exits: a second or two for 30 slides. The images are 1920x1200; viewer options after `--` change that, e.g. `-- --size 1920x1080` (any size, also larger than the screen; text at 100 %) |

### The viewer

```sh
mdslides-view                          # localhost 2323
mdslides-view talk.example.org --fullscreen --font-size 22
```

| Option | Meaning |
|---|---|
| `--font-size N` | text zoom, 18 = 100 % (default 18). Slides scale with the window; this makes all text larger or smaller on top of that |
| `--size WxH` | window size |
| `-F, --fullscreen` | start full screen |
| `--keys`, `--keys-delay S`, `--then KEYS`, `--resize WxH`, `--screenshot FILE`, `--after S` | scripted testing: send keys and/or resize the window (after S seconds; `--then` sends more keys S seconds later), save a PPM screenshot, exit |
| `--stats` | print frames per second and frame times each second, with a breakdown of slow frames (turns vsync off) |
| `--timing` | at vsync, print a line for every frame that is not smooth: drawn unevenly, or (on Wayland, from the compositor's presentation feedback) shown a refresh late or dropped; and a summary every 5 seconds |

Viewer keys, in addition to the ones below: `o` / `Tab` toggles the 3D overview of the whole
deck (→ and ← select the next and previous slide, ↑ and ↓ the one above or below on screen, its number and
title show at the bottom, `Enter` flies to it and `Esc` back; unless every slide has a
`position:`, the slides fly into a grid for it, and back afterwards), `Ctrl +` / `Ctrl -` /
`Ctrl 0` zoom the text, and `F11` or `Alt+Enter` toggles full screen. In full screen the mouse cursor hides
after a second without movement, and comes back when the mouse moves.

### Keys

| Key | Action |
|---|---|
| `→` `Space` `n` `l` `j` `Enter` | finish what is still coming into view (a typewriter typing, bars growing), else the next build step, then the next slide |
| `←` `h` `k` `Backspace` | previous build step, then previous slide |
| `p` | pause / play: animations come to rest and hold (repeating ones finish their cycle, the background, marquees, pulse beats and scenes slow to a stop, ripple and glitch fade out, flames die out, fireworks launch no more rockets, confetti and snow stop falling in; see manual.md), slide changes cut, auto-steps wait |
| `PgDn` / `PgUp` | jump to the next / previous slide immediately: no transition or animation, all build steps revealed |
| `g` / `Home`, `G` / `End` | first / last slide |
| digits then `Enter` | go to slide number |
| `r` / `Ctrl-L` | redraw |
| `?` | help overlay |
| `q` / `Ctrl-C` | quit |

## The slide format

[manual.md](manual.md) is the complete reference for writing decks: every setting, transition,
animation, theme, background, effect and property, with its values and ranges.

A deck is a UTF-8 text file. It is close enough to Markdown that decks use the `.md` extension, so
editors highlight them, but any name works. Slides are separated by a line of `---`.

```text
// Optional deck header: key: value lines that set defaults for every slide.
title: My Talk
author: Jane Doe
theme: night
transition: slide-left
---
transition: matrix        <- slide header: key: value lines at the top of a slide
animation: typewriter

# Big Title

Some **bold** and *italic* text with {red}colour{/} and emoji 🚀
---
## Next slide
- bullets
- more bullets
```

Lines starting with `//` are comments (outside code blocks), and so is anything between `<!--`
and `-->`, as in Markdown: inside a line, on lines of its own, or across several lines. A line that
holds only a comment counts as blank (it ends a paragraph). Code blocks and `` `inline code` `` keep
their comments as text, and `<!-- pause -->` alone on a line is a pause.

A plain Markdown file works too: with no deck header, slide headers or `:::` blocks, every `#`
and `##` heading starts a slide, setext (`===`/`---` underlined) headings, indented code and `~~~`
fences are read as in Markdown, and the first `#` heading is the deck title
([examples/plain.md](examples/plain.md)).

### Settings (deck header or slide header)

| Key | Values | Default |
|---|---|---|
| `title` | deck title (footer) / slide title (for `--check`) | |
| `author` | deck header only, shown in the footer | |
| `transition` | `none` `wipe-left` `wipe-right` `wipe-up` `wipe-down` `slide-left` `slide-right` `slide-up` `slide-down` `dissolve` `fade` `blinds` `iris` `matrix` `explode` `melt` `zoom-in` `zoom-out` `random`; 3D: `fly` `zoom` `cube` `flip` `fall` | `none` |
| `pulse` | `PERIOD [AMOUNT]`: the beat of `{pulse}` spans and `::: pulse` sections, in seconds; amount 1 grows them by 6 % | `1.2 1` |
| `transition-time` | seconds | `0.6` |
| `animation` | `none` `typewriter` `lines` `scramble` `rain` `slide-in` `glow`; it starts once the transition has the slide in place (cube and flip: 65 % of the way, fly and zoom 75 %, dissolve and fade 60 %, most others 80 %) | `none` |
| `animation-speed` | multiplier | `1.0` |
| `theme` | `default` `matrix` `amber` `ocean` `paper` `night` `sunset` `mono`, or your own: `themes/NAME.theme` next to the deck or in `~/.config/markdownslides/themes/` (see [manual.md](manual.md#custom-themes); the built-in ones are in `themes/`) | `default` |
| `foreground`, `accent` | colour (see below) or `default` | from theme |
| `background` | a colour, or an animated background: `EFFECT [colour colour colour] [speed=S] [scale=S] [intensity=I]` with EFFECT one of `gradient` `aurora` `plasma` `waves` `stars` `bokeh` `grid` `clouds`. Colours default to the theme's background and heading colours | from theme |
| `effect` | shader effects over the slide's content, any of `glow` `shadow` `shine` `ripple` `glitch` `hologram` `glass` `outline` `text-color [COLOUR]` `fireworks` `flame` `confetti` `snow`, plus `intensity=I` `speed=S` and properties such as `glow.radius=1.5`; `none` turns them off | none |
| `bind` | `LETTER PROPERTY STEP`: a letter that changes an effect property while presenting, e.g. `bind: w glow.radius *1.25`. The lowercase letter raises it by STEP (`+N`, or `*N` with N > 1), the capital lowers it by the same step. Repeat for more letters; in the deck header it applies to every slide | |
| `font`, `code-font` | deck header only: font families (Fontconfig names) for text and for code, tables of figures and ASCII art | `sans-serif`, `monospace` |
| `align` | `block` (centred group, left-aligned text), `center`, `left` | `block` |
| `valign` | `middle`, `top` | `middle` |
| `footer` | `true`/`false` — progress bar and page counter | `true` |
| `build` | `true`/`false` — reveal top-level list items one per key press | `false` |
| `auto-step` | `true` (0.3 s), seconds (0.1–60; `0` is off) or `false`: build steps reveal themselves, each that long after the previous one started to appear (the first once the slide's transition is over); an animation still running then jumps to its end. A key press forward reveals all the rest at once; going back stops it, and the next step forward reveals just one | `true` with `build: true`, else `false` |
| `font-size` | text size on this slide, `2`, `0.75` or `150%` (0.5–4). Content that would overflow is shrunk to fit anyway; the title keeps its size | `1` |
| `layout` | deck header only: how slides are arranged in 3D — `line` `grid` `circle` `helix` `stack` `scatter` | `line` |
| `position` | slide header only: `x, y, z` in slide widths/heights, overrides the layout | |
| `rotation` | slide header only: `x, y, z` in degrees | `0, 0, 0` |

Transitions run when changing slides. A slide's transition is how it arrives; going back from it plays
that same transition in reverse (an iris that opened closes again), so going back retraces going
forward. The exceptions are `explode` and `melt`: going back blows up or melts the slide you are leaving.
Unless the slide itself sets `transition-time`, an explosion takes 2 seconds and a melt 1.6 (a
`transition-time` in the deck header is for the other transitions). 3D camera moves run the other way.

**3D stage.** Every slide has a place in space (from `layout`, or `position`/`rotation`), and
changing slides moves the camera:

| Transition | What happens |
|---|---|
| `none` | the camera cuts to the next slide |
| any flat one | the camera cuts to the next slide, and a shader blends the two slides with the effect (`matrix` is digital rain: falling columns of glyphs uncover the new slide; `explode` cracks the old slide into shards that are blown apart, spinning and fading, over the new one; `melt` slides the old slide down in columns that start one after another, so its edge ripples like running paint; `zoom-in` sends the old slide rushing towards you, blurred, uncovering the new one, and `zoom-out` brings the new one in from larger, settling into place) |
| `fly` | a curved flight with a lift |
| `zoom` | pulls far back, then dives in |
| `cube` | the next slide sits on a cube face and the camera orbits 90° to it |
| `flip` | the next slide is on the back of this one, and the camera orbits 180° |
| `fall` | the old slide tips towards the viewer about its bottom edge and fades |

Animations play once the transition has finished, and again on each build step for the
newly revealed content. Navigation never waits: a key press during a transition cuts
straight to the target slide (no transition or animation), so you can flip through a deck
as fast as you can press keys.

### Shader effects and animated backgrounds

```text
background: aurora                       // theme colours
background: waves #0b1020 #2dd4bf #a855f7 speed=0.6
effect: glow shine                       // several at once
effect: glass intensity=1.2
```

| Effect | What the shader does with the slide's content |
|---|---|
| `glow` | adds a blurred copy back as light, gently breathing |
| `shadow` | soft drop shadow under every glyph and panel |
| `shine` | a highlight sweeps across the content (only the content) every few seconds |
| `ripple` | rings travel out from the centre and bend the content |
| `glitch` | slices jump sideways and the colour channels split |
| `hologram` | scanlines, flicker and a wobble (add `text-color` for the classic cyan) |
| `glass` | the content becomes clear, rounded glass that bends the background behind it and catches the light |
| `outline` | neon tubes: a crisp, even outline around every glyph and shape in its own colour, a softly dimmed fill, flicker |
| `text-color` | recolours the content in one colour (`text-color #ffb000`; cyan if none is given), keeping its light and dark |
| `fireworks` | rockets rise and burst into falling, crackling sparks in bright colours: in the sky, over any background and behind the content |
| `flame` | fire rises from the content, behind it: in an `::: effect flame` section only that section burns (a flaming `::: marquee` inside one; its flames rise in still air and trail behind the moving text) |
| `confetti` | bright paper pieces tumble down in front of everything, swaying and turning as they fall |
| `snow` | snow falls over the slide and settles on top of its text, pictures and chart bars (not on lines, table rules or panels), piling up; when that content goes (stepping back) its snow falls on. At most 1000 flakes, in the air or settled: the oldest fade out to make room. Only for the whole slide, not in `::: effect` sections |

Effects never touch the footer: the progress bar, title and page counter are drawn on top
of the effects, and they stay still while a flat transition blends the slides behind them.

**Properties.** Each background and effect has properties with a default and a range:

| | Properties (default) |
|---|---|
| every background | `speed` (1), `scale` (1), `intensity` (1) |
| one more of its own | `gradient.drift` (1), `aurora.height` (0), `plasma.detail` (1), `waves.height` (1), `stars.density` (1) and `stars.clouds` (1: how fast the nebulae drift, < 0 backwards), `bokeh.size` (1), `grid.horizon` (0), `clouds.detail` (1) |
| `glow` | `strength` (0.6), `radius` (1), `pulse` (1) |
| `shadow` | `strength` (1), `softness` (1), `distance` (0.5), `angle` (63°, clockwise from →) |
| `shine` | `strength` (1), `width` (1), `interval` (1), `tilt` (0.6) |
| `ripple` | `amplitude` (1), `wavelength` (1), `speed` (1), `reach` (1) |
| `glitch` | `amount` (1), `rate` (1), `split` (1), `slices` (26) |
| `hologram` | `scanlines` (1), `flicker` (1), `wobble` (1) |
| `glass` | `refraction` (1), `light` (1), `opacity` (1, how much of the content becomes glass), `tint` (0.12, of the content's own colour) |
| `outline` | `width` (1), `brightness` (1), `fill` (0.55), `flicker` (1) |
| `text-color` | `red` (0.35), `green` (0.9), `blue` (1): the colour, 0…1 each, usually written after the name; `amount` (1: how much of the content's colour it replaces) |
| `fireworks` | `density` (1: five shells at a time), `size` (1) |
| `flame` | `height` (1: about twice the height of body text), `flicker` (1), `heat` (1) |
| `confetti` | `density` (1), `size` (1), `speed` (1: how fast it falls) |
| `snow` | `density` (1), `size` (1), `speed` (1: how fast it falls), `wind` (0: sideways drift, < 0 to the left) |
| `crawl` | `speed` (1, 0…10): how fast a `::: crawl` rises, times its `speed=`; 0 stops it. For key bindings: `bind: s crawl.speed *1.5` |

Some properties also take negative values, where the sign means something:

| property | below zero |
|---|---|
| `background.speed`, `effect: … speed=` | the animation runs backwards |
| `gradient.drift`, `waves.height` | the wobble / the waves are mirrored |
| `glow.strength` | a dark halo instead of light |
| `shadow.strength` | a soft light patch instead of a shadow |
| `shine.strength` | a dark band sweeps across |
| `glitch.split` | the colour fringes swap sides |
| `glass.refraction` | the glass bends the background the other way |
| `outline.brightness` | a dark ink outline instead of neon |

A `*N` key binding passes through zero on these: lowering from 0 continues below it.

Set them in the deck: `effect: glow glow.radius=2`, `background: aurora height=0.1` (or
`aurora.height=0.1`). Or bind letters to change them live:

```text
bind: w glow.radius *1.25          // w: ×1.25, W: ÷1.25
bind: a glow.strength +0.25        // a: +0.25, A: −0.25
bind: v background.speed *1.5      // background.* follows whichever background the slide has
```

Only letters can be bound: lowercase raises, the capital lowers. A bound letter overrides its
built-in meaning (both cases, on that slide only), so avoid the navigation letters
`n l j p h k g G o r q` unless you mean to; `?` lists the slide's keys. Changes last for the
viewer's session (each viewer tunes its own) and stay within the property's range. A `*N`
step never gets stuck at zero: raising from 0 starts at a fifth of the property's default, and
lowering snaps to 0 once the value is tiny. They glide
to the new value instead of jumping, and a changed speed only alters how fast things move from
then on. The new value is shown briefly at the bottom of the screen.
`mdslides-server --help` lists every property.

Effects can also apply to part of a slide: wrap any content (lists, paragraphs, code, tables) in
an `::: effect` section, which takes the same words as `effect:`. Each section gets its own
effects; content outside sections keeps the slide's. Sections nested in one add their effects to
its, and anything inside gets them, a marquee too: `::: effect flame` around a `::: marquee`
makes a flaming marquee.

```
::: effect glow glow.strength=2
- this list glows
:::

::: effect glitch glitch.amount=3
- this one glitches
:::
```

Or change the effects part-way down a slide with an `effect:` line of its own in the body: the
content below it, up to the next such line or the end of the slide, has those effects instead of
the slide's (`effect: none` for none). The line must start in the first column and name valid
effects; otherwise it is ordinary text.

```
| Month | Winner |
|---|---|
| January | Søren |

effect: hologram text-color gold

::: marquee
🏆 the marquee and everything after it shimmer in gold
:::
```

A section's effects see the slide behind it: its shadow falls on it and its glass refracts it.
Key bindings tune the slide's own effects, not a section's.

`examples/effects.md` shows every effect and background: on each slide `a`/`A` and `b`/`B`
tune two of the effect's properties, and `v`/`V` the background's speed. Content animations
(`typewriter`, `lines`, `scramble`, `rain`, `slide-in`, `glow`) move individual glyphs.

### Blocks

| Syntax | Result |
|---|---|
| `# Title` | title: the largest heading, with an accent bar under it |
| `## Heading`, `### Sub` | headings |
| `- item`, `* item`, `+ item` | bullets; indent by 2 spaces to nest |
| `1. item` | numbered list |
| `> text` | quote (`>` on its own starts a new paragraph) |
| ```` ```lang ```` … ```` ``` ```` | code block with light syntax highlighting |
| `\| a \| b \|` rows | table; a `\|---\|---\|` row after the first marks it as a header |
| `***`, `___` or `===` | horizontal rule |
| `. . .` or `<pause>` | build step: what follows appears on the next key press |
| line ending in `\` | hard line break |
| `![caption](path.png)` | image (see below) |
| `::: scene` … `:::` | animated vector drawing (see below) |
| `::: barchart` … `:::` | bar chart with a value scale and legend (see below) |
| `::: pulse` … `:::` | ordinary blocks inside (text, lists, quotes, code) pulse together as one section |
| `::: effect NAME…` … `:::` | the content inside gets shader effects of its own (see Shader effects) |
| `::: crawl` … `:::` | an opening crawl: ordinary content (headings, paragraphs, lists, tables, code) rises from the bottom edge into the distance on a tilted plane (see below) |

Fenced `:::` blocks:

```text
::: art color=cyan            preformatted ASCII art, centred as a unit
  /\_/\
 ( o.o )
:::

::: anim fps=6 loop=true      frame animation; frames separated by ~~~
 (>'-')>
~~~
 <('-'<)
:::

::: marquee speed=14 color=gold     speed in characters per second (default 8)
Text that scrolls across the full width of the screen
:::

::: vfill 2                   empty space sharing the slide's spare height by weight (one
                              line, no closing :::): vfill after the content puts it at the
                              top, before it at the bottom

::: box Optional title        a framed callout; blank lines separate paragraphs
Some text inside a box.
:::

::: crawl speed=0.8 tilt=60 color=gold loop=false
# Episode One                 any content: laid out as usual, then put on the plane
It is a period of slides...

| table | too |
:::
```

The crawl runs in the viewer at full frame rate. It starts when its slide comes into view and
starts over when you come back to it. `speed` is in lines per second (default 0.8), `tilt` is how far
the text plane leans back (10 to 80 degrees, default 60). Far text fades out; with `loop=true` the
crawl then starts again. `color` sets the colour of its text (headings keep theirs).

What is inside is laid out by the usual layout, in a column of its own: headings, paragraphs,
lists, tables, code, inline markup with its pills and highlights. The viewer then carries every
glyph and shape of it onto the plane, corner by corner. Pictures are left out. It takes no room
among the slide's other blocks, so it is usually alone on its slide, over a dark or `stars`
background. With `--still` the content is shown flat, like any other.

### Images

```text
![Optional caption](images/diagram.png)
![](photo.jpg){width=60%}
![Logo](logo.svg){height=12}
```

PNG, JPEG, GIF (first frame), BMP and SVG files are supported. Images are drawn at full
resolution with mipmapped filtering. SVG is rasterised by the server (librsvg) at exactly the
size it is shown at, and again when the window is resized, so it stays sharp at any size. A
vector image is enlarged to fill the space it is given. Paths are relative to the deck file.

- **Size:** by default an image fits the content width and the height left over by the rest
  of the slide, and a bitmap is never enlarged beyond its own size. `{width=…}` and
  `{height=…}` take characters / lines of body text (`40`) or a percentage of the content area
  (`60%`); with either one set, the image is scaled up or down to that size, keeping its
  aspect ratio.
- **Transparency** shows the slide behind the image.
- **Captions** are shown in small italics under the image.
- A missing or unreadable file shows a placeholder and a warning (see `--check`).
- Image files are watched for live reload too.

### Animated scenes

A `::: scene` block is a small vector drawing whose shapes can move continuously:
conveyor belts, wheels, gears, swinging arms, bouncing balls. Shapes are drawn in order
(later ones on top), scaled to fit the slide and anti-aliased. The viewer draws them as true
vector shapes at screen resolution (4×4 supersampled per pixel), and moves them itself on every
frame, at the display's refresh rate: the server sends each shape and how it moves once.
Positions, sizes and speeds are in the scene's own units (`size=WxH`), not screen pixels: the
drawing scales with the slide, whatever the window's resolution.

```text
::: scene size=200x70
belt   x1=30 y1=44 x2=170 y2=44 r=12 thickness=3 speed=25 color=#5f5f5f marks=#bcbcbc
wheel  x=30  y=44 r=10 spokes=6 speed=25 color=silver hub=orange
wheel  x=170 y=44 r=10 spokes=6 speed=25 color=silver hub=orange
box    x=40  y=21 w=16 h=11 color=orange move=25,0 wrap=24,176
circle x=20  y=56 r=8 color=red bounce=36 period=1
:::
```

**Header:** `size=WxH` is the drawing's coordinate space (default 160x60), `background=`
fills it (default: transparent, showing the slide), and `width=`/`height=` size it on screen
like images. By
default a scene fills the width and the height left over by the rest of the slide. `width=full`
spans the whole slide, past its margins, edge to edge: shapes moving across it (`move=` with
`wrap=`) enter and leave at the screen's edges.

One shape per line; `//` or `#` lines are comments. Colours accept the same names and
`#rrggbb` / `#N` values as inline text; without `color=` shapes use the theme's text colour.

| Shape | Parameters |
|---|---|
| `rect` / `box` | `x y w h` (top-left, size), `thickness=` for an outline |
| `circle` | `x y r` (centre, radius), `thickness=` for a ring |
| `wheel` | `x y r`, `spokes=5`, `rim=` thickness, `hub=` colour |
| `gear` | `x y r`, `teeth=12`, `hole=` colour (default: see-through) |
| `belt` | `x1 y1 x2 y2` pulley centres, `r` pulley radius, `thickness=2`, `speed=` px/s, `marks=` colour, `spacing=8`, `mark=3` |
| `line` | `x1 y1 x2 y2`, `thickness=1` |
| `poly` | `points=x,y;x,y;x,y` |
| `text` | `x y text="LABEL" scale=1` (block font: letters, digits, punctuation) |
| `image` | `src=file.png x y`, `w=`/`h=` (the other follows the aspect ratio) |

**Motion** (any shape, combine freely). Rotation is clockwise for positive values.

| Parameter | Effect |
|---|---|
| `rotate=` / `spin=` deg/s, `rpm=` | continuous rotation about the shape's centre or `pivot=x,y` |
| `speed=` (wheel, gear) | rim speed in px/s: matches a belt with the same `speed=` |
| `angle=` | fixed starting rotation in degrees |
| `swing=a,b` | rocks between two angles (pendulum, excavator arm) |
| `move=vx,vy` | constant velocity in px/s; wraps around the scene, or only within `wrap=from,to` (clipped there, so boxes slide on and off a belt) |
| `to=x,y` | travels to a point and back; `mode=bounce` (default), `loop` or `once` |
| `path=x,y;x,y;…` | like `to=` but along a route (the shape's anchor follows the points) |
| `ease=` | for `to`/`path`: `smooth` (default), `linear`, `in`, `out`, `back`, `elastic`, `bounce` |
| `bounce=` height | jumps once per period, with squash and stretch (`squash=0.25`, `0` to disable) |
| `pulse=` | grows and shrinks by that fraction (`0.2` = ±20 %) |
| `orbit=` radius | circles around its position |
| `wave=` amplitude | bobs up and down |
| `shake=` amplitude | random jitter |
| `fade=` | opacity pulses between that value (`0`–`0.9`) and fully visible |
| `hue=` deg/s | cycles through the colour wheel |
| `period=` | seconds per cycle for swing, to/path, bounce, pulse, orbit, wave and fade (default 2) |
| `phase=` | seconds added to the shape's clock, to stagger identical motions |
| `delay=` | seconds to wait after the slide appears before moving |
| `grow=up\|down\|left\|right\|out` | grows once from nothing to full size, from that edge (or `pivot=x,y`), over `grow-time=0.4` s with `ease=` (default `out`), once the slide's transition has it in place (as text animations); full size in still decks |

See a moment of an animation as a still with `--still` (scenes hold their start).

### Bar charts

```text
::: barchart
series Product A color=#f5b301
series Product B color=#2dd4bf
Jan 65 16
Feb 97 27
:::
```

A bar per line: a label (block font, quoted if it has spaces), then values, stacked bottom first;
`color=` colours a whole bar. `{flame}Sep{/} 88 96` sets a bar on fire (any content effect; around
one value, `Aug 42 {flame}169{/}`, just that part). Optional `series NAME color=C` lines name and colour the stacked
parts and give a legend below the chart. The value scale (axis, gridlines, numbers) is worked out
from the tallest bar. Header: `max=`, `step=`, `grid=COLOR|off`, `labels=COLOR`, `legend=off`,
`size=WxH` (default 250x90), and `background=`/`width=`/`height=` as for scenes. The bars grow up
from the axis, one after another, once the slide is in: `grow=SECONDS` (default 0.4) or `grow=off`,
`stagger=SECONDS` (default 0.025) between bars.

### Inline formatting

| Syntax | Result |
|---|---|
| `**bold**`, `*italic*`, `_italic_`, `~~strike~~`, `` `code` `` | Markdown style |
| `[text](url)`, `<https://...>` | link: the text (or the address) underlined, without the URL |
| `{red}text{/}` | colour; tags nest and `{/}` closes the most recent one |
| `{#208}text{/}` | 256-colour palette index |
| `{#ff8800}text{/}` | 24-bit truecolour |
| `{b}` `{i}` `{u}` `{dim}` `{rev}` | attributes |
| `{rainbow}text{/}` | per-character rainbow |
| `{pulse}text{/}` | the text beats: swells a little and brightens, again and again |
| `{count}2 133{/}` | the numbers in it count up from 0 as they appear, keeping their grouping, decimals and width |
| `{flame}text{/}` | the text burns; any content effect works the same way (`{glow}`, `{glitch}`, …), on top of the effects around it |
| `\*` | escape a formatting character |

Named colours: `black red green yellow blue magenta cyan white gray orange pink purple lime teal brown gold silver`.

### Emoji and other scripts

Characters the deck's fonts lack (emoji, CJK, symbols) are drawn with fallback fonts that
Fontconfig finds, in colour for colour emoji fonts; the server sends those font files to the
viewer too. Variation selectors, zero-width joiners and skin-tone modifiers are dropped, so
ZWJ sequences display as their individual emoji.

### Including files

`include: PATH` at the start of a line, like a setting, takes in another file, relative to the
including one. On a slide of its own (alone between `---` lines) the file's slides go there,
starting from the including deck's settings (a plain Markdown file is still a slide per
heading); inside a slide, its text goes in place of the line. A directory stands for its `.md`,
`.markdown` and `.slides` files in name order, and can only be included on a slide of its own.
Includes nest; a file that includes itself is reported and left out.

The server's deck can be a directory as well (`mdslides-server talks/2026/`): its files make one
deck, and the first one's deck header counts for them all.

### Live reload

The server checks the deck file, the files it includes, and the images it uses, once a second. When it changes, the file is re-parsed and
every connected viewer sees the new version immediately, on the same slide. Parse warnings
are logged to stderr; a file that cannot be read leaves the previous version in place.

A reload is seamless: the screen never goes blank, and only what changed is
sent. After editing one slide, that slide's display list (typically about a kilobyte) is all
that crosses the network; fonts, images and unchanged slides stay as they are. A visible slide
that changed crossfades to its new version over 0.3 s. Resizing the window or zooming the text
takes the same path.

## Source layout

Three directories: `common/` is what the server and the viewer share (the viewer sees nothing
else of the server), `server/` is `mdslides-server`, and `viewer/` is `mdslides-view`.

| File | Purpose |
|---|---|
| `common/protocol.*` | the MDS1 wire format |
| `common/keys.hpp`, `common/effect_slots.hpp` | key codes, and where each background and effect property travels (the slots the shaders read) |
| `common/cells.*` | colours, styled characters (themes and code highlighting describe text with them) and UTF-8 |
| `common/pause.hpp` | how animations come to rest when paused (the `p` key), shared by server and viewer |
| `common/stage_math.hpp` | vectors, quaternions, poses and motion tracks for the 3D stage |
| `server/deck.*` | parser for the slide format and inline markup |
| `server/slide_style.*` | a slide's styles from its theme and settings, its background, code highlighting and table rows |
| `server/theme.*`, `themes/*.theme` | colour themes: the built-in theme files (compiled in) and finding and reading custom ones |
| `server/font.*` | 5-row pixel font for scene `text` shapes |
| `server/effects.*` | names and kinds of transitions and content animations |
| `server/presenter.*` | per-viewer state machine: navigation, timing, pause, overlays |
| `server/gpu_session.*` | one viewer's session: fonts, display lists, stage tracks, transitions, bitmaps and graphics over MDS1 |
| `server/rich.*` | slide layout: real fonts in pixels, vector panels, glyph animations |
| `server/effect_params.*` | properties of backgrounds and effects: names, defaults, ranges, key bindings |
| `server/fonts.*` | Fontconfig/FreeType font set: faces, fallbacks for emoji/CJK, metrics |
| `server/stage.*` | 3D layouts, camera framing, 3D transitions |
| `server/server.*` | TCP accept loop, one `std::jthread` per viewer |
| `server/deck_source.*` | shared deck with hot reload |
| `server/scene.*` | animated vector scenes: parsing and motion |
| `server/image.*` | image decoding (`third_party/stb/stb_image.h`, librsvg for SVG) |
| `viewer/main.cpp` | window, input, message handling |
| `viewer/connection.*` | TCP client with a reader thread |
| `viewer/text.*` | fonts received from the server, and the glyph atlas |
| `viewer/renderer.*` | what to draw: display lists, pictures and scene shapes, layer images, 3D quads, sky, overlay; through `gpu.hpp` only |
| `viewer/gpu.hpp` | the graphics backend interface: textures, render targets and one call per kind of pass, each with a plain struct of parameters |
| `viewer/shader_blocks.hpp` | the shaders' uniform blocks as C++ structs (std140), for every backend |
| `viewer/gl/gl_device.*` | the OpenGL backend: its window hints, programs, buffers, textures and pass state |
| `viewer/shaders/*.vert`, `*.frag` | display lists, pictures, scene shapes, sky, overlay; the vertex shaders |
| `viewer/shaders/compose/` | a slide's picture: `backgrounds/*.glsl` (one per background) under the content with `effects/*.glsl` (one per effect), in the order `main.glsl` applies them |
| `viewer/shaders/quad/` | a slide on its quad: `transitions/*.glsl`, one per flat transition (3D transitions are camera moves, in `server/stage.*`) |
| `tests/` | `protocol_test` (wire format, pause math) and `render_dump` (a slide's laid-out text, for the deck tests in `CMakeLists.txt`) |

The shaders are GLSL 4.50 with explicit bindings: each pass's parameters are one std140 uniform
block (binding 0; rectangles also use binding 1), textures are bound from 2 on. When the viewer is
built, the files under `compose/` and `quad/` are joined into two fragment shaders (each file defines
functions that `main.glsl` calls), everything is compiled to SPIR-V and CMake embeds it
(`generated/shader_data.cpp`). Another graphics API (Vulkan, Direct3D) would be one more `GpuDevice`
beside `viewer/gl/` using the same shaders and blocks (compiled for Vulkan, or translated to HLSL
with SPIRV-Cross), and a line in `viewer/main.cpp` choosing it; the renderer stays as it is. A new
background or effect also needs its name in `server/deck.cpp`, its properties in
`server/effect_params.cpp` and its number in `backdrop.glsl` or `compose/main.glsl`; a new transition its name in `server/effects.*`,
its number in `common/protocol.hpp` and `server/gpu_session.cpp`, and a line in `quad/main.glsl`.

`examples/stage3d.md` shows the 3D stage, and `examples/graphics.md` shows type
styles, font sizes, SVG, scenes and bitmaps.
