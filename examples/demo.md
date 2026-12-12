// Deck header: settings here are defaults for every slide.
title: markdownslides
author: a demo deck
theme: default
transition: slide-left
transition-time: 0.6
---
transition: matrix
transition-time: 1.4
animation: glow
footer: false

# markdownslides

{gray}slides written in Markdown, served to a GPU viewer{/}

{dim}press{/} {b}→{/} {dim}or{/} {b}space{/} {dim}to continue,{/} {b}?{/} {dim}for help{/}
---
animation: typewriter

## What is this? 🤔

A slideshow server written in **C++23**. Point the viewer at it:

```sh
mdslides-server demo.md
mdslides-view localhost
```

Every viewer gets their own session, with *transitions*, *animations*
and live reloading when the slide file changes. ✨
---
transition: wipe-left
build: true
animation: slide-in

## Build steps 🧱

- Bullet points can appear one at a time
- Turn this on with `build: true` in the slide header
  - nested items come along with their parent
- Or put `. . .` on a line of its own to add a pause
- `auto-step: true` reveals them by themselves, half a second apart
- Going back steps backwards, too ⏪
---
transition: dissolve
animation: scramble

## Text formatting

**bold**, *italic*, _also italic_, ~~strikethrough~~ and `inline code`

{red}red{/} {orange}orange{/} {yellow}yellow{/} {green}green{/} {cyan}cyan{/} {blue}blue{/} {purple}purple{/}

Palette colours like {#213}#213{/}, or truecolour like {#ff8800}#ff8800{/} and {#00d7af}#00d7af{/}

{rainbow}A rainbow for those special occasions{/} 🌈

{u}underline{/}, {rev} reverse {/}, {blink}blink{/} and {dim}dim{/}
---
transition: blinds
animation: lines

## Emoji & wide characters

| Thing     | Emoji      | Notes                  |
|-----------|------------|------------------------|
| Rocket    | 🚀         | a colour emoji font    |
| Weather   | ☀️ 🌧️ ⛄    | variation selectors ok |
| CJK       | 日本語     | from a fallback font   |
| Danish    | æ ø å      | narrow, as usual       |

Fallback fonts are found per character, and every glyph takes part
in wrapping, transitions and animations. 🎉
---
transition: iris
animation: rain
theme: matrix

## Code blocks

```cpp
#include <print>

int main() {
    // Highlighting for keywords, strings, numbers and comments
    std::println("Hello, {}!", "slides");
    return 0;
}
```
---
transition: fade
transition-time: 1.0
animation: lines
theme: amber

## Quotes and boxes

> Any sufficiently advanced technology is
> indistinguishable from magic.
>
> — Arthur C. Clarke

::: box 💡 Tip
Boxes are great for callouts. They wrap their text and take an optional title.
:::
---
transition: wipe-down
theme: ocean
align: center

## ASCII art & animation

::: anim fps=6
      🐟
  ><(((º>          ~
~
~~~
        🐟
    ><(((º>        ~
 ~
~~~
          🐟
      ><(((º>      ~
  ~
~~~
            🐟
        ><(((º>    ~
   ~
:::

Frames are separated by `~~~` inside a `::: anim` block.

::: marquee
🎞️ This is a marquee — it scrolls forever across the full width of the screen ✦ 
:::
---
transition: explode
theme: night

## Images 🖼️

![sunset.png, drawn at full resolution](sunset.png){height=60%}

PNG, JPEG, GIF and BMP, and SVG sharp at any size.
---
transition: wipe-right
theme: night

## Animated scenes ⚙️

::: scene size=200x70
belt  x1=30 y1=44 x2=170 y2=44 r=12 thickness=3 speed=25 color=#5f5f5f marks=#bcbcbc
wheel x=30  y=44 r=10 spokes=6 speed=25 color=silver hub=orange
wheel x=170 y=44 r=10 spokes=3 speed=25 color=silver hub=orange
gear  x=100 y=44 r=7 teeth=5 rpm=30 color=gold
box   x=40  y=21 w=16 h=11 color=orange move=25,0 wrap=24,176
box   x=105 y=23 w=11 h=9 color=#5fafaf move=25,0 wrap=24,176
line  x1=6 y1=68 x2=194 y2=68 thickness=2 color=#585858
rect  x=150 y=4 w=36 h=5 color=#ff5f5f swing=0,25 period=3 pivot=150,6
:::

Wheels, gears and belts turn; boxes ride the belt.
---
transition: slide-left
theme: night

## Bounce, pulse, orbit 🏀

::: scene size=200x170
line   x1=0 y1=64 x2=200 y2=64 thickness=2 color=#585858
circle x=20  y=56 r=8 color=#ff5f5f bounce=36 period=1
circle x=42  y=56 r=8 color=#ffaf00 bounce=36 period=1 phase=0.12
circle x=64  y=56 r=8 color=#ffff5f bounce=36 period=2 phase=0.24
box    x=86  y=48 w=16 h=16 color=#5fafff bounce=28 period=1.2 spin=300
box    x=114 y=48 w=16 h=16 color=#af87ff bounce=22 period=0.8 squash=0.4
circle x=150 y=20 r=7 color=#5fff87 to=150,57 period=1.6 ease=bounce mode=loop
circle x=182 y=30 r=5 color=white orbit=12 period=2
circle x=182 y=30 r=3 color=#ff87d7 pulse=0.5 period=0.7
rect   x=10  y=4  w=180 h=3 color=#ff0000 hue=90
:::
---
transition: slide-up
theme: sunset
accent: #ffd700

## Themes & colours 🎨

Built in: `default` `matrix` `amber` `ocean` `paper` `night` `sunset` `mono`

Override any theme per slide or for the whole deck:

```yaml
theme: night
background: #1e1e2e
foreground: #cdd6f4
accent: orange
```
---
transition: melt
theme: sunset

## Meltdown 🫠

This slide arrived by **melting** the last one: it ran down the screen
in columns, each a moment after its neighbour.

- `transition: melt` in a slide's header
- going back melts *this* slide too: a melt is never played in reverse
- `transition: explode` blows the old slide apart instead
---
transition: zoom-in
theme: ocean

## Zoom 🔍

This slide arrived with **zoom-in**: the last one rushed past you,
blurred, uncovering this one.

- `transition: zoom-in` in a slide's header
- `transition: zoom-out` brings the new slide in from larger instead
- going back plays it in reverse: a zoom-in becomes a zoom-out
---
transition: random
theme: night

## Transitions

::: art color=#87d7ff
wipe-left  wipe-right  wipe-up     wipe-down
slide-left slide-right slide-up    slide-down
dissolve   fade        blinds      iris
matrix     random      none
:::

***

## Animations

::: art color=#ffaf87
typewriter   lines   scramble   rain   slide-in   glow
:::
---
transition: iris
transition-time: 0.9
animation: typewriter
footer: false
theme: paper

# Thanks!

{gray}Edit the slide file while connected — the deck reloads live.{/} 👋
