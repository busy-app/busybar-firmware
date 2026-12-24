# JavaScript Applications {#javascript-applications}

# Introduction

JavaScript applications are a locally-run form of [HTTP API](https://docs.busy.app/bar/dev/http-api) applications.
To achieve this, the @ref firmware includes a JavaScript [interpreter](https://jerryscript.net/) to run user scripts
and a set of standard and custom interfaces to be used by these scripts.

Additionally, the firmware is able to enumerate and list currently installed applications and display them
in the [APPS menu](https://docs.busy.app/bar/apps-and-integrations) for easy access.

# Quick start

To facilitate application development, [dedicated tooling](https://github.com/busy-app/busy-tools) is available.
New developers are advised to try it first, then return to this page for more information as needed.

# Application structure

## Applications directory

The firmware is looking for JavaScript applications in the `/ext/user_assets` directory on the EMMC storage.

Every subfolder in this directory will be searched for a valid application file structure.

## Application file structure

Every JavaScript application must implement the following basic file structure:

```
/ext/user_assets
└── org.author.example_app
    ├── appmeta
    │   ├── manifest.json
    │   ├── settings.json
    │   ├── icon_front_8x8.png
    │   └── icon_back_11x11.png
    │
    └── scripts
        └── main.js
```

The firmware will look for these hardcoded file names when looking for applications.

### Root directory

Required. The name must be at most 63 characters long and contain only lowercase ASCII letters and digits.

The only allowed special characters are: `_` (underscore), `-` (minus) and `.` (period). The name must contain at least two periods, i.e. at least three parts such as `app.author.example_app`. It cannot start or end with a period and cannot contain two consecutive periods.

To improve the name uniqueness, a reverse domain name scheme is recommended, but is not required.

### appmeta directory

Required. Contains the application metadata. See the table below for contents summary.

| File                  | Purpose                              | Required? |
| --------------------- | ------------------------------------ | :-------: |
| `manifest.json`       | Application manifest (see below)     | YES       |
| `settings.json`       | Application settings description     | NO [1]    |
| `icon_front_8x8.png`  | Icon to be shown in front display UI | NO [2]    |
| `icon_back_11x11.png` | Icon to be shown in back display UI  | NO [3]    |

- [1] If not present, it is assumed that the application does not have any settings.
- [2] Must be a 8x8px PNG colour image. If not present, a default icon will be used.
- [3] Must be a 11x11px PNG greyscale image. If not present, a default icon will be used.

### scripts directory

Required. Contains the JavaScript script files.

The `main.js` file is the application entry point and is required. Any number of additional `.js` files may be present if required.

### Additional directories

The root directory may also contain any number of additional directories. The maximum length of the full path is limited to 256 characters and is subject to the same character restrictions as the root directory name, with the addition of the directory separator `/` (forward slash).

It is recommended, but not required, to group the resource files necessary for the application to comprehensively named directories, e.g.

- `resources`, `data` -- any kind of resource files used by the application
- `images`, `graphics`, `gfx` -- graphic resources (such as icons or background images)
- `animations` -- self explanatory
- `sounds` -- self explanatory, etc.


## Manifest file

Application manifest file is a JSON file that describes all of the application's properties that are necessary to run it.

| Field            | Purpose                       | Required? | Default |
| ---------------- | ----------------------------- | :-------: | :-----: |
| `format_version` | File schema version           | YES [1]   | -       |
| `id`             | Unique application identifier | YES [2]   | -       |
| `name`           | Display name (shown in GUI)   | YES       | -       |
| `version`        | Application version (`x.y.z`) | YES       | -       |
| `api_version`    | Minimum HTTP API version      | YES [3]   | -       |
| `description`    | Free form description         | NO        | `""`    |
| `author`         | Application author            | NO        | `""`    |
| `heap_size_kib`  | Memory size for dynamic data  | NO  [4]   | `128`   |
| `debug`          | Hide if developer mode is off | NO        | `false` |

- [1] Defined by the firmware version. Currently equal to 1.
- [2] Must be the same as the root directory name.
- [3] Firmware only checks that the expected API version is not newer than the available version.
- [4] Increase if encountering "out of memory" errors. 512 KiB is the current maximum.

See @subpage javascript-applications-manifest-schema for the complete file format description.

## Settings file

Settings file is a JSON file that describes the settings relevant for the application.

An individual setting entry can be of one of the following types:

| Type          | Explanation                   |
| ------------- | ----------------------------- |
| `boolean`     | Boolean value (`true` or `false`) |
| `integer`     | Signed integer number         |
| `string`      | Arbitrary text string         |
| `enum`        | List of pre-defined options   |
| `color`       | Colour in `RGB` or `RGBA` format  |
| `time`        | Time in `HH:MM:SS` format     |
| `geolocation` | Geographic coordinates        |

An arbitrary number of settings is supported, each of which can be any of the supported types. Additionally,
settings can be grouped via the `group` directive, with a maximum of 4 nested levels.

The graphical interface for viewing and editing the settings is handled by the firmware, so the application
does not need to implement it by itself. However, not all settings types (namely, `string`, `color`, `time`
and `geolocation`) can be edited via @bsb graphical interface due to display and input limitations. Full editing capability is
available from the Web UI or programmaticaly via the HTTP API.

While running, the application only has the ability to read its settings via the `GET /api/apps/settings` HTTP request.

See @subpage javascript-applications-settings-schema for the complete file format description.

## HTTP Requests

Requests to the [HTTP API](https://docs.busy.app/bar/dev/http-api) are performed via the built-in `fetch` function.

It supports the same syntax as its regular counterpart from browsers with several limitations.
See [MDN](https://developer.mozilla.org/en-US/docs/Web/API/Window/fetch) for more info on the usage.

Applications must make requests to `http://localhost/api/...` in order to interact with the on-device web server.

Example snippet that outputs "Hello world!" on the front display:

```js
fetch("http://localhost/api/display/draw", {
    method: "POST",
    body: JSON.stringify({
        application_name: "app.hello.world",
        elements: [
            {
                id: "0",
                type: "text",
                x: 72 / 2,
                y: 16 / 2,
                align: "center",
                text: "Hello World!",
                font: "small"
            }
        ]
    })
});
```

For application isolation purposes, only the following API endpoints are accessible from within the applications:

| Endpoint             | Allowed method(s)           |
| -------------------- | :-------------------------: |
| `apps/settings`      | `GET` [1]                   |
| `display/brightness` | `GET`, `POST`               |
| `display/draw`       | `POST`, `DELETE`            |
| `audio/play`         | `POST`, `DELETE`            |
| `busy`               | `GET`, `PUT`                |
| `name`               | `GET`                       |
| `audio/volume`       | `GET`, `POST`               |
| `time`               | `GET`                       |
| `wifi/status`        | `GET`                       |
| `version`            | `GET`                       |
| `access`             | `GET`                       |
| `transport`          | `GET`                       |
| `status`             | `GET`                       |
| `status/device`      | `GET`                       |
| `status/firmware`    | `GET`                       |
| `status/system`      | `GET`                       |
| `status/power`       | `GET`                       |
| `storage`            | `GET`, `POST`, `DELETE` [2] |

- [1] The request is only allowed if the `app_id` request parameter matches the running application ID.
- [2] Requests made to Storage API from a JS application can only access application's sandboxed storage space mapped to `/ext/data`.

The `fetch` function can also be used to access remote HTTP(S) resources in the same manner, provided there is a working Wi-Fi connection.

## Input handling

Applications that need to react to user input must use the built-in `listen` function:

```js
const unbind = listen("input", inputHandler);

function inputHandler(event) {
    switch(event.key) {
        // Various handlers
    }
}

// Other logic

// Input not needed anymore
unbind();
```

The received `event` object will have the following properties:

| Property | Explanation                                  |
| -------- | -------------------------------------------- |
| `key`    | Name of the control that produced the event  |
| `action` | Type of the event that occurred              |
| `delta`  | For the encoder wheel only: number of clicks |

The `key` property may take one of the following values:

| Value     | Hardware control type   |
| --------- | ----------------------- |
| `encoder` | Encoder wheel           |
| `ok`      | Encoder button          |
| `start`   | Start/Stop (big button) |
| `back`    | Back button             |

The `action` property may take one of the following values:

| Value              | Explanation                           |
| ------------------ | ------------------------------------- |
| `press`            | Button was pressed [1]                |
| `release`          | Button was released [1]               |
| `short`            | Button was pressed shortly [1]        |
| `long`             | Button was held for a longer time [1] |
| `repeat`           | Button is being held continuously [1] |
| `clockwise`        | Rotated clockwise [2]                 |
| `counterclockwise` | Rotated counterclockwise [2]          |

- [1] Only for buttons
- [2] Only for encoder wheel

Additionally, if the `key` is equal to `encoder`, then an additional `delta` property will be present,
which represents the number of clicks that occurred (currently, only 1). The sign denotes rotation direction (negative is counterclockwise).

It is recommended that applications react to the `short` action as a normal button press and to `long` action as the long button press.
Raw `press` and `release` actions may be useful in games or other applications that need to track explicit press and release events.

See @subpage javascript-applications-input-event-schema for the complete event format description.

### Back button behaviour
A long press of the Back button is handled outside of the application and is used to force-quit from an application.

## Drawing surfaces

Applications that redraw often, such as games and animations, can draw on the displays directly with a drawing surface.
Unlike the `display/draw` HTTP request, which describes elements for the firmware to keep and render, a surface is
a picture that the application draws pixel by pixel with method calls and shows with `present()`:

```js
const surface = display.createSurface("front");

surface.clear();
surface.fillRect(0, 0, 10, 16, 0xFF8000);
surface.drawLine(12, 15, 71, 0, 0xFFFFFF);
surface.present();

// Surface not needed anymore
surface.destroy();
```

The `display.createSurface()` function takes the display name and returns a new surface that covers the part
of that display available to applications:

| Display | Size (`width` x `height`) | Colours     |
| ------- | :-----------------------: | ----------- |
| `front` | 72 x 16                   | Full colour |
| `back`  | 148 x 80 [1]              | Greyscale   |

- [1] The rightmost 12 columns of the back display are reserved for the status bar.

### Surface lifetime

- Only one surface per display can be open at a time.
- An open surface keeps the application running, in the same way as an input listener, until its `destroy()`
  method is called. Calling `destroy()` again does nothing, and other methods of a destroyed surface throw an error.
- If the application exits for any other reason, e.g. it is force-quit or its script throws an uncaught exception,
  its surfaces are destroyed automatically.
- Surface memory is reserved outside of the application heap and does not count towards `heap_size_kib`.
- Elements shown with the `display/draw` HTTP request hide the application's surfaces until they are cleared.

### Drawing

Drawing happens in frames: the changes become visible only when `present()` is called. The next frame starts from
the presented picture, so an application can redraw only the parts that change. Starting a frame with `clear()`,
or a `fillRect()` that covers the whole surface, is the fastest way to redraw everything.

| Method                                                | Action                                                            |
| ----------------------------------------------------- | ----------------------------------------------------------------- |
| `clear(color)`                                        | Fill the whole surface with `color` (black if omitted)            |
| `setPixel(x, y, color)`                               | Set a single pixel                                                |
| `fillRect(x, y, width, height, color)`                | Fill a rectangle                                                  |
| `strokeRect(x, y, width, height, color)`              | Draw a 1 pixel wide outline of the same area as `fillRect()`      |
| `fillRoundRect(x, y, width, height, radius, color)`   | Fill a rectangle with rounded corners (see below)                 |
| `strokeRoundRect(x, y, width, height, radius, color)` | Draw a 1 pixel wide outline of the same area as `fillRoundRect()` |
| `fillCircle(x, y, radius, color)`                     | Fill a circle around the pixel at `x`, `y` (see below)            |
| `strokeCircle(x, y, radius, color)`                   | Draw a 1 pixel wide outline of the same area as `fillCircle()`    |
| `drawLine(x0, y0, x1, y1, color)`                     | Draw a 1 pixel wide line, including both end points               |
| `putPixels(x, y, width, height, data)`                | Draw a block of pixels from an array of colours                   |
| `drawImage(image, x, y)`                              | Draw an image loaded with `display.loadImage()` (see below)       |
| `drawText(text, x, y, font, color)`                   | Draw a line of text (see below)                                   |
| `clip(x, y, width, height)`                           | Get a surface that draws only inside a rectangle (see below)      |
| `present()`                                           | Show the frame drawn since the last `present()` call              |
| `destroy()`                                           | Remove the surface from the display                               |

- Coordinates are in pixels, with the origin at the top left corner. Fractional values are rounded down.
- A rectangle covers the pixels from `x` to `x + width - 1` and from `y` to `y + height - 1`.
  A negative `width` or `height` extends the rectangle to the left or upwards.
  With fractional values, both edges of the rectangle, `x` and `x + width`, are rounded down:
  `fillRect(0.6, 0, 0.6, 1)` fills pixel 0, while `fillRect(0.2, 0, 0.6, 1)` fills nothing.
- Drawing outside of the surface is allowed: only the part that falls inside is drawn.
- Colours are numbers in the `0xRRGGBB` format. The back display shows their brightness, so the same colour values
  work on both displays.
- Every drawing method takes an optional opacity as its last argument (see [Opacity](#opacity) below).

### Rounded rectangles

`fillRoundRect()` and `strokeRoundRect()` take the same rectangle as `fillRect()`, followed by the corner `radius`
in pixels. The corners are drawn pixel by pixel, without smoothing, so that each radius gives a distinct, predictable
shape on a small display:

```js
const surface = display.createSurface("front");

surface.clear();
surface.fillRoundRect(0, 0, 30, 16, 4, 0x2060FF);
surface.strokeRoundRect(34, 0, 38, 16, 7, 0xFFFFFF);
surface.present();
```

- Each corner is a quarter of a circle that is `2 * radius + 1` pixels across and has a pixel at its center: the
  circle of the midpoint circle algorithm. A square of that size, such as `fillRoundRect(0, 0, 7, 7, 3, color)`,
  is that circle.
- Without smoothing, a small radius gives a bevelled corner rather than a round one. Up to radius 6, the circle
  steps one pixel sideways per row, so the corner looks cut at 45 degrees. Corners start to look round from about
  radius 8. A 16 pixel high shape on the front display takes radius 7 at most, so its corners always look bevelled.
- A fractional radius is rounded to the nearest whole number. Radius `0` draws the same pixels as `fillRect()` and
  `strokeRect()`.
- A radius too large for the rectangle is reduced to the largest that fits: `(side - 1) / 2` of the shorter side,
  rounded down. A large radius therefore gives a pill shape. A side with an even number of pixels keeps a straight
  part of 2 pixels between its corners: the largest radius for a 16 pixel high rectangle is 7.
- A negative radius throws a `RangeError`.

### Circles

`fillCircle(x, y, radius, color)` and `strokeCircle(x, y, radius, color)` draw the circle of a rounded rectangle
around the pixel at `x`, `y`: `fillCircle(x, y, r, color)` draws the same pixels as
`fillRoundRect(x - r, y - r, 2 * r + 1, 2 * r + 1, r, color)`.

```js
const surface = display.createSurface("front");

surface.clear();
surface.fillCircle(8, 7, 6, 0xFFC020);
surface.strokeCircle(30, 7, 6, 0xFFFFFF);
surface.present();
```

- The center is rounded down like any point, and the radius is rounded and checked like the one of
  `fillRoundRect()`. A circle is always `2 * radius + 1` pixels across: an odd number. For a shape with an even
  size, such as one 16 pixels high on the front display, use `fillRoundRect(0, 0, 16, 16, 8, color)`: its radius is
  reduced to 7, leaving a straight part of 2 pixels on every side.
- Small circles are drawn without smoothing like the corners of rounded rectangles: up to radius 6 they look like
  octagons.

### Drawing blocks of pixels

`putPixels()` draws `width` × `height` pixels at once, with the top left one at (`x`, `y`). `data` holds their colours
row by row: the pixel in column `c` of row `r` takes `data[r * width + c]`. It is the fastest way to draw many pixels
that each have their own colour, such as a whole frame of a game, an image or the rows that changed:

```js
const surface = display.createSurface("front");
const frame = new Uint32Array(surface.width * surface.height);

frame.fill(0x000080);
frame[5 * surface.width + 10] = 0xFFFF00;
surface.putPixels(0, 0, surface.width, surface.height, frame);
surface.present();
```

- `data` is a `Uint32Array` or a plain array of numbers, with at least `width * height` elements. Further elements
  are ignored.
- `width` and `height` are positive integers. Fractional `x` and `y` are rounded down.
- A `Uint32Array` is several times faster than a plain array, but writing its elements from JavaScript is slower.
  For a block redrawn from scratch every frame, prefer a `Uint32Array`. An application that keeps its picture in
  plain arrays can pass them as they are, for example one row per call.
- A `Uint32Array` is checked before anything is drawn. A plain array is checked as it is drawn: if one of its
  elements is not a valid colour, the pixels before it may already have been drawn.

### Images

`display.loadImage()` loads an image file and returns an image that can be drawn on any surface, as many times as
needed:

```js
const surface = display.createSurface("front");
const icon = display.loadImage("images/icon.png");
const check = display.loadImage("stock:shared/checkmark_front_8x8.image");

surface.clear();
surface.drawImage(icon, 0, 0);
surface.drawImage(check, icon.width + 2, 4);
surface.present();
```

- The path is relative to the application root directory, e.g. `images/icon.png` loads
  `/ext/user_assets/<application id>/images/icon.png`. It must not start with `/` or contain `..`.
- A path in the form `stock:shared/<file name>` loads a firmware image, e.g. `stock:shared/checkmark_front_8x8.image`.
  The part after `stock:` is the same as the `stock_path` element property of the `display/draw` HTTP request,
  including the file extension. Unlike `stock_path`, where everything before the last `/` is ignored, the path must
  start with `shared/` and must not contain further subdirectories.
- Supported formats are PNG and the LVGL binary images (`.image` files) in the indexed (`I1`, `I2`, `I4`, `I8`) and
  `ARGB8888` colour formats.
- `loadImage()` returns when the image is ready to be drawn and throws an error if it cannot be loaded. It takes from
  about 3 ms for a small image to about 60 ms for a PNG covering the whole back display, so load images in advance,
  e.g. when the application starts, rather than in every frame.
- The image has `width` and `height` properties, in pixels.
- An image is kept in memory as long as the application references it, and freed by the garbage collector
  afterwards. The memory for loaded images is limited to 128 KiB per application, 4 bytes per pixel, e.g. 28
  images of 72 x 16 pixels. It is reserved outside of the application heap and does not count towards
  `heap_size_kib`.

Images are drawn with their transparency: transparent pixels keep what was drawn below them and semi-transparent
ones are mixed with it. The back display shows the brightness of the image. Images are not scaled. Two forms of
`drawImage()` are available:

| Method                                                             | Action                                                                                            |
| ------------------------------------------------------------------ | ------------------------------------------------------------------------------------------------- |
| `drawImage(image, x, y)`                                           | Draw the whole image with its top left pixel at (`x`, `y`)                                        |
| `drawImage(image, sx, sy, sWidth, sHeight, x, y, width, height)`  | Draw the `sWidth` x `sHeight` part of the image starting at (`sx`, `sy`) with its top left pixel at (`x`, `y`) |

- Fractional `x` and `y` are rounded down.
- `sx`, `sy`, `sWidth` and `sHeight` are integers, with `sWidth` and `sHeight` not negative. `width` and `height`
  must be equal to `sWidth` and `sHeight`, since scaling is not supported.
- The part of the source rectangle outside of the image is not drawn, and the rest stays in place: drawing a single
  frame from a sprite sheet is safe even at its edges.

### Text

`drawText(text, x, y, font, color)` draws one line of text, with the top left corner of the line at (`x`, `y`).
`display.measureText(text, font)` returns the size of the same text without drawing it, which is enough to align,
centre, wrap or scroll text in the application:

```js
const surface = display.createSurface("front");
const label = "12:30";
const size = display.measureText(label, "bold");
const x = Math.floor((surface.width - size.width) / 2);
const y = Math.floor((surface.height - size.height) / 2);

surface.clear();
surface.drawText(label, x, y, "bold", 0xFFFFFF);
surface.present();
```

- `font` is one of the font names of the `display/draw` HTTP request: `tiny`, `small`, `normal`, `condensed`,
  `bold`, `large`, `extra_large`, `global` and `superscript`. The text looks the same as a `text` element of that
  request drawn at the same position.
- `text` is a string of at most 1024 bytes in UTF-8. Characters that the font does not have are drawn as a box.
  Control characters, including `\n`, are not drawn and take no space: to draw several lines, call `drawText()`
  for each of them.
- Fractional `x` and `y` are rounded down. To limit the text to a width, e.g. to scroll it in a box, draw it through
  a clip (see below).
- `measureText()` returns an object with the following properties, in pixels:

| Property   | Meaning                                                                                            |
| ---------- | -------------------------------------------------------------------------------------------------- |
| `width`    | Width of the text: the distance from `x` to where the next character would be drawn               |
| `height`   | Line height of the font                                                                            |
| `baseline` | Distance from the top of the line to the baseline of the font                                      |
| `inkTop`   | Distance from the top of the line to the highest pixel this text draws, `0` if it draws none       |

- A font is loaded the first time an application uses it, and stays loaded until the application exits. Most fonts
  take a few kilobytes, while `global`, the font with the most characters, takes about 390 KB. Its memory is not
  counted towards `heap_size_kib`.

### Clipping

`clip(x, y, width, height)` returns a surface that draws on the same picture, but changes only the pixels inside
a rectangle. It has every method of the surface, and takes the same coordinates: a clip only limits where drawing
lands, it does not move it. This scrolls a title inside a box, cutting it at the edges of the box:

```js
const surface = display.createSurface("front");
const box = surface.clip(4, 4, 40, 8);
let offset = 0;

setInterval(() => {
    surface.clear();
    surface.strokeRect(3, 3, 42, 10, 0x808080);
    box.drawText("A title too long for its box", 4 - offset, 4, "small", 0xFFFFFF);
    surface.present();
    offset = (offset + 1) % 140;
}, 50);
```

- The rectangle is rounded like the one of `fillRect()` and limited to the surface, or to the clip that `clip()`
  is called on: a clip of a clip draws only where both allow. A rectangle outside of the surface gives a clip that
  draws nothing.
- Every surface has `x`, `y`, `width` and `height` properties: the rectangle it draws in, after these limits.
  They are `0`, `0` and the display size for the surface itself.
- `clear()` fills the clip. Drawing through a clip never overwrites the whole surface, so a frame that starts with
  a clip first copies the presented picture: start a full redraw with `clear()` on the surface itself.
- `present()` shows the whole frame, drawn through the surface or any of its clips.
- `destroy()` on a clip only makes that clip unusable. Destroying the surface makes all of its clips unusable,
  and a clip never draws on a surface created later. Clips do not keep the application running.

### Opacity

Every drawing method, `clear()`, `setPixel()`, `fillRect()`, `strokeRect()`, `fillRoundRect()`, `strokeRoundRect()`,
`fillCircle()`, `strokeCircle()`, `drawLine()`, `putPixels()`, `drawImage()` and `drawText()`, takes an optional
`opacity` after its other arguments: a number from `0` (transparent, nothing changes) to `1` (opaque, the default).
What is drawn is mixed with the pixels underneath in proportion:

```js
const surface = display.createSurface("front");

surface.clear(0x000080);
surface.fillRect(0, 0, 36, 16, 0xFF0000);
surface.fillRect(18, 0, 36, 16, 0xFFFF00, 0.5);
surface.drawText("Hint", 58, 4, "small", 0xFFFFFF, 0.6);
surface.present();
```

- Leaving `opacity` out, or passing `undefined`, draws opaque.
- `drawImage()` takes it as the 4th argument of the short form and the 10th of the long one, and multiplies the
  transparency of the image by it.
- `clear()` with an opacity mixes the colour over the whole surface or clip. Called at the start of every frame,
  `clear(0x000000, 0.3)` fades out what was drawn before instead of erasing it, and leaves a trail behind moving
  objects. `clear(undefined, 0.3)` does the same with the default black.
- Drawing that is not opaque never overwrites the whole surface, so it does not let a frame skip copying the
  presented picture (see [Drawing](#drawing)).

### Errors

| Error type   | Reason                                                                                                                                                                                                         |
| ------------ | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `TypeError`  | Wrong display name, missing argument, wrong number of `drawImage()` arguments, an argument of a wrong type, `NaN` or infinity, an image not returned by `loadImage()`, an image path that is not allowed, or an unknown font name |
| `RangeError` | Colour outside of `0x000000`-`0xFFFFFF`, opacity outside of `0`-`1`, a negative radius, block size not a positive integer, `data` shorter than the block, an image source rectangle that is not made of integers or is scaled, the image memory limit reached, text longer than 1024 bytes, or not enough memory for a new surface, an image or a font |
| `Error`      | A surface is already open on the display, the surface is destroyed, the image file is not found, it is not a valid image in a supported format, or a font fails to load                                     |

@page javascript-applications-manifest-schema Appendix 1: Manifest File Schema

```json
{
    "$schema": "https://json-schema.org/draft/2020-12/schema",
    "type": "object",
    "properties": {
        "format_version": {
            "type": "number",
            "description": "Manifest file format version"
        },
        "id": {
            "type": "string",
            "minLength": 5,
            "maxLength": 63,
            "pattern": "^[a-z0-9_-]+(\\.[a-z0-9_-]+){2,}$",
            "description": "Unique application ID (must match the root directory name)"
        },
        "name": {
            "type": "string",
            "description": "Display name to be shown in the UI"
        },
        "version": {
            "type": "string",
            "pattern": "^[0-9]+\.[0-9]+\.[0-9]+$",
            "description": "Application version"
        },
        "api_version": {
            "type": "string",
            "pattern": "^[0-9]+\.[0-9]+\.[0-9]+$",
            "description": "Minimum required HTTP API version"
        },
        "description": {
            "type": "string",
            "default": "",
            "description": "Free form application description"
        },
        "author": {
            "type": "string",
            "default": "",
            "description": "Application author (individual, company, etc.)"
        },
        "heap_size_kib": {
            "type": "number",
            "minimum": 1,
            "maximum": 512,
            "default": 128,
            "description": "The amount of memory reserved for application heap, in KiB"
        },
        "debug": {
            "type": "boolean",
            "default": false,
            "description": "If true, display in UI only when developer mode is enabled"
        }
    },
    "required": [
        "format_version",
        "id",
        "name",
        "version",
        "api_version"
    ]
}
```

@page javascript-applications-settings-schema Appendix 2: Settings File Schema

```json
{
    "$schema": "https://json-schema.org/draft/2020-12/schema",
    "type": "object",
    "properties": {
        "format_version": {
            "type": "number",
            "const": 1,
            "description": "Settings file format version"
        },
        "version": {
            "type": "integer",
            "minimum": 1,
            "description": "Settings schema version (bump to discard previously stored values)"
        },
        "fields": {
            "$ref": "#/$defs/fields",
            "description": "List of settings entries"
        }
    },
    "required": [
        "format_version",
        "version",
        "fields"
    ],
    "$defs": {
        "fields": {
            "type": "object",
            "minProperties": 1,
            "propertyNames": {
                "pattern": "^[a-z][a-z0-9_]*$"
            },
            "additionalProperties": {
                "$ref": "#/$defs/node"
            },
            "description": "Map of settings entries, keyed by the entry ID (must be unique on the same level)"
        },
        "node": {
            "type": "object",
            "properties": {
                "type": {
                    "enum": ["boolean", "integer", "string", "enum", "color", "time", "geolocation", "group"],
                    "description": "Entry type"
                },
                "label": {
                    "type": "string",
                    "description": "Display name to be shown in the UI"
                },
                "description": {
                    "type": "string",
                    "description": "Help text to be shown in the UI"
                }
            },
            "required": [
                "type",
                "label"
            ],
            "oneOf": [
                { "$ref": "#/$defs/boolean" },
                { "$ref": "#/$defs/integer" },
                { "$ref": "#/$defs/string" },
                { "$ref": "#/$defs/enum" },
                { "$ref": "#/$defs/color" },
                { "$ref": "#/$defs/time" },
                { "$ref": "#/$defs/geolocation" },
                { "$ref": "#/$defs/group" }
            ]
        },
        "boolean": {
            "properties": {
                "type": { "const": "boolean" },
                "default": {
                    "type": "boolean",
                    "description": "Default value"
                }
            },
            "required": ["default"]
        },
        "integer": {
            "properties": {
                "type": { "const": "integer" },
                "default": {
                    "type": "integer",
                    "minimum": -2147483648,
                    "maximum": 2147483647,
                    "description": "Default value (must be within [min, max])"
                },
                "min": {
                    "type": "integer",
                    "minimum": -2147483648,
                    "maximum": 2147483647,
                    "default": -2147483648,
                    "description": "Minimum allowed value, inclusive (must not exceed max)"
                },
                "max": {
                    "type": "integer",
                    "minimum": -2147483648,
                    "maximum": 2147483647,
                    "default": 2147483647,
                    "description": "Maximum allowed value, inclusive"
                },
                "step": {
                    "type": "integer",
                    "minimum": 1,
                    "default": 1,
                    "description": "Value increment in the UI"
                }
            },
            "required": ["default"]
        },
        "string": {
            "properties": {
                "type": { "const": "string" },
                "default": {
                    "type": "string",
                    "description": "Default value (length must be within [min_length, max_length])"
                },
                "min_length": {
                    "type": "integer",
                    "minimum": 0,
                    "maximum": 255,
                    "default": 0,
                    "description": "Minimum value length in bytes (must not exceed max_length)"
                },
                "max_length": {
                    "type": "integer",
                    "minimum": 0,
                    "maximum": 255,
                    "default": 64,
                    "description": "Maximum value length in bytes"
                },
                "sensitive": {
                    "type": "boolean",
                    "default": false,
                    "description": "If true, mask the value in the UI"
                }
            },
            "required": ["default"]
        },
        "enum": {
            "properties": {
                "type": { "const": "enum" },
                "default": {
                    "type": "string",
                    "description": "Default value (must match one of the option values)"
                },
                "options": {
                    "type": "array",
                    "minItems": 1,
                    "maxItems": 32,
                    "items": {
                        "type": "object",
                        "properties": {
                            "value": {
                                "type": "string",
                                "description": "Option value to be stored (must be unique within the options)"
                            },
                            "label": {
                                "type": "string",
                                "description": "Option name to be shown in the UI"
                            }
                        },
                        "required": ["value", "label"]
                    },
                    "description": "List of available options"
                }
            },
            "required": ["default", "options"]
        },
        "color": {
            "properties": {
                "type": { "const": "color" },
                "default": {
                    "type": "string",
                    "pattern": "^#[0-9A-Fa-f]{6}([0-9A-Fa-f]{2})?$",
                    "description": "Default value in #RRGGBB or #RRGGBBAA format (#RRGGBB is fully opaque)"
                }
            },
            "required": ["default"]
        },
        "time": {
            "properties": {
                "type": { "const": "time" },
                "default": {
                    "type": "string",
                    "pattern": "^([01][0-9]|2[0-3]):[0-5][0-9](:[0-5][0-9])?$",
                    "description": "Default value in HH:MM or HH:MM:SS format"
                }
            },
            "required": ["default"]
        },
        "geolocation": {
            "properties": {
                "type": { "const": "geolocation" },
                "default": {
                    "type": "object",
                    "properties": {
                        "mode": {
                            "enum": ["auto", "fixed"],
                            "description": "Location source: determined by the device (auto) or explicit coordinates (fixed)"
                        },
                        "name": {
                            "type": "string",
                            "minLength": 1,
                            "maxLength": 128,
                            "description": "Location name to be shown in the UI (1 to 128 bytes)"
                        },
                        "lat": {
                            "type": "number",
                            "minimum": -90,
                            "maximum": 90,
                            "description": "Latitude in degrees (fixed mode only)"
                        },
                        "lon": {
                            "type": "number",
                            "minimum": -180,
                            "maximum": 180,
                            "description": "Longitude in degrees (fixed mode only)"
                        }
                    },
                    "required": ["mode", "name"],
                    "oneOf": [
                        {
                            "properties": { "mode": { "const": "auto" } },
                            "not": { "anyOf": [{ "required": ["lat"] }, { "required": ["lon"] }] }
                        },
                        {
                            "properties": { "mode": { "const": "fixed" } },
                            "required": ["lat", "lon"]
                        }
                    ],
                    "description": "Default value"
                }
            },
            "required": ["default"]
        },
        "group": {
            "properties": {
                "type": { "const": "group" },
                "fields": {
                    "$ref": "#/$defs/fields",
                    "description": "List of nested settings entries (groups can be nested up to 4 levels deep)"
                }
            },
            "required": ["fields"]
        }
    }
}
```

@page javascript-applications-input-event-schema Appendix 3: Input Event Schema

```json
{
    "$schema": "https://json-schema.org/draft/2020-12/schema",
    "type": "object",
    "properties": {
        "key": {
            "type": "string",
            "enum": ["encoder", "ok", "start", "back"],
            "description": "Name of the control that produced the event"
        },
        "action": {
            "type": "string",
            "enum": ["press", "release", "short", "long", "repeat", "clockwise", "counterclockwise"],
            "description": "Type of the event that occurred"
        },
        "delta": {
            "type": "integer",
            "description": "For the encoder wheel only: number of clicks (negative is counterclockwise)"
        }
    },
    "required": ["key", "action"],
    "oneOf": [
        { "$ref": "#/$defs/button" },
        { "$ref": "#/$defs/encoder" }
    ],
    "$defs": {
        "button": {
            "properties": {
                "key": { "enum": ["ok", "start", "back"] },
                "action": { "enum": ["press", "release", "short", "long", "repeat"] }
            },
            "not": { "required": ["delta"] },
            "if": {
                "properties": { "key": { "const": "back" } }
            },
            "then": {
                "properties": { "action": { "not": { "const": "long" } } }
            }
        },
        "encoder": {
            "properties": {
                "key": { "const": "encoder" },
                "action": { "enum": ["clockwise", "counterclockwise"] }
            },
            "required": ["delta"],
            "if": {
                "properties": { "action": { "const": "clockwise" } }
            },
            "then": {
                "properties": { "delta": { "const": 1 } }
            },
            "else": {
                "properties": { "delta": { "const": -1 } }
            }
        }
    }
}
```
