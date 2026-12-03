<template>
  <li
    :data-id="`app-queue-item-${item.item_id}`"
    :class="['relative flex shrink-0 items-center gap-3 overflow-hidden', flat ? 'px-4 py-3' : 'bg-accented/25 p-3 dark:bg-elevated/75']"
  >
    <span class="flex size-6 shrink-0 items-center justify-center text-sm text-muted tabular-nums">
      <UIcon
        v-if="indicator"
        :name="indicator.icon"
        :class="['size-5', indicator.class]"
      />
      <template v-else>{{ position }}</template>
    </span>

    <TabAppQueueAppIcon
      :app-id="item.app_id"
      class="size-10"
    />

    <div class="min-w-0 flex-1">
      <TabAppQueueTruncatedText
        :text="title"
        class="font-medium"
      />

      <p :class="['truncate text-sm', statusClass]">
        {{ statusLabel }}
      </p>
    </div>

    <span class="flex h-8 shrink-0 items-center justify-end gap-2">
      <UTooltip
        v-if="state === 'pending'"
        text="Cancel"
      >
        <UButton
          :data-id="`app-queue-item-${item.item_id}-cancel-button`"
          icon="i-bi-cross"
          color="neutral"
          variant="ghost"
          :loading="cancelling"
          aria-label="Cancel operation"
          @click="emit('cancel')"
        />
      </UTooltip>
      <template v-else-if="state === 'active'">
        <span
          v-if="downloadProgress !== null"
          class="text-sm text-muted tabular-nums"
        >
          {{ downloadProgress }}%
        </span>

        <UTooltip text="A running operation can't be cancelled">
          <span>
            <UButton
              :data-id="`app-queue-item-${item.item_id}-cancel-button`"
              icon="i-bi-cross"
              color="neutral"
              variant="ghost"
              disabled
              aria-label="A running operation can't be cancelled"
            />
          </span>
        </UTooltip>
      </template>
      <UButton
        v-else-if="state === 'success' && item.operation.type === 'install' && !launched"
        :data-id="`app-queue-item-${item.item_id}-launch-button`"
        label="Launch"
        icon="i-bi-play-fill"
        color="neutral"
        variant="outline"
        size="sm"
        :loading="launching"
        @click="emit('launch')"
      />
    </span>

    <UProgress
      :model-value="progress"
      :color="progressColor"
      size="xs"
      :aria-label="`${title}: ${statusLabel}`"
      :class="['absolute inset-x-0 bottom-0', hasProgressBar ? '' : 'invisible']"
      :ui="{ base: 'rounded-none bg-transparent', indicator: 'rounded-none' }"
    />
  </li>
</template>

<script setup lang="ts">
import type { AppQueueEntry, AppQueueFinishedEntry } from '@/stores/appQueueStore';

type RowState = 'pending' | 'active' | 'success' | 'cancelled' | 'error' | 'unknown';

interface RowIndicator {
  icon: string;
  class: string;
}

const props = defineProps<{
  item: AppQueueEntry | AppQueueFinishedEntry;
  position?: number;
  cancelling?: boolean;
  launching?: boolean;
  launched?: boolean;
  flat?: boolean;
}>();

const emit = defineEmits<{
  cancel: [];
  launch: [];
}>();

const INDICATORS: Partial<Record<RowState, RowIndicator>> = {
  active: { icon: 'i-busy-loader', class: 'animate-spin text-primary' },
  success: { icon: 'i-bi-checkmark-circle-fill', class: 'text-success' },
  cancelled: { icon: 'i-bi-cross-circle-fill', class: 'text-dimmed' },
  error: { icon: 'i-bi-error-fill', class: 'text-error' },
  unknown: { icon: 'i-bi-checkmark-circle', class: 'text-muted' }
};

const PROGRESS_BAR_STATES: RowState[] = ['active', 'success', 'error'];

const appQueueStore = useAppQueueStore();

const title = computed(() => appQueueStore.appTitle(props.item.app_id));

const state = computed<RowState>(() => {
  if (!('outcome' in props.item)) {
    return props.item.status === 'in_progress' ? 'active' : 'pending';
  }

  const { outcome } = props.item;

  if (outcome.kind === 'error') {
    return outcome.error === 'cancelled' ? 'cancelled' : 'error';
  }

  return outcome.kind;
});

const indicator = computed(() => INDICATORS[state.value]);
const hasProgressBar = computed(() => PROGRESS_BAR_STATES.includes(state.value));

const downloadProgress = computed(() => ('outcome' in props.item ? null : appQueueDownloadProgress(props.item.step, props.item.progress)));

const progress = computed(() => {
  if (state.value === 'pending') {
    return 0;
  }

  return 'outcome' in props.item ? 100 : downloadProgress.value;
});

const progressColor = computed(() => (state.value === 'error' ? 'error' : 'success'));

const statusLabel = computed(() => {
  if ('outcome' in props.item) {
    return appQueueOutcomeLabel(props.item.operation.type, props.item.outcome);
  }

  if (props.item.status === 'pending') {
    return props.item.operation.type === 'install' ? 'Waiting to install' : 'Waiting to remove';
  }

  return props.item.step ? appQueueStepLabel(props.item.step) : 'Starting';
});

const statusClass = computed(() => {
  if (state.value === 'success') {
    return 'text-success';
  }

  if (state.value === 'error') {
    return 'text-error';
  }

  return 'text-toned';
});
</script>
