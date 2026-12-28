<template>
  <TabSettingsSubpage
    section="system"
    title="System"
  >
    <template #body>
      <div class="flex flex-col gap-6">
        <TabSettingsSystemChargeLimit />
        <TabSettingsSystemOffBehavior />
        <TabSettingsSystemDebugLog />
      </div>
    </template>
  </TabSettingsSubpage>
</template>
