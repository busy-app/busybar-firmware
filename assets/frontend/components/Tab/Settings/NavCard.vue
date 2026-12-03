<template>
  <SectionCard
    :data-id="`settings-section-${props.section}`"
    :ui="{ body: 'p-0 sm:p-0' }"
  >
    <template #raw-body>
      <UButton
        :data-id="`settings-section-${props.section}-open`"
        variant="ghost"
        color="neutral"
        trailing-icon="i-bi-chevron-right"
        class="w-full gap-4 rounded-3xl p-4 text-left text-xl font-normal sm:p-6"
        :ui="{ trailingIcon: 'size-6 text-muted' }"
        @click="openSection(props.section)"
      >
        <span class="size-14 shrink-0 rounded-full bg-accented/25 p-3.5 dark:bg-elevated">
          <UIcon
            :name="props.icon"
            class="size-7"
          />
        </span>
        <span class="min-w-0 grow truncate">{{ props.title }}</span>
      </UButton>
    </template>
  </SectionCard>
</template>

<script setup lang="ts">
import type { SettingsSectionId } from '~/composables/useSettingsSection';

const props = defineProps<{
  section: SettingsSectionId;
  icon: string;
  title: string;
}>();

const { openSection } = useSettingsSection();
</script>
