import { defineStore } from 'pinia';

export interface TabOption {
  label: string;
  icon: string;
  activeIcon?: string;
  value: string;
  dataId: string;
  hidden?: boolean;
}

export const useTabStore = defineStore('tabs', () => {
  const tabOptions: TabOption[] = [
    {
      label: 'Network',
      icon: 'i-bi-network',
      activeIcon: 'i-bi-network-fill',
      value: TABS_IDS.Network,
      dataId: 'tab-network'
    },
    {
      label: 'Firmware',
      icon: 'i-bi-firmware',
      activeIcon: 'i-bi-firmware-fill',
      value: TABS_IDS.Firmware,
      dataId: 'tab-firmware'
    },
    {
      label: 'Settings',
      icon: 'i-bi-settings',
      activeIcon: 'i-bi-settings-fill',
      value: TABS_IDS.Settings,
      dataId: 'tab-settings'
    },
    {
      label: 'Draw tool',
      icon: 'i-bi-palette',
      value: TABS_IDS.DrawTool,
      dataId: 'tab-draw-tool'
    },
    {
      label: 'Apps',
      icon: 'i-bi-apps',
      value: TABS_IDS.Apps,
      dataId: 'tab-apps'
    },
    {
      label: 'Files',
      icon: 'i-bi-folder',
      value: TABS_IDS.Files,
      dataId: 'tab-files',
      hidden: true
    },
    {
      label: 'Animations',
      icon: 'i-bi-control-play',
      value: TABS_IDS.Animations,
      dataId: 'tab-animations',
      hidden: true
    }
  ];

  const currentTab = ref<TabOption['value']>(tabOptions[0].value);

  const showHiddenTabs = ref(false);

  return {
    tabOptions,
    currentTab,
    showHiddenTabs
  };
}, {
  persist: {
    key: 'tabStore',
    storage: piniaPluginPersistedstate.localStorage()
  }
});
