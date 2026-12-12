Project Report
==============

A plain Markdown file, written for any Markdown viewer. It has no slide syntax at all: no deck
header, no slide breaks, no `:::` blocks. markdownslides should still show it as a slideshow.

## Goals

We set out to do three things this year:

1. Make the build *twice* as fast
2. Ship the **new** viewer
3. Write the documentation

* Bullets made with asterisks
+ and with plus signs
- and with dashes
    - nested four spaces deep

## Results

| Goal          | Status   | Notes                        |
|:--------------|:--------:|-----------------------------:|
| Faster build  | done     | 2.1x on the CI machines      |
| New viewer    | done     | released in **May**          |
| Documentation | ongoing  | see [the manual](manual.md)  |

***

The rule above is a plain Markdown horizontal rule.

## Code

Indented code:

    make -j8
    ./run --fast

A fenced block with a language:

```python
def greet(name):
    return f"Hello, {name}!"  # *not* emphasis, _not_ either
```

~~~
A tilde fence works too.
~~~

## Quotes and breaks

> Simplicity is prerequisite for reliability.
>
> — Edsger W. Dijkstra

A line that ends in two spaces  
breaks here, and one that ends in a backslash\
breaks here too.

Escaped characters stay as they are: \*not bold\*, 2 \* 3, a\_b, \# not a heading.

### A smaller heading

Inline `code`, ~~struck~~ text, a [link](https://example.com), an autolink <https://example.com>
and an image:

![A sunset](sunset.png)

#### Smallest heading used here

Every `#` and `##` heading starts a new slide; smaller headings stay on their slide.
