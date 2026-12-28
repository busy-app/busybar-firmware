import { defineStore } from 'pinia';
import type { StatusFirmware, UpdateStatus } from '@busy-app/busy-lib';

type UpdateStatusCheckResult = NonNullable<UpdateStatus['check']>['status'];
type UpdateInstallStatus = NonNullable<UpdateStatus['install']>;

export enum UpdateStage {
  IDLE,
  LOADING,
  UPDATING,
  ERROR,
  SUCCESS
}
export interface AutoUpdateSelfCheckState {
  is_enabled: boolean;
  interval_start: string; // "HH:mm" format
  interval_end: string; // "HH:mm" format
}

export const useFirmwareStore = defineStore('firmware', () => {
  const deviceStore = useDeviceStore();
  const configStore = useConfigStore();

  const BACKGROUND_AUTO_UPDATE_CHECK_INTERVAL_MS = 30 * 60 * 1000; // 30 minutes
  const UPDATE_STATUS_POLLING_INTERVAL_MS = 1000;
  const UPDATE_STATUS_MAX_FAILED_REQUESTS = 10;
  const autoUpdate = ref({
    status: null as UpdateStatusCheckResult | null,
    availableVersion: null as string | null,
    isAllowed: null as boolean | null,

    isChecking: false,
    isManualCheck: false,
    backgroundCheckInterval: null as NodeJS.Timeout | null,

    modals: {
      changelog: false,
      batteryLow: false,
      updating: false,
      success: false
    },
    changelog: null as string | null,
    isChangelogLoading: false,
    stage: UpdateStage.IDLE as UpdateStage,
    progress: 0,
    progressPollingInterval: null as NodeJS.Timeout | null,
    firmwareBeforeUpdate: null as string | null,
    error: {
      stage: UpdateStage.IDLE as UpdateStage,
      message: null as string | null
    }
  });

  const autoUpdateSelfCheck = ref<AutoUpdateSelfCheckState>({ is_enabled: false, interval_start: '02:00', interval_end: '05:00' });
  async function fetchAutoUpdateSelfCheck () {
    return useApiStore().apiRequest<AutoUpdateSelfCheckState>('/api/update/autoupdate')
      .then(response => {
        autoUpdateSelfCheck.value = {
          is_enabled: response.is_enabled,
          interval_start: response.interval_start,
          interval_end: response.interval_end
        };

        return autoUpdateSelfCheck.value;
      })
      .catch(async error => {
        await handleHTTPError(error, 'Couldn\'t fetch auto-update self-check settings');
      });
  }
  async function setAutoUpdateSelfCheck (payload: AutoUpdateSelfCheckState) {
    return useApiStore().apiRequest('/api/update/autoupdate', {
      method: 'POST',
      body: payload
    })
      .then(() => {
        autoUpdateSelfCheck.value = payload;
      })
      .catch(async error => {
        await handleHTTPError(error, 'Couldn\'t update auto-update self-check settings');
      });
  }

  function stopAutoUpdateProgressPolling () {
    if (autoUpdate.value.progressPollingInterval) {
      clearInterval(autoUpdate.value.progressPollingInterval);
      autoUpdate.value.progressPollingInterval = null;
    }
  }

  function isAutoUpdateInProgress () {
    return autoUpdate.value.stage === UpdateStage.LOADING || autoUpdate.value.stage === UpdateStage.UPDATING;
  }

  function resetAutoUpdateState () {
    if (isAutoUpdateInProgress()) {
      return;
    }

    autoUpdate.value.status = null;
    autoUpdate.value.availableVersion = null;
    autoUpdate.value.isAllowed = null;
    autoUpdate.value.changelog = null;
    autoUpdate.value.progress = 0;
    stopAutoUpdateProgressPolling();
    autoUpdate.value.error.stage = UpdateStage.IDLE;
    autoUpdate.value.error.message = null;
  }
  async function fetchAutoUpdateStatus (attempt: number = 0): Promise<void> {
    return deviceStore.busyBar.UpdateStatusGet()
      .then(async status => {
        if (!status.check?.status || !status.check.event) {
          throw new Error('Invalid update status response: missing check info');
        }
        if (!status.install) {
          throw new Error('Invalid update status response: missing install info');
        }

        if (status.check.event === 'stop' && status.check.status === 'failure') {
          // auto-update check failed (e.g. no internet connection)
          console.warn('Auto-update check failed', status);
          autoUpdate.value.isChecking = false;
          if (autoUpdate.value.isManualCheck) {
            autoUpdate.value.isManualCheck = false;
            toast.add({
              title: 'Update check failed',
              description: 'Check your internet connection and try again.',
              icon: 'i-bi-alert',
              color: 'error',
              duration: 0,
              close: true,
              closeIcon: 'i-bi-cross'
            });
          }
          return;
        }

        if (status.check.event !== 'stop' && status.check.status === 'none') {
          if (status.check.event === 'none') {
            // update check never started
            console.debug('Empty auto update status, requesting update check');
            return requestAutoUpdateCheck();
          }

          // update check is still in progress
          console.debug('Auto-update check still in progress, fetching status again');
          await new Promise(resolve => {
            setTimeout(resolve, 3000);
          });
          if (attempt >= 10) {
            throw new Error('Auto-update check is taking too long, please try again later');
          }
          return fetchAutoUpdateStatus(attempt ? attempt + 1 : 1);
        }
        autoUpdate.value.isChecking = false;

        autoUpdate.value.status = status.check.status || null;
        autoUpdate.value.availableVersion = status.check.available_version || null;
        autoUpdate.value.isAllowed = !!status.install.is_allowed;

        if (autoUpdate.value.isManualCheck && status.check.status === 'not_available') {
          autoUpdate.value.isManualCheck = false;
          toast.add({
            title: 'Your firmware version is up to date',
            icon: 'i-bi-checkmark-circle-fill',
            color: 'success',
            duration: Number(configStore.get(CONFIG_NOTIFICATION_DURATION_KEY))
          });
        }

        console.debug('Auto-update check completed', status);
      })
      .catch(async error => {
        autoUpdate.value.isChecking = false;
        await handleHTTPError(error, 'Couldn\'t check for updates');
      });
  }
  async function requestAutoUpdateCheck () {
    if (autoUpdate.value.isChecking) {
      console.debug('Already checking for updates, ignoring request');
      return;
    }
    autoUpdate.value.isChecking = true;

    return deviceStore.busyBar.UpdateCheck()
      .then(async () => {
        console.debug('Auto-update check requested');
        await new Promise(resolve => setTimeout(resolve, 1000));
        return fetchAutoUpdateStatus();
      })
      .catch(async error => {
        if (error.status === 409) {
          console.debug('Auto-update check already in progress');
          return;
        }
        autoUpdate.value.isChecking = false;
        await handleHTTPError(error, 'Update check request failed');
      });
  }
  function setAutoUpdateBackgroundCheckInterval () {
    autoUpdate.value.backgroundCheckInterval = setInterval(() => {
      console.debug(`Performing background auto-update check (${new Date().toISOString()})`);
      requestAutoUpdateCheck();
    }, BACKGROUND_AUTO_UPDATE_CHECK_INTERVAL_MS);
  }
  function clearAutoUpdateBackgroundCheckInterval () {
    if (autoUpdate.value.backgroundCheckInterval) {
      clearInterval(autoUpdate.value.backgroundCheckInterval);
      autoUpdate.value.backgroundCheckInterval = null;
    }
  }

  async function fetchAutoUpdateChangelog (version: string) {
    autoUpdate.value.isChangelogLoading = true;
    await deviceStore.busyBar.UpdateChangelogGet({ version })
      .then(response => {
        if (autoUpdate.value.availableVersion === version) {
          autoUpdate.value.changelog = response.changelog || null;
        }
      })
      .catch(async error => {
        if (autoUpdate.value.availableVersion !== version) {
          return;
        }
        await handleHTTPError(error, 'Couldn\'t fetch update changelog');
        return null;
      })
      .finally(() => {
        if (autoUpdate.value.availableVersion === version) {
          autoUpdate.value.isChangelogLoading = false;
        }
      });
  }

  watch(() => autoUpdate.value.availableVersion, version => {
    autoUpdate.value.changelog = null;
    if (version) {
      fetchAutoUpdateChangelog(version);
    } else {
      autoUpdate.value.isChangelogLoading = false;
    }
  });

  async function requestAutoUpdateInstallation () {
    if (!autoUpdate.value.availableVersion) {
      console.error('No available version to install');
      return;
    }
    console.debug('Requesting auto-update installation');

    return deviceStore.busyBar.UpdateInstall({ version: autoUpdate.value.availableVersion }, { timeout: 0 });
  }
  async function abortAutoUpdateDownload () {
    await deviceStore.busyBar.UpdateAbort()
      .then(() => {
        console.debug('Auto-update download abort requested');
        stopAutoUpdateProgressPolling();
        autoUpdate.value.modals.updating = false;
        autoUpdate.value.stage = UpdateStage.IDLE;
        autoUpdate.value.progress = 0;
      })
      .catch(async error => {
        await handleHTTPError(error, 'Couldn\'t abort update download');
      });
  }
  function getFirmwareFingerprint (firmware: StatusFirmware) {
    return `${firmware.version}@${firmware.commit_hash}`;
  }

  async function isNewFirmwareInstalled () {
    const firmware = await deviceStore.busyBar.SystemStatusFirmwareGet();

    return getFirmwareFingerprint(firmware) !== autoUpdate.value.firmwareBeforeUpdate;
  }

  function failAutoUpdate (message: string) {
    stopAutoUpdateProgressPolling();
    autoUpdate.value.error.stage = autoUpdate.value.stage;
    autoUpdate.value.error.message = message;
    autoUpdate.value.stage = UpdateStage.ERROR;
  }

  function handleAutoUpdateSessionStop (install: UpdateInstallStatus) {
    if (install.status === 'ok' || install.status === 'busy') {
      if (install.status === 'busy') {
        console.warn('Received session_stop event with status busy. Is this a firmware bug?');
      }
      autoUpdate.value.stage = UpdateStage.UPDATING;
      autoUpdate.value.progress = 0;
      return;
    }

    if (install.status === 'download_abort') {
      console.warn('Update download was aborted');
      stopAutoUpdateProgressPolling();
      autoUpdate.value.modals.updating = false;
      autoUpdate.value.stage = UpdateStage.IDLE;
      autoUpdate.value.progress = 0;
      toast.add({
        title: 'Update aborted',
        description: 'The update download has been aborted.',
        icon: 'i-bi-alert',
        color: 'error',
        duration: 0,
        close: true,
        closeIcon: 'i-bi-cross'
      });
      return;
    }

    failAutoUpdate(`Update failed with status: ${install.status}`);
  }

  function handleAutoUpdateDownloadProgress (install: UpdateInstallStatus) {
    let totalBytes = Number(install.download?.total_bytes);
    if (isNaN(totalBytes)) {
      console.warn('Received invalid total_bytes value in update status, defaulting to 0', install.download?.total_bytes);
      totalBytes = 0;
    }
    let receivedBytes = Number(install.download?.received_bytes);
    if (isNaN(receivedBytes)) {
      console.warn('Received invalid received_bytes value in update status, defaulting to 0', install.download?.received_bytes);
      receivedBytes = 0;
    }

    autoUpdate.value.stage = UpdateStage.LOADING;
    if (install.event === 'action_begin') {
      autoUpdate.value.progress = 0;
    } else if (install.event === 'action_progress' && totalBytes > 0) {
      autoUpdate.value.progress = Math.round((receivedBytes / totalBytes) * 100);
    }
  }

  function handleAutoUpdateInstallStatus (install: UpdateInstallStatus, wasDeviceUnreachable: boolean) {
    if (install.event === 'session_stop') {
      handleAutoUpdateSessionStop(install);
      return;
    }

    if (install.event === 'session_start') {
      return;
    }

    if (install.event === 'none' && wasDeviceUnreachable) {
      failAutoUpdate('The device restarted without installing the update');
      return;
    }

    if (install.status !== 'ok' && install.status !== 'busy') {
      console.error('Update failed with status:', install);
      failAutoUpdate(`Update failed: ${install.status}`);
      return;
    }

    if (install.action === 'download') {
      handleAutoUpdateDownloadProgress(install);
    } else if (install.action !== 'none') {
      autoUpdate.value.stage = UpdateStage.UPDATING;
      autoUpdate.value.progress = 0;
    }
  }

  function startAutoUpdateProgressPolling () {
    stopAutoUpdateProgressPolling();

    let failedStatusRequests = 0;
    let isStatusRequestPending = false;
    const pollingInterval = setInterval(async () => {
      if (isStatusRequestPending) {
        return;
      }

      isStatusRequestPending = true;
      try {
        const status = await deviceStore.busyBar.UpdateStatusGet();
        if (autoUpdate.value.progressPollingInterval !== pollingInterval) {
          return;
        }
        if (!status.install) {
          throw new Error('Invalid update status response: missing install info');
        }

        const wasDeviceUnreachable = failedStatusRequests > 0;
        failedStatusRequests = 0;

        if (wasDeviceUnreachable && await isNewFirmwareInstalled()) {
          stopAutoUpdateProgressPolling();
          autoUpdate.value.stage = UpdateStage.SUCCESS;
          return;
        }

        handleAutoUpdateInstallStatus(status.install, wasDeviceUnreachable);
      } catch (error) {
        if (autoUpdate.value.progressPollingInterval !== pollingInterval) {
          return;
        }

        failedStatusRequests++;
        console.warn(`Couldn't fetch update status (${failedStatusRequests}/${UPDATE_STATUS_MAX_FAILED_REQUESTS})`, error);

        if (failedStatusRequests === UPDATE_STATUS_MAX_FAILED_REQUESTS) {
          autoUpdate.value.stage = UpdateStage.UPDATING;
          autoUpdate.value.progress = 0;
        }
      } finally {
        isStatusRequestPending = false;
      }
    }, UPDATE_STATUS_POLLING_INTERVAL_MS);
    autoUpdate.value.progressPollingInterval = pollingInterval;
  }

  async function startAutoUpdate () {
    console.debug('Starting auto-update process');
    stopAutoUpdateProgressPolling();
    autoUpdate.value.progress = 0;
    autoUpdate.value.error.stage = UpdateStage.IDLE;
    autoUpdate.value.error.message = null;

    autoUpdate.value.stage = UpdateStage.LOADING;

    try {
      const firmware = await deviceStore.busyBar.SystemStatusFirmwareGet();
      autoUpdate.value.firmwareBeforeUpdate = getFirmwareFingerprint(firmware);

      await requestAutoUpdateInstallation();
    } catch (error) {
      await handleHTTPError(error, 'Update failed');
      autoUpdate.value.stage = UpdateStage.IDLE;
      return;
    }

    startAutoUpdateProgressPolling();

    autoUpdate.value.modals.changelog = false;
    autoUpdate.value.modals.updating = true;
  }

  const fileUpdate = ref({
    firmwareBundleName: 'firmware',
    firmwareFile: null as File | null,
    showFileUploadModal: false,
    stage: UpdateStage.IDLE as UpdateStage,
    progress: 0,
    error: null as string | null
  });
  async function uploadFirmware () {
    const xhr = new XMLHttpRequest();
    xhr.open('POST', `${useRuntimeConfig().public.barUrl || window.location.origin}/api/update`);
    xhr.setRequestHeader('Content-Type', MIME_BINARY);
    if (useApiStore().apiKey) {
      xhr.setRequestHeader(API_TOKEN_HEADER, useApiStore().apiKey!);
    }

    xhr.upload.onprogress = event => {
      if (event.lengthComputable) {
        fileUpdate.value.progress = Math.round((event.loaded / event.total) * 100);
        autoUpdate.value.progress = fileUpdate.value.progress;

        if (fileUpdate.value.progress === 100) {
          console.debug('Firmware file upload completed, waiting for device to unpack');
        }
      }
    };

    xhr.onload = () => {
      if (xhr.status >= 200 && xhr.status < 400) {
        console.debug('Upload and unpacking complete, waiting for device to reboot');

        fileUpdate.value.stage = UpdateStage.UPDATING;
        toast.add({
          title: 'Update initiated',
          description: 'The device will reboot to apply the update. Pay attention to the front screen.',
          icon: 'i-bi-checkmark-circle-fill',
          color: 'success',
          duration: Number(configStore.get(CONFIG_NOTIFICATION_DURATION_KEY))
        });
      } else {
        console.error('Upload failed:', xhr.status, xhr.responseText);
        fileUpdate.value.stage = UpdateStage.ERROR;
        toast.add({
          title: 'Update failed',
          description: `Error ${xhr.status}: ${xhr.responseText}`,
          icon: 'i-bi-alert',
          color: 'error',
          duration: 0,
          close: true,
          closeIcon: 'i-bi-cross'
        });
        fileUpdate.value.error = `Error ${xhr.status}: ${xhr.responseText}`;
      }
    };

    xhr.onerror = () => {
      console.error('Upload error');
      fileUpdate.value.stage = UpdateStage.ERROR;
      toast.add({
        title: 'Update failed',
        description: 'An error occurred during the upload.',
        icon: 'i-bi-alert',
        color: 'error',
        duration: 0,
        close: true,
        closeIcon: 'i-bi-cross'
      });
      fileUpdate.value.error = 'An error occurred during the upload.';
    };

    fileUpdate.value.stage = UpdateStage.LOADING;
    fileUpdate.value.progress = 0;
    xhr.send(fileUpdate.value.firmwareFile);

    await new Promise<void>(resolve => {
      xhr.onloadend = () => {
        resolve();
      };
    });

    fileUpdate.value.firmwareFile = null;
    if (fileUpdate.value.stage as UpdateStage !== UpdateStage.ERROR) {
      fileUpdate.value.progress = 0;
    }
  }

  function completeSuccessfulUpdate () {
    localStorage.setItem(LOCAL_STORAGE_SUCCESSFUL_UPDATE_KEY, 'true');
    window.location.reload();
  }

  watch(
    () => [autoUpdate.value.stage, fileUpdate.value.stage],
    ([autoStage, fileStage], [prevAutoStage, prevFileStage]) => {
      const justSucceeded =
        (autoStage === UpdateStage.SUCCESS && prevAutoStage !== UpdateStage.SUCCESS)
        || (fileStage === UpdateStage.SUCCESS && prevFileStage !== UpdateStage.SUCCESS);

      if (justSucceeded) {
        completeSuccessfulUpdate();
      }
    }
  );

  async function startFirmwareUpdateFromFile () {
    try {
      fileUpdate.value.showFileUploadModal = false;
      autoUpdate.value.modals.updating = true;

      await uploadFirmware();
      if (fileUpdate.value.stage !== UpdateStage.ERROR) {
        fileUpdate.value.stage = UpdateStage.UPDATING;
      }
    } catch (error) {
      console.error('Firmware update failed:', error);
      fileUpdate.value.stage = UpdateStage.ERROR;
      fileUpdate.value.error = error instanceof Error ? error.message : 'Unknown error';
    }
  }

  return {
    autoUpdateSelfCheck,
    fetchAutoUpdateSelfCheck,
    setAutoUpdateSelfCheck,

    autoUpdate,

    resetAutoUpdateState,
    fetchAutoUpdateStatus,
    requestAutoUpdateCheck,
    setAutoUpdateBackgroundCheckInterval,
    clearAutoUpdateBackgroundCheckInterval,
    startAutoUpdate,
    abortAutoUpdateDownload,

    fileUpdate,
    uploadFirmware,
    startFirmwareUpdateFromFile
  };
});
