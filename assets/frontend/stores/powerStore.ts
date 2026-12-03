import { defineStore } from 'pinia';
import type { ChargingSettings, SleepSettings } from '@busy-app/busy-lib';

export type SleepMode = NonNullable<SleepSettings['sleep']>;

export const usePowerStore = defineStore('power', () => {
  const deviceStore = useDeviceStore();

  const sleepSettings = ref<SleepSettings | null>(null);
  const chargingSettings = ref<ChargingSettings | null>(null);

  async function fetchSleepSettings () {
    try {
      sleepSettings.value = await deviceStore.busyBar.powerSleepGet();
    } catch (error) {
      await handleHTTPError(error, 'Couldn\'t get OFF behavior settings', true);
    }
  }

  async function setSleepSettings (settings: SleepSettings) {
    try {
      await deviceStore.busyBar.powerSleepSet(settings);
      sleepSettings.value = settings;

      return true;
    } catch (error) {
      await handleHTTPError(error, 'Couldn\'t set OFF behavior settings');

      return false;
    }
  }

  async function fetchChargingSettings () {
    try {
      chargingSettings.value = await deviceStore.busyBar.powerChargingGet();
    } catch (error) {
      await handleHTTPError(error, 'Couldn\'t get charging settings', true);
    }
  }

  async function setChargingSettings (settings: ChargingSettings) {
    try {
      await deviceStore.busyBar.powerChargingSet(settings);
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
