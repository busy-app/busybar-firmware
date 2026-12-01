# File Formats {#file_formats}

The BUSY Bar uses a number of custom file formats. This page describes them in
detail, as well as provides rationale for inventing these formats as opposed to
using already established ones.

## Animations (`.anim`)

### Features
  - Color modes:
    - True color (24-bit RGB)
    - True color with alpha (32-bit RGBA)
    - 16-level grayscale (4-bit)
  - Efficient both intra- and interframe encoding for low-resource devices
  - Named sections (ranges of frame numbers)

### Why invent this?
None of the preexisting public bitmap animation formats support what we call
"sections", i.e. named ranges of frame numbers. They are used all over the
place in the BUSY Bar, mostly in animated menus. Ever seen the "START / SETUP"
one in BUSY, CUSTOM and APPS modes? Those are actually animations with 4
sections:
  - two for when each of the options is resting while selected (`item-0`, `item-1`);
  - another two for the transitions between them (`transition-0-to-1`, `transition-1-to-0`).

If we went with any one of the preexisting formats, we would have to store the
metadata for frame ranges that correspond to these sections somewhere else. By
inventing our own format, we can consolidate this data into one file.

This also comes with other niceties: we can precisely control the tradeoff
between CPU usage during decoding (a limited resource), storage space usage
(also a limited resource), and decoder code size (also a limited resource).

Nevertheless, this format was assigned the codename `bicycle` (as in "to invent
a bicycle"), which is present in the signature.

| Format    | Deficiencies                                                 |
|-----------|--------------------------------------------------------------|
| GIF       | No section support. No true color support. Size inefficient. |
| APNG      | No section support. Large decoder code size.                 |
| WebP      | No section support. Large decoder code size.                 |
| AVIF      | No section support. Prohibitively large code size.           |
| Lottie    | Vector format - large CPU usage and decoder code size.       |
| bicycle   | Custom solution. Larger-than-ideal decoder code size.        |

### Format description
For precise up-to-date description of file data structures, read
`lib/anim_file/anim_file_format.h`. What's given here is a brief overview to
ease your dive into the aforementioned file.

#### Buffers
Buffers are variants of one frame, encoded to various degrees. The encoder
always starts with a `BGRA8888` image that it needs to turn into a blob that has
the smallest possible size within the limits of this specification. The decoder
starts with this blob (which could be in any of the 6 format combinations), then
possibly apply complicated subpixel math to it for smooth movement, then always
spit out a `BGRA8888` image that LVGL can accept directly.

Firstly, we have two screens with different color capabilities. The front
screen can display true color (24bpp), whereas the back one can only display
4-bit grayscale. Right off the bat, we can pack two pixels of an image for the
back display into one byte. This variant of the image is called the "Packed"
buffer. This "packing" operation is controlled by the file-wide color format
setting.

Then, long runs of equal pixels can be compressed using "run-length" encoding.
In the byte stream of an "Encoded" buffer, it places two main markers: "the
following is a run of N different pixels that I can't summarize", or "the
following one pixel should be replicated N times". N can never be more than 127
in either case.

Optionally, the "Encoded" buffer may be produced using a [QOI (Quite Okay Image)](https://qoiformat.org/qoi-specification.pdf)-like
encoding. In addition to detecting and compressing runs of equal pixels, it can
ask the decoder to recall and reproduce a previous pixel based on a hash of its
value, or repeat the last pixel with slight modifications. The original inventor
claims this compression performs just as well as PNG, but does so significantly
faster, so that's why we use it. There's only one difference: we leave out the
header and footer of the original format specification, as all the required
information is contained in our own headers and there's no need to duplicate it.

The encoder thus follows a simple procedure to encode any single frame:
  - "FullColor" buffer: Start with a single `BGRA8888` frame to encode.
  - "Dispersed" buffer: ignore for now, it will be explained in the "Masking"
    section below.
  - "Packed" buffer: If the requested color format is different (e.g. `BGR888`
    or `Gray4`), pack pixels: discard the alpha channel, or place two pixels in
    one byte respectively.
  - "Encoded" buffer: Always try to encode the "Packed" buffer using RLE and QOI
    encoding, then choose the one that uses the least bytes. Raw (no encoding)
    is also considered - sometimes those encoders produce more bytes than the
    original image.

The decoder pipeline is the same, but in reverse and with a twist at the end:
  - "Encoded" buffer: Start with a byte stream from the encoder.
  - "Packed" buffer: If the the encoder chose RLE for this frame, apply
    run-length decoding.
  - "FullColor" buffer: If the file-wide color format field differs from `BGRA8888`,
    unpack each pixel: either insert a fully opaque alpha channel (for `BGR888`)
    or extend the grayscale channel to R, G and B channels (for `Gray4`).
  - "Dispersed" buffer: again, skip for now.
  - "Cut" buffer: The application would sometimes request to move the
    animation around the screen. We use LVGL, which is perfectly capable of
    handling translation of widgets. Except, it can't do sub-pixel translation:
    all coordinates are integers. We had to invent something to support this
    functionality. As it turned out, thinking about this operation in terms of
    moving a "cutout" of a source "sheet" is easier from an implementation
    standpoint. Anyway, if this convoluted operation was requested, its result
    gets put in this buffer.

#### Masking
In addition to *intra*frame compression, this format also only stores those
pixels that have changed from one frame to another, which is a form of
*inter*frame compression.

Consider the following sequence of four 5x5 frames:
```
.....  ..+..  ..+..  ..+..
.....  .+++.  .+-+.  .+-+.
.....  ..+..  ..+..  ..+..
```

The period, plus and minus signs represent different colors for simplicity.
On frame 1, only 5 of the pixels have changed. On frame 2, only one pixel
changes. Frame 3 is completely identical to frame 2. It would be nice if we
could only store this difference.

We do this using a binary mask. If a pixel changes, it gets assigned a `1` bit.
If it stays the same, it gets assigned a `0`. Our sequence of masks will thus
look like this:
```
11111  00100  00000  00000
11111  01110  00100  00000
11111  00100  00000  00000
```

The 2-dimensional mask for each frame gets flattened into a single string of bits:
```
111111111111111
001000111000100
000000010000000
000000000000000
```

It then gets compressed using basic RLE:
```
15x 1
2x 0;  1x 1;  3x 0;  3x 1;  3x 0;  1x 1;  2x 0
7x 0;  1x 1;  7x 0
15x 0
```

Now, because a binary state can only ever flip in one direction, there's no use
encoding the bit that the state flipped to; we only encode the initial state and
the run lengths, leaving all subsequent state values:
```
(initial 1) 15
(initial 0) 2; 1; 3; 3; 3; 1; 2
(initial 0) 7; 1; 7
(initial 0) 15
```

We store the run lengths in one of two ways: using 3 bits for runs of up to 6
pixels; or a 3-bit `111` token followed by an 8-bit length. If the run length
exceeds 255 (max of 8 bits), an intermediary 0-length run is stuffed. Our
example gets encoded as:
```
(mode: all 1s)
(mode: initial 0) 010 001 011 011 011 001 010
(mode: initial 0) 111 00000111 001 111 00000111
(mode: all 0s)
```

Well, that's bad. We "compressed" 15 of our original bits into 21-24 bits. When
that happens, the encoder chooses to insert a plain bitstring; but in practice,
this compression works really well for our real-world animations.

But what do we do with this information? Well, the *inter*frame encoder doesn't
even provide pixels that haven't changed to the *intra*frame encoder for RLE or
QOI compression. From its viewpoint, frame 0 contains 15 pixels, frame 1
contains 5, frame 2 contains 1, and it doesn't even know about frame 3.
Likewise, the *intra*frame *de*coder knows to expect all 15, only 5, or only 2
out of each frame respectively. The mask specifies both the number of encoded
pixels and places where to put them.

This operation of putting pixels at specific places in the image whens
decompressing is called "dispersion", and the resulting buffer is called
"Dispersed". It sits between "FullColor" and "Cut" buffers.

#### Sections
Sections are simply named ranges of frame indices.

If the start of a section happens to land on a frame that uses interframe
encoding, the decoder has to rewind and quickly re-render all frames leading up
to the start point when switching to it, which is a logically complex operation.

To avoid this, the encoder simply forces all frames that happen to be the start
of a section to not use interframe encoding. The overhead caused by this forcing
of keyframes was deemed acceptable for our use case, as we only use very few
sections.

#### Detailed definitions
See `lib/anim_file/anim_file_format.h`.

## Images (`.image`)

We use bitmap images in the LVGL format. For its description, refer to
[official documentation](https://lvgl.io/docs/open/9.0/overview/image).
