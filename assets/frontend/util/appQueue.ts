import type { AppQueueEnqueueError, AppQueueOperationType, AppQueueResultError, AppQueueStep } from '@busy-app/busy-lib';
import type { AppQueueOutcome } from '@/stores/appQueueStore';

const APP_QUEUE_RESULT_ERROR_LABELS: Record<AppQueueResultError, string> = {
  ok: 'Done',
  download: 'Download failed',
  unpack: 'Failed to unpack the package',
  manifest: 'Invalid or missing app manifest',
  api_version: 'Incompatible API version',
  storage: 'Not enough storage. Remove some apps and try again',
  timeout: 'Operation timed out',
  not_found: 'App not found',
  queue_full: 'Queue is full',
  cancelled: 'Cancelled',
  app_running: 'The app is running',
  parameter: 'Invalid parameter',
  internal: 'Internal error'
};

const APP_QUEUE_ENQUEUE_ERROR_LABELS: Record<AppQueueEnqueueError, string> = {
  timeout: 'Device did not respond in time',
  queue_full: 'Queue is full',
  skipped: 'Skipped because an earlier operation was rejected'
};

export function appQueueResultErrorLabel (error: AppQueueResultError | null | undefined) {
  if (!error) {
    return 'Operation failed';
  }

  return APP_QUEUE_RESULT_ERROR_LABELS[error] ?? error;
}

export function appQueueEnqueueErrorLabel (error: AppQueueEnqueueError) {
  return APP_QUEUE_ENQUEUE_ERROR_LABELS[error] ?? error;
}

export function appQueueOutcomeLabel (type: AppQueueOperationType, outcome: AppQueueOutcome) {
  if (outcome.kind === 'error') {
    return appQueueResultErrorLabel(outcome.error);
  }

  if (outcome.kind === 'success') {
    return type === 'install' ? 'Installed' : 'Removed';
  }

  return 'Finished';
}

export function appQueueStepLabel (step: AppQueueStep | null | undefined) {
  if (!step) {
    return 'In progress';
  }

  return step.charAt(0).toUpperCase() + step.slice(1);
}

export function appQueueDownloadProgress (step: AppQueueStep | null | undefined, progress: number | null | undefined) {
  if (step !== 'downloading' || progress === null || progress === undefined) {
    return null;
  }

  return Math.min(100, Math.max(0, progress));
}

export function isNewerVersion (candidate: string | null | undefined, current: string | null | undefined) {
  if (!candidate || !current) {
    return false;
  }

  const candidateParts = candidate.split('.').map(part => Number.parseInt(part, 10) || 0);
  const currentParts = current.split('.').map(part => Number.parseInt(part, 10) || 0);
  const length = Math.max(candidateParts.length, currentParts.length);

  for (let index = 0; index < length; index++) {
    const difference = (candidateParts[index] ?? 0) - (currentParts[index] ?? 0);

    if (difference !== 0) {
      return difference > 0;
    }
  }

  return false;
}

export function formatInstallCount (count: number) {
  return `${new Intl.NumberFormat('en', { notation: 'compact' }).format(count)} ${count === 1 ? 'install' : 'installs'}`;
}
