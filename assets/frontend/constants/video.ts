export const VIDEO_DEFAULT_FPS = 15;
export const VIDEO_MAX_FPS = 60;
export const VIDEO_FPS_OPTIONS = [10, 15, 24, 30, 60];

// Frontend guess, not verified against firmware limits.
export const VIDEO_MAX_FRAMES = 450;

export const VIDEO_MAX_FILE_BYTES = 4 * 1024 * 1024 * 1024;

// Decoding materializes every source frame before resampling, so cap it up front.
export const VIDEO_SOURCE_MAX_FRAMES = 2000;

export const VIDEO_SEEK_TIMEOUT_MS = 8000;

export const VIDEO_CROP_MIN_SCALE = 0.2;

export const VIDEO_TRIM_STEP_SECONDS = 0.1;
