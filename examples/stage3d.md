// A tour of the 3D stage. Best viewed with the GPU viewer:
//   telnetslides examples/stage3d.md
//   telnetslides-view localhost
// Press o (or Tab) for the overview. Telnet viewers get flat stand-ins for the 3D transitions.
title: The 3D Stage
author: telnetslides
theme: night
layout: helix
transition: fly
transition-time: 1.2
---
footer: false

# 3D Stage

Every slide has a place in space. {b}o{/} shows them all.
---
transition: cube

## Cube

The next slide is put on the side of a cube behind this one,
and the camera orbits round to it.

- `transition: cube`
- going backwards turns the other way
---
transition: flip
theme: sunset

## Flip

The slide turns over; the next one is on its back.
---
transition: fall
theme: ocean

## Fall

The old slide tips over towards you and fades away.
---
transition: zoom
theme: amber

## Zoom

The camera pulls far back, travels, and dives in again.
---
transition: fly
position: 0.4, 1.6, -1.5
rotation: -20, 25, 0
theme: matrix

## Anywhere

`position: x, y, z` (slide widths / heights) and
`rotation: x, y, z` (degrees) place any slide by hand.
---
transition: dissolve

## Flat transitions still work

Cell transitions such as `dissolve` are drawn into the slide itself,
so they combine freely with the 3D ones.
