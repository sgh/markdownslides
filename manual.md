# markdownslides: the slide format

Everything needed to write a deck: the file layout, every setting and its values, all
transitions, animations, themes, backgrounds, shader effects and their properties, blocks,
inline formatting, images and animated scenes.

A deck is served by `mdslides-server` and shown by `mdslides-view`; see the
[README](README.md) for running them.

Contents:

1. [A deck file](#1-a-deck-file)
2. [Settings](#2-settings)
3. [Transitions](#3-transitions)
4. [Text animations](#4-text-animations)
5. [Themes and colours](#5-themes-and-colours)
6. [Animated backgrounds](#6-animated-backgrounds)
7. [Shader effects](#7-shader-effects)
8. [Properties and key bindings](#8-properties-and-key-bindings)
9. [Blocks](#9-blocks)
10. [Sections: pulse, effect, crawl](#10-sections-pulse-effect-crawl)
11. [Fenced blocks: art, anim, marquee, box](#11-fenced-blocks-art-anim-marquee-box)
12. [Inline formatting](#12-inline-formatting)
13. [Images](#13-images)
14. [Animated scenes](#14-animated-scenes)
15. [The 3D stage](#15-the-3d-stage)
16. [Checking and previewing a deck](#16-checking-and-previewing-a-deck)
17. [Quick reference](#17-quick-reference)

---

## 1. A deck file

A deck is a UTF-8 text file, close to Markdown, usually named `*.md`. Slides are separated
by a line holding only `---`.

```text
title: My Talk                  <- deck header: settings for every slide
author: Jane Doe
theme: night
transition: slide-left
---
transition: matrix              <- slide header: settings for this slide only
animation: typewriter

# Big Title

Some **bold** and *italic* text with {red}colour{/} and emoji 🚀
---
## Next slide
- bullets
- more bullets
```

**Deck header.** If the file starts with `key: value` lines followed by `---`, those lines set
the defaults for every slide.

**Slide header.** `key: value` lines at the very top of a slide set options for that slide
only. They override the deck header. The slide's content starts at the first line that is not a
setting.

**Comments.**

- A line starting with `//` (outside code blocks) is a comment.
- Anything between `<!--` and `-->` is a comment, as in Markdown: inside a line, on lines of
  its own, or across several lines.
- A line that holds only a comment counts as blank, so it ends a paragraph.
- Code blocks and `` `inline code` `` keep comments as text.
- `<!-- pause -->` alone on a line is a build step (see [Blocks](#9-blocks)).

**Plain Markdown.** A file with none of this (no deck header, no slide headers, no `:::`
blocks) is read as ordinary Markdown, so any `README.md` or notes file is a slideshow:

- every `#` and `##` heading starts a slide (`###` and smaller stay on their slide), and so
  does a `---` line on its own;
- a line of text underlined with `===` or `---` is a heading (`#` and `##`), as in Markdown;
- lines indented four spaces are code, and `~~~` fences work like ```` ``` ````;
- the first `#` heading is the deck's title in the footer.

The rest (lists, tables, quotes, code, images, links, `***` rules) is the same as in a deck.
Footnotes and HTML tags are shown as written. [examples/plain.md](examples/plain.md) is such
a file.

**Including files.** `include: PATH` at the start of a line, written like a setting, takes in
another file. Paths are relative to the file that includes them.

```text
title: Year in review
theme: night
---
# Welcome
---
include: chapters/                <- a slide of its own: the slides of every file in chapters/
---
## Numbers

include: tables/commits.md        <- inside a slide: that file's text, here
```

- **On a slide of its own** (only the `include:` line between two `---`), the file's slides go
  there. They start from the including deck's settings, and the file's own deck header, if it
  has one, applies on top for its slides. A plain Markdown file still gets a slide per heading.
- **Inside a slide**, the file's text is put in place of the line, as if written there. Its
  images are found relative to the including deck.
- **A directory** stands for its `.md`, `.markdown` and `.slides` files in name order (hidden
  files are left out); start the names with numbers (`01-intro.md`, `02-numbers.md`) to set the
  order. A directory can only be included on a slide of its own.
- Includes can be nested. A file that includes itself, directly or further down, is reported
  and left out. Warnings name the file and line they come from.
- **The server's deck can be a directory too:** `mdslides-server talks/2026/` shows its files
  as one deck. The first file's deck header (title, author, fonts, layout, settings) counts
  for the whole deck.

**Live reload.** The server checks the deck, the files it includes and its images once a second. Edits appear in
every connected viewer at once, on the same slide. A changed slide crossfades to its new
version.

---

## 2. Settings

Settings go in the deck header (every slide) or a slide header (that slide). Some are deck
header only. Values are case-insensitive.

| Key | Values | Default | Where |
|---|---|---|---|
| `title` | text: the deck title in the footer; in a slide header, the slide's title in `--check` | | both |
| `author` | text, shown in the footer | | deck |
| `theme` | `default` `matrix` `amber` `ocean` `paper` `night` `sunset` `mono`, or your own ([custom themes](#custom-themes)) | `default` | both |
| `foreground` (`fg`) | a [colour](#colours) or `default` | from theme | both |
| `accent` | a [colour](#colours) or `default` | from theme | both |
| `background` (`bg`) | a [colour](#colours), `default`, or an [animated background](#6-animated-backgrounds) | from theme | both |
| `transition` | a [transition](#3-transitions) name | `none` | both |
| `transition-time` (`transition-duration`) | seconds, 0–10 | `0.6` (explode 1.3, melt 1.6, zoom 2, spin 1.6, morph 1.2) | both |
| `animation` | `none` `typewriter` `lines` `scramble` `rain` `slide-in` `glow` ([animations](#4-text-animations)) | `none` | both |
| `animation-speed` | multiplier, above 0 and up to 20 | `1` | both |
| `effect` (`effects`) | [shader effects](#7-shader-effects), or `none` | none | both |
| `bind` | `LETTER PROPERTY STEP` ([key bindings](#key-bindings)); repeat for more letters | | both |
| `pulse` | `PERIOD [AMOUNT]`: the beat of `{pulse}` text and `::: pulse` sections. Period 0.1–30 s, amount 0–5 (1 = grows 6 %) | `1.2 1` | both |
| `align` | `block` (a centred group of left-aligned text), `center` (`centre`), `left` | `block` | both |
| `valign` | `middle` (`center`), `top` | `middle` | both |
| `footer` | `true`/`false`: progress bar, title and page counter | `true` | both |
| `build` | `true`/`false`: reveal top-level list items one per key press | `false` | both |
| `auto-step` | `true` (0.3 s apart), seconds (0.1–60; `0` is off), or `false`: build steps reveal themselves ([build steps](#build-steps)) | `true` with `build: true`, else `false` | both |
| `font-size` (`text-size`) | text size on the slide, `2`, `0.75` or `150%` (0.5–4). Content that would overflow is shrunk to fit anyway; the title keeps its size | `1` | both |
| `font` | font family for text (a Fontconfig name) | `sans-serif` | deck |
| `code-font` | font family for code, tables of figures and ASCII art | `monospace` | deck |
| `layout` | how slides are placed in 3D: `line` `grid` `circle` `helix` `stack` `scatter` | `line` | deck |
| `position` | `x, y, z` in slide widths/heights; overrides the layout | | slide |
| `rotation` | `x, y, z` in degrees | `0, 0, 0` | slide |

Booleans accept `true`/`false`, `yes`/`no`, `on`/`off` and `1`/`0`. An invalid value is reported
as a warning (see `--check`), and the setting keeps its previous value.

---

## 3. Transitions

`transition:` on a slide says **how that slide arrives**. Going back from it plays the same
transition in reverse: an iris that opened closes again, so going back retraces going forward.

### Flat transitions

These blend the old slide into the new one, as shaders.

| Name | What happens |
|---|---|
| `none` (`cut`) | the new slide replaces the old one at once |
| `wipe-left` `wipe-right` `wipe-up` `wipe-down` | an edge sweeps across in that direction, uncovering the new slide |
| `slide-left` `slide-right` `slide-up` `slide-down` | the new slide pushes the old one out in that direction |
| `dissolve` | the new slide appears pixel by pixel in random order |
| `fade` | the old slide fades out and the new one fades in |
| `blinds` | horizontal slats turn to show the new slide |
| `iris` | a circle opens from the centre |
| `matrix` | digital rain: falling columns of glyphs uncover the new slide |
| `explode` (`explosion`) | the old slide cracks into shards that are blown apart, spinning and fading, over the new one. Takes 1.3 s by default |
| `melt` | the old slide slides down in columns that start one after another, so its edge ripples like running paint. Takes 1.6 s by default |
| `zoom-in` | the old slide rushes towards you, blurred, uncovering the new one |
| `zoom-out` | the new slide comes in from larger and settles into place |
| `morph` | every word of the new slide flies in from the old one: from the nearest same word if there is one (in the same font), else from a word picked at random, growing or shrinking from its size; boxes of the same colours glide and stretch to their new place. The backgrounds blend, and what is left of the old slide fades out. Takes 1.2 s by default |
| `random` | a different flat transition each time |

`explode` and `melt` are **one-way**: going back blows up or melts the slide you are leaving,
instead of playing backwards. Their own default durations (1.3 s and 1.6 s) apply unless the
**slide itself** sets `transition-time`; a `transition-time` in the deck header is for the other
transitions.

### 3D transitions

Every slide has a place in space (see [The 3D stage](#15-the-3d-stage)), and these move the
camera between them. Going back flies the same way in reverse.

| Name | What happens |
|---|---|
| `fly` | a curved flight with a lift |
| `zoom` | pulls back until both slides and their neighbours are in view and dives into the new one, in one smooth sweep. Takes 2 s by default |
| `cube` | the next slide sits on a cube face, and the camera orbits 90° to it |
| `flip` | the next slide is on the back of this one, and the camera orbits 180° |
| `fall` | the old slide tips towards the viewer about its bottom edge and fades |
| `spin` | a corkscrew: the camera makes one whole roll on its way to the new slide, backing off a little as it turns. Takes 1.6 s by default |

With a flat transition (or `none`), the camera cuts to the next slide and the shader blends the two.

**Timing.** Text animations play once the transition has finished. Navigation never waits: a
key press during a transition cuts straight to the target slide. Going back to the slide a
transition is leaving is the exception: the transition turns round and runs back from where it is.

---

## 4. Text animations

`animation:` animates the slide's content after it arrives, and again on each build step for
the newly revealed content. `animation-speed: 2` plays it twice as fast. The animations move
individual glyphs.

The animation starts once the slide looks in place, before its transition has quite finished:
eased moves creep through their last part, and a slide being uncovered is plain to see early.

| Transition | The animation starts after |
|---|---|
| `cube`, `flip` | 65 % of the transition time |
| `fly`, `zoom`, `spin`, `zoom-in`, `zoom-out` | 75 % |
| `dissolve`, `fade`, `fall` | 60 % |
| `explode`, `melt` | 55 % |
| `matrix` | 70 % |
| `morph` | 90 % |
| the others (wipes, slides, `blinds`, `iris`) | 80 % |

| Name | What happens |
|---|---|
| `none` | content appears at once |
| `typewriter` | letters appear one at a time in reading order; code pills grow as their text is typed |
| `lines` | line after line rises a little into place while fading in |
| `scramble` | the text starts as random characters that resolve into the real ones, front to back |
| `rain` | letters fall from above in random order and bounce into place |
| `slide-in` | lines slide in from the right, one after another |
| `glow` | a bright front sweeps through the text in reading order, lighting it up, at a steady 80 characters a second (at most 3 s for all of it) |

---

## 5. Themes and colours

### Themes

A theme sets the text, background, heading, bullet, accent, code and art colours.

| Theme | Look |
|---|---|
| `default` | light grey on near-black, with blue headings |
| `matrix` | green on black |
| `amber` | amber on black, like an old monitor |
| `ocean` | light cyan on deep blue |
| `paper` | dark text on light cream |
| `night` | light text on dark grey, violet and pink headings |
| `sunset` | warm cream on deep purple, orange and pink headings |
| `mono` | no colours: light grey on near-black throughout |

`foreground:`, `accent:` and `background:` override single colours of the theme.

### Custom themes

Every theme is a small text file. The built-in ones are the files in the source tree's
`themes/` folder, compiled into the program. Make your own as `NAME.theme`:

```text
// themes/brand.theme
base: night               // start from another theme (default: the default theme)
h1: #ff6a00
accent: gold
code-background: #1a1a2e
```

| Key | Colours |
|---|---|
| `base` | the theme to start from; only the colours you set change |
| `text` | body text |
| `background` | slide background |
| `h1` | `#` headings and the progress bar |
| `h2` | `##` headings, table headers, code keywords |
| `h3` | `###` headings, code numbers |
| `bullet` | bullets, code strings |
| `accent` | accent text, quote bars, boxes |
| `dim` | footer, rules, borders, code comments |
| `code` | code text |
| `code-background` | code blocks and inline code |
| `art` | `::: art` blocks |

Values are [colours](#colours) or `default` (light grey for text, near-black for backgrounds). `//` starts a comment.

`theme: NAME` looks for the theme in this order:

1. `themes/NAME.theme` in the deck's folder
2. `NAME.theme` in `~/.config/markdownslides/themes/` (or `$XDG_CONFIG_HOME/markdownslides/themes/`)
3. the built-in themes

`theme: path/to/file.theme` uses that file (relative to the deck). A file with a built-in
theme's name replaces it for that deck; with `base: night` inside `themes/night.theme` it
adjusts the built-in `night` instead of starting over. Theme files reload live like the deck,
and `--check` reports unknown themes and mistakes inside theme files.

### Colours

Anywhere a colour is expected (settings, `{…}` tags, `color=` parameters):

| Form | Example |
|---|---|
| a name | `black` `red` `green` `yellow` `blue` `magenta` `cyan` `white` `gray` (`grey`) `orange` `pink` `purple` `lime` `teal` `brown` `gold` `silver` |
| 24-bit | `#ff8800` |
| 256-colour palette index | `#208` |

---

## 6. Animated backgrounds

Instead of a colour, `background:` can name an animated background.

```text
background: EFFECT [colour colour colour] [speed=S] [scale=S] [intensity=I] [PROPERTY=V]
```

```text
background: aurora                                   // theme colours
background: waves #0b1020 #2dd4bf #a855f7 speed=0.6
background: stars density=2 clouds=0.5
background: grid #000010 #ff00aa #00e5ff horizon=0.2
```

| Background | What it shows | Its own property (default, range) |
|---|---|---|
| `gradient` | a slowly drifting two- or three-colour gradient | `drift` (1, −5…5): how much the colour boundary wobbles; below 0 mirrored |
| `aurora` | curtains of northern lights | `height` (0, −0.6…0.6): where the curtains hang |
| `plasma` | a flowing plasma pattern | `detail` (1, 0.1…5): pattern frequency |
| `waves` | layered rolling waves | `height` (1, −4…4): wave amplitude; below 0 mirrored |
| `stars` | a starfield with drifting nebulae | `density` (1, 0…5): how many stars; `clouds` (1, −20…20): how fast the nebulae drift, below 0 backwards |
| `bokeh` | soft out-of-focus discs of light | `size` (1, 0.2…5): disc size |
| `grid` | a retro perspective grid running to a horizon | `horizon` (0, −0.5…0.5): horizon height |
| `clouds` | drifting clouds | `detail` (1, 0.1…5): noise frequency |

Every background also has:

| Property | Default | Range | Meaning |
|---|---|---|---|
| `speed` | 1 | −20…20 | animation speed; below 0 runs backwards |
| `scale` | 1 | 0.05…20 | size of the pattern |
| `intensity` | 1 | 0…4 | brightness/strength |

**Colours.** Up to three colours after the name. They default to the theme's background and
heading colours. The first one is also the slide's background colour.

Properties can be written short (`height=0.1`) or in full (`aurora.height=0.1`,
`background.speed=0.5`).

---

## 7. Shader effects

`effect:` puts shader effects over the slide's **content** (text, shapes,
pictures). The background is not affected, and neither is the footer: the progress bar, title
and page counter stay on top and still.

```text
effect: NAME [NAME…] [intensity=I] [speed=S] [NAME.PROPERTY=V…]
```

```text
effect: glow
effect: glow shine                         // several at once
effect: glass intensity=1.2
effect: glow glow.radius=2 glow.strength=1.5
effect: none                               // turn off effects from the deck header
```

| Effect | What it does with the content |
|---|---|
| `glow` | adds a blurred copy back as light, gently breathing |
| `shadow` | a soft drop shadow under every glyph and panel |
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

| Option | Default | Range | Meaning |
|---|---|---|---|
| `intensity=` | 1 | 0…4 | strength of all the slide's effects |
| `speed=` | 1 | −20…20 | speed of all the slide's effects; below 0 runs backwards |

Each effect also has its own properties ([next section](#8-properties-and-key-bindings)).

To give **part of a slide** its own effects, use an [`::: effect` section](#effect-sections), or
an `effect:` line in the body: see there.

---

## 8. Properties and key bindings

### All properties

Write a property as `EFFECT.NAME=VALUE` in `effect:`, or as `NAME=VALUE` / `BACKGROUND.NAME=VALUE`
in `background:`. Values outside the range make the setting invalid.

| Effect | Property | Default | Range | Meaning |
|---|---|---|---|---|
| `glow` | `strength` | 0.6 | −5…5 | brightness of the glow; below 0 a dark halo |
| | `radius` | 1 | 0.25…4 | how far it spreads |
| | `pulse` | 1 | 0…5 | how much it breathes (not on a slide with a running crawl) |
| `shadow` | `strength` | 1 | −3…3 | darkness; below 0 a soft light patch |
| | `softness` | 1 | 0.2…4 | blur of the shadow |
| | `distance` | 0.5 | 0…10 | offset from the content |
| | `angle` | 63 | −360…360 | direction in degrees, clockwise from → |
| `shine` | `strength` | 1 | −5…5 | brightness; below 0 a dark band |
| | `width` | 1 | 0.1…10 | width of the band |
| | `interval` | 1 | 0.1…10 | time between sweeps |
| | `tilt` | 0.6 | −3…3 | slant of the band |
| `ripple` | `amplitude` | 1 | 0…10 | how much it bends |
| | `wavelength` | 1 | 0.1…10 | ring spacing |
| | `speed` | 1 | −10…10 | ring speed |
| | `reach` | 1 | 0.1…5 | how far out the rings travel |
| `glitch` | `amount` | 1 | 0…10 | how far slices jump |
| | `rate` | 1 | 0…10 | how often |
| | `split` | 1 | −10…10 | colour channel split; below 0 the fringes swap sides |
| | `slices` | 26 | 1…200 | number of slices |
| `hologram` | `scanlines` | 1 | 0…3.5 | scanline strength |
| | `flicker` | 1 | 0…10 | flicker |
| | `wobble` | 1 | 0…20 | sideways wobble |
| `glass` | `refraction` | 1 | −10…10 | how much it bends the background; below 0 the other way |
| | `light` | 1 | 0…5 | highlights |
| | `opacity` | 1 | 0…1 | how much of the content becomes glass |
| | `tint` | 0.12 | 0…1 | tint in the content's own colour |
| `outline` | `width` | 1 | 0.25…4 | tube width |
| | `brightness` | 1 | −5…5 | brightness; below 0 a dark ink outline |
| | `fill` | 0.55 | 0…1 | how much of the fill remains |
| | `flicker` | 1 | 0…6 | neon flicker |
| `text-color` | `red` `green` `blue` | 0.35 0.9 1 | 0…1 | the colour; usually written after the name: `text-color #ffb000` |
| | `amount` | 1 | 0…1 | how much of the content's own colour it replaces |
| `fireworks` | `density` | 1 | 0…2.4 | how many shells fly at a time (1 = five) |
| | `size` | 1 | 0.2…4 | how big the bursts are |
| `flame` | `height` | 1 | 0.1…5 | how high the flames reach (1: about twice the height of body text) |
| | `flicker` | 1 | 0…4 | how much the tongues of fire sway and break up |
| | `heat` | 1 | 0…4 | how bright they burn |
| `confetti` | `density` | 1 | 0…4 | how many pieces (1 = a lively shower) |
| | `size` | 1 | 0.2…4 | how big they are |
| | `speed` | 1 | 0…5 | how fast they fall |
| `snow` | `density` | 1 | 0…3 | how many flakes in the air (1 = steady snowfall) |
| | `size` | 1 | 0.2…4 | how big the falling flakes are |
| | `speed` | 1 | 0…5 | how fast they fall (and pile up) |
| | `wind` | 0 | −5…5 | sideways drift (1 = a tenth of the slide's height a second; < 0: to the left) |
| `crawl` | `speed` | 1 | 0…10 | how fast a `::: crawl` rises, times its `speed=`; 0 stops it. Only for key bindings |
| backgrounds | `speed` `scale` `intensity` and each one's own | | | see [Animated backgrounds](#6-animated-backgrounds) |

`mdslides-server --help` also lists every property.

### Key bindings

`bind:` lets a letter change a property live while presenting:

```text
bind: LETTER PROPERTY STEP
```

```text
bind: w glow.radius *1.25          // w: ×1.25, W: ÷1.25
bind: a glow.strength +0.25        // a: +0.25, A: −0.25
bind: v background.speed *1.5      // background.* follows whichever background the slide has
bind: c stars.clouds *1.5
bind: s crawl.speed *1.5          // the ::: crawl rises faster (s) or slower (S)
```

- The lowercase letter raises the property by STEP and the capital lowers it by the same step.
  STEP is `+N`, or `*N` with N > 1.
- Only letters can be bound. Repeat `bind:` for more letters. In the deck header a binding
  applies to every slide.
- A bound letter overrides its built-in meaning on that slide, for both cases. Avoid the navigation
  letters `n l j p h k g G o r q` unless you mean it.
- `?` lists the slide's keys.
- Values glide to their new setting and stay within the property's range. Changes last for the
  viewer's session; each viewer tunes its own.
- A `*N` step never gets stuck at zero. Raising from 0 starts at a fifth of the default,
  lowering snaps to 0 once the value is tiny, and properties that go below zero continue past it.
- Bindings tune the slide's own effects, not those of `::: effect` sections.

---

## 9. Blocks

| Syntax | Result |
|---|---|
| `# Title` | title: the largest heading, with an accent bar under it |
| `## Heading`, `### Sub` | headings |
| `- item`, `* item`, `+ item` | bullets; indent by 2 spaces to nest |
| `1. item` | numbered list |
| `> text` | quote (`>` on its own starts a new paragraph) |
| ```` ```lang ```` … ```` ``` ```` | code block with light syntax highlighting |
| `\| a \| b \|` rows | table; a `\|---\|---\|` row after the first makes it a header |
| `***`, `___` or `===` | horizontal rule |
| `. . .`, `<pause>` or `<!-- pause -->` | build step: what follows appears on the next key press |
| a line ending in `\` | hard line break |
| `![caption](path.png)` | [image](#13-images) |
| a blank line | ends a paragraph |

### Build steps

Each pause splits the slide into steps; `→` reveals the next one before moving on to the next
slide. `build: true` makes every top-level list item a step of its own.

With `build: true` the steps reveal themselves, a step every 0.3 seconds. `auto-step:` sets
how fast, or turns it off (`auto-step: false`: only key presses reveal them); it also makes the
steps of other slides (pauses, without `build: true`) reveal themselves:

```text
build: true
auto-step: true        // a step every 0.3 seconds (what build: true does by itself)
auto-step: 1           // every second
auto-step: 2.5         // every 2.5 seconds (0.1–60)
```

- The interval counts from when the previous step **started** to appear: `auto-step: true` is
  a step every 0.3 seconds. A step whose text animation takes longer (a long typewriter line)
  finishes first: the next one comes when it is done.
- The first step waits for the slide's transition to finish.
- A key press forward (Space, `n`, →, …) reveals all the steps still to come at once; the
  next press moves on to the next slide.
- Going back a step stops the automatic reveals: the next step forward reveals just one, and
  they go on from there.
- When the last step is shown, it stops. Moving on to the next slide is always up to you.
- In the deck header it applies to every slide with build steps.

---

## 10. Sections: pulse, effect, crawl

Sections wrap **ordinary content** (paragraphs, lists, quotes, code, tables) between a
`::: NAME …` line and a bare `:::` line. They can be nested; `:::` closes the innermost. An
unclosed section runs to the end of the slide, with a warning.

### Pulse sections

```text
::: pulse
- these bullets
- beat together
:::
```

The content beats as one: it swells a little and brightens, again and again, at the slide's
`pulse:` rate. `{pulse}text{/}` does the same for a span of text.

### Effect sections

The content inside gets shader effects of its own. The header takes the same words
as `effect:`.

```text
::: effect glow glow.strength=2
- this list glows
:::

::: effect glitch glitch.amount=3
- this one glitches
:::
```

Content outside any section keeps the slide's own `effect:`. A section's effects see the slide
behind it: its shadow falls on it and its glass refracts it.

Sections inside an `::: effect` section add their effects to the outer one's, and anything
inside burns, glows, … with it, a marquee included:

```text
::: effect flame
::: marquee
🔥 a flaming marquee 🔥
:::
:::

::: effect flame flame.height=1.6
::: effect glow
**this burns and glows**
:::
:::
```

An `effect:` line of its own **in the body** changes the effects part-way down the slide: the
content below it, up to the next such line or the end of the slide, has those effects instead of
the slide's, as if it were wrapped in an `::: effect` section (`effect: none` turns them off).
The line must start in the first column and name valid effects; otherwise it is ordinary text.

```text
## Committer of the month

| Month | Winner |
|---|---|
| January | Søren |

effect: hologram text-color gold

::: marquee
🏆 the marquee and everything below shimmer in gold
:::
```

### Crawl sections

An opening crawl: the content rises from the bottom edge into the distance on a tilted plane.

```text
::: crawl speed=0.8 tilt=60 color=gold loop=false
# Episode One
It is a period of slides...

| tables | too |
:::
```

| Parameter | Default | Range | Meaning |
|---|---|---|---|
| `speed=` | 0.8 | above 0, up to 500 | lines per second |
| `tilt=` | 60 | 10…80 | how far the plane leans back, in degrees |
| `color=` | theme text | a [colour](#colours) | colour of its text (headings keep theirs) |
| `loop=` | `false` | boolean | start again once the text has faded into the distance |

- The content is laid out as usual (headings, paragraphs, lists, tables, code, inline pills)
  in a column of its own, then projected onto the plane. Pictures are left out.
- It takes no room among the slide's other blocks, so it is usually alone on its slide, over
  a dark or `stars` background.
- It runs at full frame rate. It starts when its slide comes into view and starts over when you
  come back. With `--still` the content is shown flat.
- To change its speed while presenting, bind a key to `crawl.speed` (a multiplier of `speed=`,
  0–10; 0 stops it): `bind: s crawl.speed *1.5`. The change glides, without a jump.

---

## 11. Fenced blocks: art, anim, marquee, box

These are `::: KIND [params]` … `:::` blocks with special content.

### ASCII art

```text
::: art color=cyan
  /\_/\
 ( o.o )
:::
```

Preformatted text, exactly as written (`\`, `*`, `_` and `{…}` are not markup here), centred as
a unit, drawn in the code font. `::: ascii` and `::: pre` are the same. Parameter: `color=`.

### Frame animation

```text
::: anim fps=6 loop=true
 (>'-')>
~~~
 <('-'<)
:::
```

Frames are separated by a line holding only `~~~`; like art, they are drawn exactly as written. `::: animation` and `::: frames` are the same.

| Parameter | Default | Range |
|---|---|---|
| `fps=` | 4 | above 0, up to 60 |
| `loop=` | `true` | boolean |
| `color=` | art colour | a colour |

### Marquee

```text
::: marquee speed=14 color=gold
Text that scrolls across the full width of the screen
:::
```

The lines are joined into one line of text that scrolls across the screen. `::: ticker` is the same.

| Parameter | Default | Range |
|---|---|---|
| `speed=` | 8 | characters per second, above 0, up to 500 |
| `color=` | accent | a colour |
| `size=` | 1 | text size relative to the normal marquee text, 0.2 to 4 |

Inline formatting works in the text, so `{#38bdf8}https://example.com{/}` gives one part its own
colour.

### Vertical fill

```text
::: marquee
At the top of the slide
:::
::: vfill
```

Empty space that takes the height the slide's content leaves over. It is a single line: it needs
no closing `:::` (one right after it is taken as its own). With fills on a slide, the content
starts at the top (`valign` no longer centres it) and the fills share the spare height by weight:
`::: vfill 2` takes twice the share of `::: vfill`. A fill also replaces the gap on each side of it.

| Placement | Result |
|---|---|
| after everything | the content at the top |
| before everything | the content at the bottom |
| `::: vfill 1`, content, `::: vfill 3` | the content a quarter of the way down |
| between two blocks | the first at the top, the second at the bottom |

Automatically sized pictures and scenes take the spare height first; fills share what is left.

### Box

```text
::: box Optional title
Some text inside a box.

A blank line starts a second paragraph.
:::
```

A framed callout with an optional title. `::: note` and `::: callout` are the same.

---

## 12. Inline formatting

| Syntax | Result |
|---|---|
| `**bold**` | bold |
| `*italic*`, `_italic_` | italic |
| `~~strike~~` | strikethrough |
| `` `code` `` | inline code, in a pill |
| `[text](url)`, `<https://...>` | a link: the text (or the address) underlined; the URL is not shown |
| `{red}text{/}` | a [colour](#colours): name, `{#ff8800}` or `{#208}` |
| `{b}` `{i}` `{u}` | bold, italic, underline (`{bold}` `{italic}` `{underline}` also work) |
| `{dim}` `{rev}` | dim, reverse video (`{reverse}`) |
| `{rainbow}text{/}` | each character in another colour of the rainbow |
| `{pulse}text{/}` | the text beats at the slide's `pulse:` rate |
| `{count}2 133{/}` | the numbers count up from 0 as they appear (1.6 s, slowing towards the end), keeping their grouping (`2 133`, `2,133`), decimals and width. With build steps they count when their step appears; a key press forward shows them at once |
| `{flame}text{/}` | the text burns: a [shader effect](#7-shader-effects) for just these words. Any content effect works (`{glow}`, `{glitch}`, …); the text keeps the effects around it, and its properties are the slide's (or its `::: effect` section's) |
| `{/}` | closes the most recent tag; tags nest |
| `\*` | a literal formatting character |

**Emoji and other scripts.** Characters the deck's fonts lack (emoji, CJK, symbols) come from
fallback fonts that Fontconfig finds, in colour for colour emoji fonts. Variation selectors,
zero-width joiners and skin-tone modifiers are dropped, so ZWJ sequences show as their
individual emoji.

---

## 13. Images

```text
![Optional caption](images/diagram.png)
![](photo.jpg){width=60%}
![Logo](logo.svg){height=12}
```

- **Formats:** PNG, JPEG, GIF (first frame), BMP and SVG. Paths are relative to the deck file.
- **Size:** by default an image fits the content width and the height left by the rest of
  the slide. `{width=N}` / `{height=N}` take characters / lines of body text (1–1000) or a
  percentage of the content area (`60%`). With either set, the image is scaled to that size,
  keeping its aspect ratio. Without them a bitmap is never enlarged beyond its own size.
- **Captions** are shown in small italics under the image.
- Images are drawn at full resolution. SVG is rasterised at exactly the size shown, so it
  stays sharp. Transparency shows the slide behind.
- A missing file shows a placeholder and a warning. Image files are watched for live reload.

---

## 14. Animated scenes

A `::: scene` block is a small vector drawing whose shapes move continuously, at the display's
refresh rate. Every position, size and speed is in the scene's own units (`size=WxH`): the drawing
scales with the slide, so it looks the same at any window size or resolution.

```text
::: scene size=200x70
belt   x1=30 y1=44 x2=170 y2=44 r=12 thickness=3 speed=25 color=#5f5f5f marks=#bcbcbc
wheel  x=30  y=44 r=10 spokes=6 speed=25 color=silver hub=orange
wheel  x=170 y=44 r=10 spokes=6 speed=25 color=silver hub=orange
box    x=40  y=21 w=16 h=11 color=orange move=25,0 wrap=24,176
circle x=20  y=56 r=8 color=red bounce=36 period=1
:::
```

### Header

| Parameter | Default | Meaning |
|---|---|---|
| `size=WxH` | `160x60` | the drawing's coordinate space |
| `background=` | transparent | a colour filling the drawing |
| `width=` / `height=` | fill | size on the slide, like images |
| `width=full` | | edge to edge across the whole slide, past its margins: shapes moving across enter and leave at the screen's edges |

### Shapes

One shape per line, drawn in order (later on top). `//` or `#` lines are comments. Every shape
takes `color=` (default: the theme's text colour).

| Shape | Parameters |
|---|---|
| `rect` / `box` | `x y w h` (top-left, size); `thickness=` for an outline |
| `circle` | `x y r` (centre, radius); `thickness=` for a ring |
| `wheel` | `x y r`, `spokes=5`, `rim=` thickness, `hub=` colour |
| `gear` | `x y r`, `teeth=12`, `hole=` colour (default: see-through) |
| `belt` | `x1 y1 x2 y2` pulley centres, `r` pulley radius, `thickness=2`, `speed=` units/s, `marks=` colour, `spacing=8`, `mark=3` |
| `line` | `x1 y1 x2 y2`, `thickness=1` |
| `poly` | `points=x,y;x,y;x,y` |
| `text` | `x y text="LABEL" scale=1` (block font: letters, digits, punctuation) |
| `image` | `src=file.png x y`, `w=` / `h=` (the other follows the aspect ratio) |

### Motion

Any shape, combined freely. Positive rotation is clockwise.

| Parameter | Effect |
|---|---|
| `rotate=` / `spin=` deg/s, `rpm=` | continuous rotation about the shape's centre or `pivot=x,y` |
| `speed=` (wheel, gear) | rim speed in units/s; matches a belt with the same `speed=` |
| `angle=` | fixed starting rotation in degrees |
| `swing=a,b` | rocks between two angles |
| `move=vx,vy` | constant velocity in units/s; wraps around the scene, or only within `wrap=from,to` |
| `to=x,y` | travels to a point and back; `mode=bounce` (default), `loop` or `once` |
| `path=x,y;x,y;…` | like `to=`, along a route |
| `ease=` | for `to`/`path`: `smooth` (default), `linear`, `in`, `out`, `back`, `elastic`, `bounce` |
| `bounce=` height | jumps once per period, with squash and stretch (`squash=0.25`, `0` to disable) |
| `pulse=` | grows and shrinks by that fraction (`0.2` = ±20 %) |
| `orbit=` radius | circles around its position |
| `wave=` amplitude | bobs up and down |
| `shake=` amplitude | random jitter |
| `fade=` | opacity pulses between that value (0–0.9) and fully visible |
| `hue=` deg/s | cycles through the colour wheel |
| `period=` | seconds per cycle for swing, to/path, bounce, pulse, orbit, wave and fade (default 2) |
| `phase=` | seconds added to the shape's clock, to stagger identical motions |
| `delay=` | seconds to wait after the slide appears before moving |
| `grow=` | grows into view once, from nothing to full size: `up` (from its bottom edge), `down`, `left`, `right` or `out` (from its middle), or from `pivot=x,y`; over `grow-time=` seconds (default 0.4), with `ease=` (default `out`), starting `delay=` seconds after the slide looks in place (as text animations, see [Text animations](#4-text-animations)). Still decks (`--still`, `--export`) show it full size |

### Bar charts

```text
::: barchart step=100
series Product A color=#f5b301
series Product B color=#2dd4bf
Jan 65 16
Feb 97 27
Mar 113 38 color=white
:::
```

A `::: barchart` block draws bars from numbers, with a value scale: an axis, faint gridlines and
the numbers beside them. It is drawn as a scene, so it scales with the slide like one.

- `series NAME color=C` lines name the bars' parts, bottom first. They are optional; without
  `color=` a series takes the next colour of a built-in palette, or the theme's text colour when
  there is only one.
- Every other line is a bar: a label (in the block font; quote it if it has spaces:
  `"Q1 2026" 40`), then its values, bottom first. Several values stack. `color=` on a bar draws
  all of it in that colour.
- A content effect's name around a bar's label sets the whole bar on fire (or glowing, …):
  `{flame}Sep{/} 88 96 48 86`; around one value, just that part: `Aug 42 45 52 {flame}169{/}`.
  It comes on top of the slide's effects, with the slide's (or its `::: effect` section's)
  properties.
- With named series, a legend follows the chart as an ordinary paragraph (`legend=off` leaves it
  out).

| Parameter | Default | Meaning |
|---|---|---|
| `max=` | the tallest bar | the top of the scale |
| `step=` | 1, 2, 2.5 or 5 × 10ⁿ, up to five steps | between the scale's numbers |
| `grid=` | faint grey | gridline colour, or `off` |
| `labels=` | the theme's text colour | colour of the numbers and bar labels |
| `legend=` | `on` | `off`: no legend |
| `grow=` | `0.4` | seconds each bar takes to grow up from the axis once the slide is in; `off` for none |
| `stagger=` | `0.025` | seconds between one bar starting to grow and the next |
| `size=WxH` | `250x90` | the drawing's coordinate space (its aspect ratio) |
| `background=`, `width=`, `height=`, `width=full` | | as for `::: scene` |

---

## 15. The 3D stage

Every slide has a place in space, and changing slides moves the camera
(with a cut, or a [3D transition](#3d-transitions)).

| `layout:` (deck header) | Arrangement |
|---|---|
| `line` | side by side in a row |
| `grid` | rows and columns |
| `circle` | a ring around the centre |
| `helix` | a spiral winding downwards, up to 8 slides per turn |
| `stack` | one behind another |
| `scatter` | a loose row, each slide at its own height, depth and slight angle |

A slide header can place a slide itself:

```text
position: 2, 0, -1        // x, y, z in slide widths / heights
rotation: 0, 30, 0        // x, y, z in degrees
```

In the viewer, `o` or `Tab` shows the whole deck from above. One slide is selected: it comes
forward, the others dim, and its number and title show at the bottom of the window.

| Overview key | |
|---|---|
| `→` `l` / `←` `h` | the next / previous slide in deck order, wherever it stands |
| `↑` `k` / `↓` `j` | the slide above / below on screen |
| `Space` `n` `PgDn` / `PgUp` `Backspace` | the next / previous slide in deck order |
| `g` `Home` / `G` `End` | the first / last slide |
| `Enter` | fly to the selected slide |
| `Esc`, `o`, `Tab` | fly back to the slide shown before |

Unless every slide has a `position:`, the slides fly into a grid facing you for the overview
(about as many columns as rows, in deck order) and back to their places when you leave it. A deck
that places every slide itself is shown as it stands; then, when the slides are in one row and
there are more than five, the overview shows the five around the selection and the camera
follows it along the row, so the slides stay large enough to read.

---

## 16. Checking and previewing a deck

| Command | What it does |
|---|---|
| `mdslides-server --check deck.md` | parses the deck, lists the slides with their settings, and prints every warning (with line numbers) |
| `mdslides-server --text deck.md` | serve only text, tables and colours (see below) |
| `mdslides-server --still deck.md` | serve the deck with no motion at all (see below) |
| `mdslides-server --export DIR deck.md -- --size 1920x1080` | every slide, fully built and still, as `DIR/slide-01.png` …, drawn off screen by the viewer at exactly that size (without `--size`: 1920x1200) |
| `mdslides-server --local deck.md` | serves the deck on this machine only and opens the viewer |
| `mdslides-server --help` | every transition, animation, theme, layout, background, effect and property name |

**`--text`** shows only the text, tables and colours of a deck: every slide renders as usual, as
with `--still`, but pictures, frame animations, scenes, background effects and shader effects
(effect sections and pulses included) are left out; the theme's colours stay. Headings, lists, tables, code, quotes, boxes
and ASCII art stay as they are. Every slide is shown whole, its build steps all revealed: → and
← move slide by slide, as PgDn and PgUp do. It combines with `--local` and `--export`.

**`--still`** takes every motion out of a deck. Slides cut, with no transitions and no text
animations; backgrounds, effects, pulses, scenes, frame animations and marquees stand still;
`auto-step` is off (build steps still work with the keys); a crawl's content is shown flat, as
ordinary content. It works with `--local` too, and `--export` uses it.

### Presenting

| Key | Action |
|---|---|
| `→` `Space` `n` `l` `j` `Enter` | finish what is still coming into view (a text animation, a scene's shapes growing in), else the next build step, then the next slide |
| `←` `h` `k` `Backspace` | previous build step, then previous slide |
| `p` | pause / play (below) |
| `PgDn` / `PgUp` | next / previous slide at once: no transition, all steps shown |
| `g` / `Home`, `G` / `End` | first / last slide |
| digits then `Enter` | go to slide number |
| `r` / `Ctrl-L` | redraw |
| `?` | help, including the slide's key bindings |
| `q` / `Ctrl-C` | quit |
| `o` / `Tab` | 3D overview of the deck: arrows select a slide, `Enter` goes to it, `Esc` back |
| `Ctrl +` / `Ctrl -` / `Ctrl 0` | text zoom |
| `F11` / `Alt+Enter` | full screen (the mouse cursor hides after a second without movement) |


**Pause.** `p` brings every animation to rest, smoothly, and holds it there until `p` again:

- what repeats runs on to the end of its cycle and stops at its start: shine sweeps, looping
  frame animations;
- the background, marquees, pulse beats and scenes (spinning wheels, moving shapes) slow down
  and stop where they are, and pick up speed again on play;
- ripple and glitch fade out: paused, there is no ripple and no glitch;
- flames die out: they burn on, slowing, until they are gone, and flare up again on play;
- fireworks launch no more rockets: those in the air burst and fade as usual, and on play new
  ones go up; confetti likewise: the pieces in the air fall out of the picture, and on play new
  ones come in from the top; snow too (what has settled stays);
- what has no cycle eases back to its start: the other effects' motion, a crawl, frame
  animations that play once.

While paused, changing slides cuts (no transition or text animation) and auto-steps wait. On play
everything runs on from where it rests.

---

## 17. Quick reference

```text
transitions   none cut wipe-left wipe-right wipe-up wipe-down slide-left slide-right
              slide-up slide-down dissolve fade blinds iris matrix explode explosion melt
              zoom-in zoom-out morph random
              3D: fly zoom cube flip fall spin
animations    none typewriter lines scramble rain slide-in glow
themes        default matrix amber ocean paper night sunset mono
layouts       line grid circle helix stack scatter
backgrounds   gradient aurora plasma waves stars bokeh grid clouds
effects       glow shadow shine ripple glitch hologram glass outline text-color fireworks flame confetti snow
sections      ::: pulse   ::: effect …   ::: crawl …
includes      include: FILE   include: DIRECTORY/   (a slide of its own: its slides; in a slide: its text)
blocks        ::: art   ::: anim   ::: marquee   ::: box   ::: scene   ::: barchart   ::: vfill
colours       black red green yellow blue magenta cyan white gray orange pink purple
              lime teal brown gold silver   #rrggbb   #N (0–255)
```

A complete example slide:

```text
---
transition: zoom-in
animation: lines
theme: night
background: aurora #0b1020 #7c3aed #22d3ee speed=0.7
effect: glow glow.radius=1.5
bind: w glow.radius *1.25

## Results

- latency down {green}40 %{/}
- throughput up `2.3×`

. . .

::: effect glitch
> and one glitching quote
:::
```

See `examples/demo.md`, `examples/effects.md`, `examples/graphics.md` and `examples/stage3d.md`
for decks that use all of this.
