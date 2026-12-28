import { defineStore } from 'pinia';

export type SleepMode = 'never' | 'after_holdoff';

export interface SleepSettings {
  sleep: SleepMode;
  sleep_holdoff?: number;
}

export const usePowerStore = defineStore('power', () => {
  const apiRequest = useApiStore().apiRequest;

  const sleepSettings = ref<SleepSettings | null>(null);

  async function fetchSleepSettings () {
    try {
      sleepSettings.value = await apiRequest<SleepSettings>('/api/power/sleep');
    } catch (error) {
      await handleHTTPError(error, 'Couldn\'t get OFF behavior settings', true);
    }
  }

  async function setSleepSettings (settings: SleepSettings) {
    try {
      await apiRequest('/api/power/sleep', {
        method: 'POST',
        body: settings
      });
      sleepSettings.value = settings;

      return true;
    } catch (error) {
      await handleHTTPError(error, 'Couldn\'t set OFF behavior settings');

      return false;
    }
  }

  return {
    sleepSettings,
    fetchSleepSettings,
    setSleepSettings
  };
});
