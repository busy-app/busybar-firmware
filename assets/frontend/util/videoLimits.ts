import { VIDEO_MAX_FRAMES } from '@/constants/video';

// Frontend guess, not verified against firmware limits.
const VIDEO_MAX_DURATION_SECONDS = 15;

export function getVideoMaxDurationSeconds (fps: number): number {
  return Math.min(VIDEO_MAX_DURATION_SECONDS, VIDEO_MAX_FRAMES / Math.max(1, fps));
}
