<template>
  <SectionCard
    data-id="app-queue-section-queue"
    title="App queue"
    :subtitle="subtitle"
    icon="i-bi-layer-down"
    :ui="{ title: 'font-medium' }"
  >
    <template #actions>
      <div class="flex items-center gap-2">
        <UTooltip text="Refresh">
          <UButton
            data-id="app-queue-section-queue-refresh-button"
            icon="i-bi-refresh"
            color="neutral"
            variant="outline"
            :loading="appQueueStore.queueLoading"
            aria-label="Refresh queue"
            @click="appQueueStore.refreshQueue()"
          />
        </UTooltip>

        <UTooltip
          v-if="appQueueStore.pendingItems.length > 0"
          text="The running operation will finish"
        >
          <UButton
            data-id="app-queue-section-queue-cancel-all-button"
            label="Cancel waiting"
            icon="i-bi-cross"
            color="neutral"
            variant="ghost"
            :loading="cancellingAll"
            @click="handleCancelAll"
          />
        </UTooltip>
      </div>
    </template>

    <template #raw-body>
      <p
        class="sr-only"
        aria-live="polite"
      >
        {{ announcement }}
      </p>

      <UAlert
        v-if="appQueueStore.isQueueSupported === false"
        data-id="app-queue-section-queue-unsupported"
        title="Update firmware to use the app queue"
        description="This BUSY Bar firmware can't install apps from the catalog yet."
        icon="i-bi-firmware"
        color="warning"
        variant="subtle"
        :actions="[{ label: 'Go to Firmware', color: 'neutral', variant: 'outline', onClick: openFirmwareTab }]"
      />

      <UAlert
        v-else-if="appQueueStore.queueError"
        data-id="app-queue-section-queue-error"
        :description="appQueueStore.queueError"
        icon="i-bi-alert"
        color="error"
        variant="subtle"
        :actions="[{ label: 'Retry', color: 'neutral', variant: 'outline', onClick: () => appQueueStore.refreshQueue() }]"
      />

      <template v-else>
        <Transition v-bind="EMPTY_TRANSITION">
          <section
            v-if="!appQueueStore.hasRows && appQueueStore.queueLoaded"
            data-id="app-queue-section-queue-empty"
            class="flex flex-col items-center justify-center gap-2 rounded-xl border border-dashed border-accented py-8 text-center"
          >
            <UIcon
              name="i-bi-layer-down"
              class="size-8 text-muted"
            />
            <p class="text-muted">
              Queue is empty
            </p>
            <p class="max-w-96 text-sm text-balance text-dimmed">
              Apps you install, update or remove show up here.
            </p>
          </section>
        </Transition>

        <TabAppQueueList :max-visible="VISIBLE_ROWS_MAX_COUNT" />
      </template>
    </template>
  </SectionCard>
</template>

<script setup lang="ts">
const VISIBLE_ROWS_MAX_COUNT = 5;
const EMPTY_TRANSITION = collapseTransition();

const appQueueStore = useAppQueueStore();
const tabStore = useTabStore();
const toast = useToast();

const cancellingAll = ref(false);

const subtitle = computed(() => {
  const count = appQueueStore.items.length;

  if (count === 0) {
    return 'Runs one operation at a time';
  }

  return `${count} ${count === 1 ? 'operation' : 'operations'} in queue`;
});

const announcement = computed(() => {
  const activeItem = appQueueStore.items.find(item => item.status === 'in_progress');

  if (activeItem) {
    return `${appQueueStore.appTitle(activeItem.app_id)}: ${activeItem.step ? appQueueStepLabel(activeItem.step) : 'Starting'}`;
  }

  const finished = appQueueStore.lastFinished;

  return finished ? `${appQueueStore.appTitle(finished.app_id)}: ${appQueueOutcomeLabel(finished.operation.type, finished.outcome)}` : '';
});

function openFirmwareTab () {
  tabStore.currentTab = 'firmware';
}

async function handleCancelAll () {
  cancellingAll.value = true;

  try {
    await appQueueStore.cancelAll();
  } catch (error) {
    toast.add({
      title: 'Failed to cancel',
      description: error instanceof Error ? error.message : undefined,
      icon: 'i-bi-error-fill',
      color: 'error'
    });
  } finally {
    cancellingAll.value = false;
  }
}
</script>
