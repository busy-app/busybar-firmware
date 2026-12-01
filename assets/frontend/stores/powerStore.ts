import { defineStore } from 'pinia';

export type SleepMode = 'never' | 'after_holdoff';

export interface SleepSettings {
  sleep: SleepMode;
  sleep_holdoff: number;
}

export interface ChargingSettings {
  charge_limit: number;
}

export const usePowerStore = defineStore('power', () => {
  const sleepSettings = ref<SleepSettings | null>(null);
  const chargingSettings = ref<ChargingSettings | null>(null);

  async function fetchSleepSettings () {
    try {
      sleepSettings.value = await useApiStore().apiRequest<SleepSettings>('/api/power/sleep');
    } catch (error) {
      await handleHTTPError(error, 'Couldn\'t get OFF behavior settings', true);
    }
  }

  async function setSleepSettings (settings: SleepSettings) {
    try {
      await useApiStore().apiRequest('/api/power/sleep', { method: 'POST', body: settings });
      sleepSettings.value = settings;

      return true;
    } catch (error) {
      await handleHTTPError(error, 'Couldn\'t set OFF behavior settings');

      return false;
    }
  }

  async function fetchChargingSettings () {
    try {
      chargingSettings.value = await useApiStore().apiRequest<ChargingSettings>('/api/power/charging');
    } catch (error) {
      await handleHTTPError(error, 'Couldn\'t get charging settings', true);
    }
  }

  async function setChargingSettings (settings: ChargingSettings) {
    try {
      await useApiStore().apiRequest('/api/power/charging', { method: 'POST', body: settings });
      chargingSettings.value = settings;

      return true;
    } catch (error) {
      await handleHTTPError(error, 'Couldn\'t set charging settings');

      return false;
    }
  }

  return {
    sleepSettings,
    chargingSettings,
    fetchSleepSettings,
    setSleepSettings,
    fetchChargingSettings,
    setChargingSettings
  };
});
