// Shader effects: run it with mdslides-server --local effects.md.
//
//   background: EFFECT [colour colour colour] [speed=S] [scale=S] [intensity=I]
//       gradient aurora plasma waves stars bokeh grid clouds
//   effect: NAME [NAME...] [intensity=I] [speed=S] [NAME.PROPERTY=V ...]
//       glow shadow shine ripple glitch hologram glass outline text-color [COLOUR] fireworks flame
//   bind: LETTER PROPERTY STEP   STEP: +N or *N; the lowercase letter applies it,
//                                the capital letter undoes it
//
// Every effect has properties (mdslides-server --help lists them), e.g. glow.radius or
// aurora.height. Set them in the deck, or bind letters to change them live: on every slide
// below, a / A raise and lower the first property, b / B the second, and v / V change the
// background's speed everywhere. Press ? to see a slide's keys.
//
// Backgrounds are drawn behind the slide; effects run in a fragment shader over the slide's own
// text and shapes, so they follow exactly what is on it.
title: Shader effects
author: markdownslides
theme: night
layout: helix
transition: fly
bind: v background.speed *1.5
---
background: aurora
effect: glow shine

# Shader Effects

Every slide here is drawn by a fragment shader that *sees* its content.
---
background: stars
effect: glow
transition: zoom
bind: a glow.strength +0.25
bind: b glow.radius *1.25

## glow

The slide's own text and shapes, blurred on the GPU and added back as light.

- bullets glow
- `code` glows
- {cyan}colours{/} glow in their own colour
---
background: clouds #101420 #3b4a7a #7aa2ff
effect: shadow
transition: dissolve
bind: a shadow.distance +0.5
bind: b shadow.angle +15

## shadow

A soft drop shadow under everything on the slide lifts it off the background.

::: box Depth
Shadows follow the exact shape of every glyph and panel.
:::
---
background: gradient
effect: shine
transition: cube
bind: a shine.width *1.3
bind: b shine.interval *1.3

## shine

A highlight sweeps across the text, and only the text, every few seconds.

| Effect | Reads the content | Animated |
|---|---|---|
| glow | blurred | yes |
| shine | mask | yes |
| glass | edges | with the background |
---
background: waves
effect: ripple intensity=1.5
transition: iris
bind: a ripple.amplitude +0.5
bind: b ripple.wavelength *1.25

## ripple

Rings travel out from the centre and bend the slide's content as they pass,
like a pebble dropped into a pond.
---
background: grid
effect: glitch
transition: matrix
bind: a glitch.amount +0.5
bind: b glitch.slices +6

## glitch

```cpp
// slices of the slide jump sideways,
// and the colour channels split apart
if (signal.lost()) {
    reality.glitch();
}
```
---
background: stars #05080c #1a3a4a #4ad0ff
effect: hologram text-color
transition: flip
bind: a hologram.scanlines +0.25
bind: b hologram.wobble +1

## hologram

> Help me, Obi-Wan Kenobi.
> You're my only hope.

Scanlines, flicker and a gentle wobble; `text-color` (cyan by default) tints it.
---
background: plasma speed=0.6
effect: glass intensity=1.2
transition: fall
bind: a glass.refraction +0.5
bind: b glass.light +0.25

# GLASS

The letters refract the animated background behind them.
---
background: bokeh
effect: outline glow
transition: wipe-left
bind: a outline.width *1.25
bind: b outline.fill +0.1

## outline

Neon tubes: bright edges in each element's own colour, a dimmed fill,
and a little flicker.

1. {pink}pink{/}
2. {cyan}cyan{/}
3. {gold}gold{/}
---
background: gradient
effect: shadow
transition: wipe-right
bind: a text-color.amount +0.1

## text-color

Everything on the slide in one colour, keeping its light and dark.

effect: shadow text-color #ffb000

Below this line in amber: an `effect:` line in the body changes the effects
for what follows it.

effect: shadow hologram text-color #86efac

And from here on a green hologram.
---
background: aurora #05070d #2dd4bf #a855f7 speed=0.7 height=0.05
effect: glow shine shadow glow.radius=1.3 shine.width=1.5
transition: slide-up
animation: lines

## Combine them

`effect: glow shine shadow glow.radius=1.3` with `background: aurora height=0.05`

- effects stack in a sensible order
- backgrounds take up to three colours
- every effect has properties: `glow.radius`, `ripple.wavelength`, `aurora.height`…
- `bind: w glow.radius *1.25`: w and W change it live
---
background: bokeh #0b0716 #f472b6 #fbbf24 speed=0.5
effect: glow glow.strength=0.8
transition: dissolve
pulse: 1.1 1.2

## {pulse}Pulsing{/} parts of a slide

Wrap a word or a phrase: `{pulse}hot{/}` makes {pulse}{gold}this{/}{/} beat.

- an ordinary bullet
- {pulse}a whole bullet line{/}
- the beat is `pulse: PERIOD AMOUNT`, here 1.1 s and 1.2

::: pulse
> `::: pulse` … `:::` wraps whole blocks: this quote and its code pulse as one

```sh
mdslides-server --local effects.md
```
:::
---
background: stars #000000 speed=0.3
transition: fade
footer: false
bind: c stars.clouds *1.5
bind: s crawl.speed *1.5

::: crawl speed=1.2 color=gold loop=true
# Episode MD

## A NEW RENDERER

The slides are written in Markdown. Every glyph, panel and picture is drawn by a fragment shader, crisp at any size.

A crawl is a `::: crawl` section around ordinary content: headings, paragraphs, lists, tables and code, laid out as usual and then sent into the distance.

| setting  | what it does                 |
|----------|------------------------------|
| `speed=` | lines per second             |
| `tilt=`  | how far the plane leans back |
| `loop=`  | starts over when it is gone  |
| `s` / `S` | faster / slower (crawl.speed) |

It starts when the slide comes into view, and starts over when you come back to it...
:::
---
background: aurora #04050c #10b981 #6366f1 speed=0.5
effect: fireworks glow
transition: fade
bind: a fireworks.density +0.2
bind: b fireworks.size *1.25

# {pulse}Happy new year{/}

`effect: fireworks`: rockets rise and burst in the sky, over any background and behind the text.
`a` / `A`: more or fewer at a time; `b` / `B`: bigger or smaller bursts
---
background: gradient
transition: fade
animation: typewriter

## Also on the GPU

- **real typography**: proportional fonts, kerning, emoji 🚀
- *flat transitions* run on the GPU: wipes, slides, dissolve, iris, blinds, matrix
- content animations move every glyph: `typewriter` `lines` `scramble` `rain` `slide-in` `glow`
- PageUp / PageDown jump straight to a slide
---
background: aurora
transition: dissolve

## Effects for parts of a slide

::: effect glow glow.strength=1.6
- this list glows
- and only this list
:::

Text outside a section keeps the slide's own effects (none here).

::: effect glitch glitch.amount=3 glitch.rate=3
- this one glitches
- `::: effect NAME...` around any content
:::
---
background: gradient #120806 #1c0d08 #0d0d12
transition: fade
bind: a flame.height *1.25
bind: b flame.flicker +0.25

## Effects nest

::: effect flame
::: marquee
🔥 `::: effect flame` around a `::: marquee`: a flaming marquee 🔥
:::
:::

Sections inside an `::: effect` section add their effects to its:

::: effect flame flame.height=1.4
::: effect glow
**this burns and glows**
:::
:::

Or for a few words: {flame}these burn{/} (`{flame}these burn{/}`)

`a` / `A`: taller or lower flames; `b` / `B`: more or less flicker
---
background: gradient #0b1a2e #16324f #0b1a2e
transition: fade
effect: snow snow.wind=0.3
bind: d snow.density +0.5
bind: w snow.wind +0.5

## Let it snow

`effect: snow`: flakes fall and settle on **text**, pictures and chart bars, piling up

- Not on lines, table rules or panels
- Step back and what was on a bullet falls on

`d` / `D`: more or less snow; `w` / `W`: wind to the right or left
