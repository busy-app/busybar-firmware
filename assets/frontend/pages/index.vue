<template>
  <div
    data-id="page-index"
    class="flex w-full flex-col gap-4"
  >
    <TabNetwork v-if="tabStore.currentTab === TABS_IDS.Network" />
    <TabFirmware v-if="tabStore.currentTab === TABS_IDS.Firmware" />
    <TabSettings v-if="tabStore.currentTab === TABS_IDS.Settings" />
    <TabDrawTool v-if="tabStore.currentTab === TABS_IDS.DrawTool" />
    <TabApps v-if="tabStore.currentTab === TABS_IDS.Apps" />

    <template v-if="tabStore.showHiddenTabs">
      <TabFiles v-if="tabStore.currentTab === TABS_IDS.Files" />
      <TabAnimations v-if="tabStore.currentTab === TABS_IDS.Animations" />
    </template>
  </div>
</template>

<script setup lang="ts">
useHead({
  title: 'BUSY Bar Virtual LAN',
  meta: [
    {
      name: 'description',
      content: 'Control your BUSY Bar in the browser'
    }
  ]
});

const tabStore = useTabStore();
</script>
