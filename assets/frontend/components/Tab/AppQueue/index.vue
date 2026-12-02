<template>
  <div class="flex flex-col gap-4">
    <TabAppQueueCard ref="queueCard" />

    <div class="sticky top-4 z-10 -mb-4 h-0">
      <Transition
        enter-from-class="opacity-0 -translate-y-4"
        enter-active-class="transition duration-300 ease-out motion-reduce:transition-none"
        leave-active-class="transition duration-200 ease-in motion-reduce:transition-none"
        leave-to-class="opacity-0 -translate-y-4"
      >
        <TabAppQueueMini v-if="showMini" />
      </Transition>
    </div>

    <TabAppQueueCatalogCard />
  </div>
</template>

<script setup lang="ts">
import { DataStatus } from '@busy-app/busy-lib';
import type { AppQueueAddResultItem, AppQueueResultError } from '@busy-app/busy-lib';
import type { ComponentPublicInstance } from 'vue';
import type { AppQueueFinishedEntry } from '@/stores/appQueueStore';

const STICKY_TOP_PX = 16;
const RETRYABLE_ERRORS: AppQueueResultError[] = ['download', 'unpack', 'storage', 'timeout', 'internal'];
let queueCardObserver: IntersectionObserver | null = null;
let installedInBatch: AppQueueFinishedEntry[] = [];

const appQueueStore = useAppQueueStore();
const appsStore = useAppsStore();
const deviceStore = useDeviceStore();
const stateStreamStore = useStateStreamStore();
const wifiStore = useWifiStore();
const toast = useToast();

const queueCard = useTemplateRef<ComponentPublicInstance>('queueCard');
const isQueueCardScrolledAway = ref(false);

const showMini = computed(() => appQueueStore.hasRows && isQueueCardScrolledAway.value);
const isWifiConnected = computed(() => wifiStore.wifi?.state === 'connected');

function observeQueueCard () {
  const element = queueCard.value?.$el;

  if (!(element instanceof HTMLElement)) {
    return;
  }

  queueCardObserver = new IntersectionObserver(([entry]) => {
    isQueueCardScrolledAway.value = Boolean(entry && !entry.isIntersecting && entry.boundingClientRect.top < 0);
  }, { rootMargin: `-${STICKY_TOP_PX}px 0px 0px 0px` });
  queueCardObserver.observe(element);
}

function showError (title: string, error: unknown) {
  toast.add({
    title,
    description: error instanceof Error ? error.message : undefined,
    icon: 'i-bi-error-fill',
    color: 'error'
  });
}

async function runRetry (action: () => Promise<AppQueueAddResultItem[]>) {
  try {
    const [result] = await action();

    if (result?.error) {
      showError('Not added to the queue', new Error(appQueueEnqueueErrorLabel(result.error)));
    }
  } catch (error) {
    showError('Not added to the queue', error);
  }
}

function failureActions (entry: AppQueueFinishedEntry, error: AppQueueResultError) {
  if (error === 'app_running') {
    return [{ label: 'Quit app and retry', color: 'neutral' as const, variant: 'outline' as const, onClick: () => runRetry(() => appQueueStore.quitAndRetry(entry)) }];
  }

  if (RETRYABLE_ERRORS.includes(error) && appQueueStore.retryOperationFor(entry)) {
    return [{ label: 'Retry', color: 'neutral' as const, variant: 'outline' as const, onClick: () => runRetry(() => appQueueStore.retry(entry)) }];
  }

  return undefined;
}

function notifyFailure (entry: AppQueueFinishedEntry, error: AppQueueResultError) {
  toast.add({
    title: entry.operation.type === 'install' ? 'Install failed' : 'Removal failed',
    description: `${appQueueStore.appTitle(entry.app_id)}: ${appQueueResultErrorLabel(error)}`,
    icon: 'i-bi-error-fill',
    color: 'error',
    actions: failureActions(entry, error)
  });
}

function notifyInstalledBatch () {
  const entries = installedInBatch;
  installedInBatch = [];

  if (entries.length === 0) {
    return;
  }

  const [entry] = entries;

  if (entries.length === 1 && entry) {
    toast.add({
      title: 'App installed',
      description: appQueueStore.appTitle(entry.app_id),
      icon: 'i-bi-checkmark-circle-fill',
      color: 'success'
    });
    return;
  }

  toast.add({
    title: `${entries.length} apps installed`,
    description: entries.map(installed => appQueueStore.appTitle(installed.app_id)).join(', '),
    icon: 'i-bi-checkmark-circle-fill',
    color: 'success'
  });
}

function handleFinished (entry: AppQueueFinishedEntry | null) {
  if (!entry) {
    return;
  }

  const { outcome } = entry;

  if (outcome.kind === 'error' && outcome.error !== 'cancelled') {
    notifyFailure(entry, outcome.error);
  } else if (outcome.kind === 'success' && entry.operation.type === 'install') {
    installedInBatch.push(entry);
  }

  if (appQueueStore.items.length === 0) {
    notifyInstalledBatch();
  }
}

async function loadCatalog () {
  await Promise.allSettled([
    appQueueStore.fetchCatalog(),
    appQueueStore.loadCatalogIndex()
  ]);
}

async function resyncQueue () {
  await deviceStore.fetchApiVersion();
  await appQueueStore.initializeQueue();
}

watch(() => appQueueStore.lastFinished, handleFinished);

watch(isWifiConnected, isConnected => {
  if (isConnected) {
    loadCatalog();
  }
});

watch(() => stateStreamStore.streamStatus?.data.status, (status, previousStatus) => {
  if (status === DataStatus.ACTIVE && previousStatus && previousStatus !== DataStatus.ACTIVE) {
    resyncQueue();
  }
});

onMounted(async () => {
  observeQueueCard();
  window.addEventListener('device-reconnected', resyncQueue);

  await Promise.allSettled([
    appQueueStore.initializeQueue(),
    isWifiConnected.value ? loadCatalog() : Promise.resolve(),
    appsStore.apps.length > 0 ? Promise.resolve() : appsStore.fetchApps()
  ]);
});

onBeforeUnmount(() => {
  queueCardObserver?.disconnect();
  window.removeEventListener('device-reconnected', resyncQueue);
});
</script>
