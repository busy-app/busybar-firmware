<template>
  <SectionCard
    :data-id="`settings-section-${props.section}`"
    :title="props.title"
    :ui="{ titleWrapper: 'gap-2' }"
  >
    <template #leading-actions>
      <SectionBackButton
        :data-id="`settings-section-${props.section}-back-button`"
        @click="closeSection"
      />
    </template>

    <template
      v-if="$slots.actions"
      #actions
    >
      <slot name="actions" />
    </template>

    <template
      v-if="$slots.body"
      #raw-body
    >
      <slot name="body" />
    </template>
  </SectionCard>
</template>

<script setup lang="ts">
import type { SettingsSectionId } from '~/composables/useSettingsSection';

const props = defineProps<{
  section: SettingsSectionId;
  title: string;
}>();

const { closeSection } = useSettingsSection();

onMounted(() => {
  window.scrollTo({ top: 0 });
});
</script>
