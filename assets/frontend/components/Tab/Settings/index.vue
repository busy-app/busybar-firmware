<template>
  <component
    :is="SECTION_COMPONENTS[activeSection]"
    v-if="activeSection"
  />
  <template v-else>
    <TabSettingsCardSliders />
    <TabSettingsCardTimezone />
    <TabSettingsCardSmartHome />
    <TabSettingsCardAbout />
    <TabSettingsNavCard
      section="system"
      icon="i-bi-wrench"
      title="System"
    />
    <TabSettingsCardDebug />
  </template>
</template>

<script setup lang="ts">
import { LazyTabSettingsHomeAssistant, LazyTabSettingsSystem } from '#components';
import type { Component } from 'vue';
import type { SettingsSectionId } from '~/composables/useSettingsSection';

const SECTION_COMPONENTS: Record<SettingsSectionId, Component> = {
  'home-assistant': LazyTabSettingsHomeAssistant,
  system: LazyTabSettingsSystem
};

const route = useRoute();
const router = useRouter();
const { activeSection } = useSettingsSection();

function clearSectionQuery () {
  router.replace({ query: { ...route.query, [SETTINGS_SECTION_QUERY_KEY]: undefined } });
}

watch(() => route.query[SETTINGS_SECTION_QUERY_KEY], value => {
  if (value !== undefined && !isSettingsSectionId(value)) {
    clearSectionQuery();
  }
}, { immediate: true });

onBeforeUnmount(clearSectionQuery);
</script>
