<template>
  <TransitionGroup
    tag="ol"
    :class="flat ? 'flex flex-col divide-y divide-default' : 'rounded-group flex flex-col gap-1'"
    v-bind="ROW_TRANSITION"
  >
    <TabAppQueueItem
      v-for="row in visibleRows"
      :key="row.item_id"
      :item="row"
      :position="'outcome' in row ? undefined : appQueueStore.pendingPosition(row.item_id)"
      :cancelling="cancellingIds.has(row.item_id)"
      :launching="launchingIds.has(row.item_id)"
      :launched="appsStore.runningAppId === row.app_id"
      :flat="flat"
      @cancel="handleCancel(row.item_id)"
      @launch="handleLaunch(row.item_id, row.app_id)"
    />

    <li
      v-if="showMore && hiddenCount > 0"
      key="more"
      data-id="app-queue-more"
      class="flex h-12 shrink-0 items-center gap-3 bg-accented/25 px-3 text-sm text-toned dark:bg-elevated/75"
    >
      <span>+{{ hiddenCount }} more</span>
    </li>
  </TransitionGroup>
</template>

<script setup lang="ts">
import type { AppQueueItemId } from '@busy-app/busy-lib';

const props = withDefaults(defineProps<{
  maxVisible: number;
  showMore?: boolean;
  flat?: boolean;
}>(), {
  showMore: true,
  flat: false
});

const ROW_GAP_PX = 4;
const ROW_TRANSITION = collapseTransition(props.flat ? 0 : ROW_GAP_PX);

const appQueueStore = useAppQueueStore();
const appsStore = useAppsStore();
const toast = useToast();

const cancellingIds = ref(new Set<AppQueueItemId>());
const launchingIds = ref(new Set<AppQueueItemId>());

const rows = computed(() => [...appQueueStore.finishedRows, ...appQueueStore.items]);
const visibleRows = computed(() => rows.value.slice(0, props.maxVisible));
const hiddenCount = computed(() => rows.value.length - visibleRows.value.length);

async function handleLaunch (itemId: AppQueueItemId, appId: string) {
  launchingIds.value.add(itemId);

  try {
    await appsStore.launchApp(appId);
  } catch (error) {
    toast.add({
      title: 'Failed to launch the app',
      description: error instanceof Error ? error.message : undefined,
      icon: 'i-bi-error-fill',
      color: 'error'
    });
  } finally {
    launchingIds.value.delete(itemId);
  }
}

async function handleCancel (itemId: AppQueueItemId) {
  cancellingIds.value.add(itemId);

  try {
    await appQueueStore.cancelItem(itemId);
  } catch (error) {
    toast.add({
      title: 'Failed to cancel',
      description: error instanceof Error ? error.message : undefined,
      icon: 'i-bi-error-fill',
      color: 'error'
    });
  } finally {
    cancellingIds.value.delete(itemId);
  }
}
</script>
