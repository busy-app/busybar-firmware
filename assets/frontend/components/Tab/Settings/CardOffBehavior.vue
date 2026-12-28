<template>
  <article
    data-id="settings-section-off-behavior"
    class="flex flex-col gap-5 rounded-3xl bg-elevated/50 p-6 ring-1 ring-glass"
  >
    <div class="flex flex-wrap items-center gap-x-3 gap-y-4">
      <div class="flex min-w-0 grow basis-64 items-center gap-3">
        <UIcon
          name="i-bi-off-behavior"
          class="size-6 shrink-0"
        />
        <div class="flex min-w-0 flex-col gap-1">
          <h3 class="font-medium">OFF behavior</h3>
          <p class="text-sm text-muted">What BUSY Bar does when switched to OFF</p>
        </div>
      </div>

      <UButton
        variant="link"
        class="ml-auto shrink-0 gap-1.5 p-0 font-normal whitespace-nowrap"
        :href="appConfig.links.offBehaviorDocs"
        target="_blank"
      >
        <span class="underline">Learn more</span>
        <UIcon
          name="i-bi-open-in-new"
          class="size-5"
        />
      </UButton>
    </div>

    <div class="flex flex-col gap-1">
      <div class="flex min-h-15 items-center gap-2 rounded-lg bg-accented/25 p-4">
        <span class="grow truncate font-medium">Mode</span>
        <USelect
          :model-value="powerStore.sleepSettings?.sleep"
          data-id="settings-section-off-behavior-mode"
          :items="MODE_ITEMS"
          :disabled="!powerStore.sleepSettings || saving"
          v-bind="SELECT_PROPS"
          @update:model-value="setMode"
        />
      </div>

      <div
        v-if="powerStore.sleepSettings?.sleep === 'after_holdoff'"
        class="flex min-h-15 items-center gap-2 rounded-lg bg-accented/25 p-4"
      >
        <span class="grow truncate font-medium">Power off in</span>
        <USelect
          :model-value="powerStore.sleepSettings.sleep_holdoff"
          data-id="settings-section-off-behavior-delay"
          :items="delayItems"
          :disabled="saving"
          v-bind="SELECT_PROPS"
          @update:model-value="setDelay"
        />
      </div>
    </div>
  </article>
</template>

<script setup lang="ts">
import type { SleepMode } from '~/stores/powerStore';

interface SelectItem<T> {
  label: string;
  value: T;
}

const MS_IN_MINUTE = 60_000;
const DELAY_MIN_MINUTES = 5;
const DELAY_MAX_MINUTES = 4 * 60;
const DELAY_STEP_MINUTES = 5;
const DELAY_DEFAULT_MS = 30 * MS_IN_MINUTE;

const MODE_ITEMS: SelectItem<SleepMode>[] = [
  { label: 'Screen off', value: 'never' },
  { label: 'Power off', value: 'after_holdoff' }
];

const SELECT_PROPS = {
  variant: 'soft',
  size: 'sm',
  trailingIcon: 'i-ri-arrow-down-s-fill',
  style: GLASS_CONTROL_STYLE,
  class: 'h-7 w-fit min-w-18 shrink-0',
  ui: {
    base: 'text-sm font-medium text-highlighted ps-2 pe-2 py-1 gap-1 focus-visible:outline-2 focus-visible:outline-primary',
    trailing: 'static p-0 pe-0',
    trailingIcon: 'size-4',
    content: 'min-w-max',
    item: 'text-sm'
  }
} as const;

const powerStore = usePowerStore();
const appConfig = useAppConfig();

const saving = ref(false);

const delayItems = computed(() => {
  const items: SelectItem<number>[] = [];

  for (let minutes = DELAY_MIN_MINUTES; minutes <= DELAY_MAX_MINUTES; minutes += DELAY_STEP_MINUTES) {
    items.push({ label: formatDelay(minutes * MS_IN_MINUTE), value: minutes * MS_IN_MINUTE });
  }

  const currentDelay = powerStore.sleepSettings?.sleep_holdoff;
  if (currentDelay !== undefined && !items.some(item => item.value === currentDelay)) {
    items.push({ label: formatDelay(currentDelay), value: currentDelay });
    items.sort((a, b) => a.value - b.value);
  }

  return items;
});

function formatDelay (delayMs: number) {
  const totalMinutes = Math.round(delayMs / MS_IN_MINUTE);
  const hours = Math.floor(totalMinutes / 60);
  const minutes = totalMinutes % 60;

  if (hours === 0) {
    return `${minutes} min`;
  }

  return minutes === 0 ? `${hours} h` : `${hours} h ${minutes} min`;
}

async function saveSleepSettings (patch: Partial<NonNullable<typeof powerStore.sleepSettings>>) {
  if (!powerStore.sleepSettings) {
    return;
  }

  saving.value = true;
  await powerStore.setSleepSettings({ ...powerStore.sleepSettings, ...patch });
  saving.value = false;
}

async function setMode (sleep: SleepMode) {
  await saveSleepSettings({
    sleep,
    sleep_holdoff: powerStore.sleepSettings?.sleep_holdoff ?? DELAY_DEFAULT_MS
  });
}

async function setDelay (sleepHoldoff: number) {
  await saveSleepSettings({ sleep_holdoff: sleepHoldoff });
}

onMounted(async () => {
  await powerStore.fetchSleepSettings();
  window.addEventListener('device-reconnected', powerStore.fetchSleepSettings);
});

onBeforeUnmount(() => {
  window.removeEventListener('device-reconnected', powerStore.fetchSleepSettings);
});
</script>
