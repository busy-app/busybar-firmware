// eslint-disable-next-line @typescript-eslint/no-explicit-any
export async function handleHTTPError (error: any, title: string, shouldCheckForConnection?: boolean, duration?: number) {
  const deviceStore = useDeviceStore();
  const configStore = useConfigStore();

  if (error?.status === 403) {
    await navigateTo('/login');
    return;
  }

  console.error(title, error);

  if (shouldCheckForConnection) {
    console.debug('[HTTP error handler]: checking device connection...');
    await deviceStore.checkConnection();
  }

  if (!deviceStore.isConnected) {
    return;
  }

  toast.add({
    id: 'device-status-error',
    title,
    description: parseError(error),
    icon: 'i-bi-alert',
    color: 'error',
    duration: typeof duration === 'number' ? duration : Number(configStore.get(CONFIG_NOTIFICATION_DURATION_KEY))
  });
}

// eslint-disable-next-line @typescript-eslint/no-explicit-any
export function httpErrorStatus (error: any) {
  const status = error?.status ?? error?.statusCode;
  return typeof status === 'number' ? status : undefined;
}

// eslint-disable-next-line @typescript-eslint/no-explicit-any
export function httpErrorCode (error: any) {
  const code = error?.body?.error_code ?? error?.data?.error_code;
  return typeof code === 'string' ? code : undefined;
}

// eslint-disable-next-line @typescript-eslint/no-explicit-any
export function isDisplayPriorityConflict (error: any) {
  return error?.status === 409;
}

/**
 * Must match the error text of DELETE /api/display/draw in applications/services/web_server/http_api/api_display.c (api_display_canvas_clear), otherwise isDisplayNotOwnedError stops matching and "Show on BUSY Bar" fails again when another application holds the display.
 */
const DISPLAY_NOT_OWNED_ERROR_MESSAGE = 'currently not displaying anything';

/**
 * Firmware answers DELETE /api/display/draw with 400 when the display is held by another application_name, which means there is nothing of ours on the screen to clear.
 */
// eslint-disable-next-line @typescript-eslint/no-explicit-any
export function isDisplayNotOwnedError (error: any) {
  const message = error?.body?.error ?? error?.data?.error;
  return error?.status === 400 && typeof message === 'string' && message.includes(DISPLAY_NOT_OWNED_ERROR_MESSAGE);
}

export function notifyDisplayPriorityConflict () {
  const configStore = useConfigStore();

  toast.add({
    id: 'device-status-priority-conflict',
    title: 'Can\'t show status',
    description: 'Another activity is already running on your BUSY Bar. End it to show a custom status.',
    icon: 'i-bi-alert',
    color: 'warning',
    duration: Number(configStore.get(CONFIG_NOTIFICATION_DURATION_KEY))
  });
}

const genericErrorMessage = 'Unknown error. Check your connection and try again.';
// eslint-disable-next-line @typescript-eslint/no-explicit-any
function parseError (error: any) {
  if (error?.data?.error) {
    return error.data.error;
  }
  if (String(error).length) {
    const s = String(error);
    if (s.includes('Error:')) {
      const index = s.indexOf('Error:');
      const sliced = s.slice(index + 6);
      return sliced.trim();
    }
    return s;
  }

  return genericErrorMessage;
}
