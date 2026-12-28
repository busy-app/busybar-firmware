export const ANIM_FILE_SIGNATURE = 'bicycle1';
export const ANIM_FILE_HEADER_LENGTH = 34;
export const ANIM_FILE_FRAME_HEADER_LENGTH = 5;
export const ANIM_FILE_EXTENSION = '.anim';

export const ANIM_MASK_SHORT_RUN_BITS = 3;
export const ANIM_MASK_LONG_RUN_BITS = 8;

export const ANIM_MASK_ENCODING = {
  FullyBlack: 0,
  FullyWhite: 1,
  RleFirstBlack: 2,
  RleFirstWhite: 3,
  Bitmap: 4
} as const;

export const ANIM_PIXEL_ENCODING = {
  Raw: 0,
  Rle: 1,
  QoiLike: 2
} as const;
