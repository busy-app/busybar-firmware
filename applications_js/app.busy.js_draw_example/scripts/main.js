// Drawing surfaces, one feature per screen. START shows the next screen, BACK quits.
// The front display shows the example, the back display says what it demonstrates.

const WHITE = 0xFFFFFF;
const GRAY = 0x909090;
const NAVY = 0x102040;

// A surface covers one display: "front" is 72 x 16 in colour, "back" is 148 x 80 in greyscale.
// Colours are 0xRRGGBB numbers, the back display shows their brightness.
const front = display.createSurface("front");
const back = display.createSurface("back");

// Load images once, in advance: loading takes a few milliseconds, drawing is fast.
const balls = display.loadImage("images/balls_24x8.png");
const checkmark = display.loadImage("stock:shared/checkmark_front_8x8.image");

const SCREENS = [
    { title: "setPixel()", note: ["One pixel", "at a time"], draw: drawPixels },
    { title: "fillRect()", note: ["Solid", "rectangles"], draw: drawFills },
    { title: "strokeRect()", note: ["Rectangle", "outlines"], draw: drawOutlines },
    { title: "fillRoundRect()", note: ["and fillCircle():", "round shapes"], draw: drawRounded },
    { title: "drawLine()", note: ["Lines between", "two points"], draw: drawLines },
    { title: "putPixels()", note: ["Many pixels", "at once"], draw: drawPixelBlock },
    { title: "drawImage()", note: ["Images and", "parts of them"], draw: drawImages },
    { title: "drawText()", note: ["Text in", "any font"], draw: drawTexts },
    { title: "Opacity", note: ["Optional last", "argument: 0 to 1"], draw: drawOpacity },
    { title: "clip()", note: ["Draw inside", "an area only"], draw: drawClip, animated: true },
];

const FRAME_MS = 40;

let current = 0;
let shownAt = 0;
let timer = undefined;

const unbind = listen("input", function (event) {
    if (event.action !== "short") {
        return;
    }
    if (event.key === "start") {
        show((current + 1) % SCREENS.length);
    } else if (event.key === "back") {
        quit();
    }
});

show(0);

function show(index) {
    current = index;
    shownAt = Date.now();

    clearInterval(timer);
    timer = undefined;
    if (SCREENS[current].animated) {
        timer = setInterval(drawFront, FRAME_MS);
    }

    drawBack();
    drawFront();
}

function drawFront() {
    SCREENS[current].draw(front, Date.now() - shownAt);
    // Nothing drawn is visible until present() shows the whole frame at once.
    front.present();
}

function drawBack() {
    const screen = SCREENS[current];
    const lines = [screen.title].concat(screen.note);
    const fonts = ["bold", "large", "large"];
    const colors = [WHITE, GRAY, GRAY];
    const gap = 4;

    back.clear();
    let y = 16;
    for (let i = 0; i < lines.length; i++) {
        // measureText() gives the size of a text without drawing it, here to centre each line.
        const size = display.measureText(lines[i], fonts[i]);
        back.drawText(lines[i], Math.floor((back.width - size.width) / 2), y, fonts[i], colors[i]);
        y += size.height + gap;
    }
    back.present();
}

function quit() {
    clearInterval(timer);
    // The surfaces and the input listener keep the app running until they are gone.
    front.destroy();
    back.destroy();
    unbind();
}

// setPixel(x, y, color): x and y count from the top left corner.
function drawPixels(s) {
    const HEART = [
        ".##.##.",
        "#######",
        "#######",
        ".#####.",
        "..###..",
        "...#...",
    ];
    const colors = [0xFF4040, 0xFFA020, 0xFFE040, 0x40E060];

    s.clear();
    for (let i = 0; i < colors.length; i++) {
        const left = 7 + i * 16;
        for (let row = 0; row < HEART.length; row++) {
            for (let column = 0; column < HEART[row].length; column++) {
                if (HEART[row][column] === "#") {
                    s.setPixel(left + column, 5 + row, colors[i]);
                }
            }
        }
    }
}

// fillRect(x, y, width, height, color) fills a rectangle, clear(color) fills the whole surface.
function drawFills(s) {
    const heights = [4, 7, 5, 10, 8, 12, 14];

    s.clear(NAVY);
    for (let i = 0; i < heights.length; i++) {
        const color = i === heights.length - 1 ? 0xFFC020 : 0x3080FF;
        s.fillRect(8 + i * 8, 15 - heights[i], 6, heights[i], color);
    }
}

// strokeRect(x, y, width, height, color) outlines the same pixels that fillRect() would fill.
function drawOutlines(s) {
    s.clear();
    s.strokeRect(2, 1, 30, 14, 0xFF4040);
    s.strokeRect(4, 3, 26, 10, 0xFFA020);
    s.strokeRect(6, 5, 22, 6, 0xFFE040);

    s.fillRect(40, 1, 30, 14, 0x3080FF);
    s.strokeRect(40, 1, 30, 14, WHITE);
}

// fillRoundRect(x, y, width, height, radius, color) rounds the corners, a larger radius more.
// A radius too large is reduced to fit the shape: it then gives a pill.
// fillCircle(x, y, radius, color) fills a circle around the pixel at x, y.
// strokeRoundRect() and strokeCircle() outline the same pixels.
function drawRounded(s) {
    s.clear(NAVY);
    s.fillRoundRect(2, 2, 12, 12, 2, 0x3080FF);
    s.fillRoundRect(17, 2, 12, 12, 4, 0x3080FF);
    s.fillCircle(38, 8, 6, 0x40E060);
    s.strokeCircle(38, 8, 3, WHITE);
    s.fillRoundRect(48, 1, 22, 14, 99, 0xFFC020);
    s.strokeRoundRect(48, 1, 22, 14, 99, WHITE);
}

// drawLine(x0, y0, x1, y1, color) draws both end points too.
function drawLines(s) {
    const values = [9, 6, 8, 3, 5, 2, 7, 4, 6, 1, 3];
    const step = 7;

    s.clear();
    s.drawLine(0, 15, 71, 15, GRAY);
    for (let i = 1; i < values.length; i++) {
        s.drawLine((i - 1) * step, values[i - 1] + 2, i * step, values[i] + 2, 0x40E060);
    }
}

// putPixels(x, y, width, height, data) draws a block of pixels from an array of colours, row by row.
function drawPixelBlock(s) {
    const data = new Uint32Array(s.width * s.height);

    for (let y = 0; y < s.height; y++) {
        for (let x = 0; x < s.width; x++) {
            const red = Math.floor((x * 255) / (s.width - 1));
            const blue = Math.floor((y * 255) / (s.height - 1));
            data[y * s.width + x] = (red << 16) | (64 << 8) | blue;
        }
    }
    s.putPixels(0, 0, s.width, s.height, data);
}

// drawImage(image, x, y) draws a whole image, keeping its transparency.
// drawImage(image, sx, sy, width, height, x, y, width, height) draws a part of it, e.g. one sprite of a sheet.
function drawImages(s) {
    s.clear(NAVY);
    s.drawImage(balls, 4, 4);
    s.drawImage(balls, 8, 0, 8, 8, 40, 4, 8, 8);
    s.drawImage(checkmark, 58, 4);
}

// drawText(text, x, y, font, color): (x, y) is the top left corner of the line.
function drawTexts(s) {
    const time = "12:30";
    const timeSize = display.measureText(time, "small");
    const hello = display.measureText("Hello", "bold");

    s.clear();
    s.drawText("Hello", 2, Math.floor((s.height - hello.height) / 2), "bold", WHITE);
    s.drawText(time, s.width - 2 - timeSize.width, Math.floor((s.height - timeSize.height) / 2), "small", 0xFFC020);
}

// Every drawing method takes an optional opacity after its other arguments: 0 is transparent, 1 opaque.
// What is drawn is mixed with the pixels underneath.
function drawOpacity(s) {
    s.clear(NAVY);
    s.fillRect(0, 6, s.width, 4, 0xFFC020);
    for (let i = 1; i <= 6; i++) {
        s.fillRect(i * 11 - 6, 2, 8, 12, 0xFF4040, i / 6);
    }
}

// clip(x, y, width, height) returns a surface that draws only inside that rectangle.
// It uses the same coordinates as the surface it came from.
function drawClip(s, timeMs) {
    const BOX = { x: 10, y: 3, width: 52, height: 10 };
    const text = "This text scrolls inside a clip area";
    const textWidth = display.measureText(text, "small").width;
    const offset = Math.floor(timeMs / FRAME_MS) % (BOX.width + textWidth);

    s.clear();
    s.strokeRect(BOX.x - 1, BOX.y - 1, BOX.width + 2, BOX.height + 2, GRAY);

    const box = s.clip(BOX.x, BOX.y, BOX.width, BOX.height);
    // clear() on a clip fills only the clip area.
    box.clear(NAVY);
    box.drawText(text, BOX.x + BOX.width - offset, BOX.y + 1, "small", WHITE);
}
