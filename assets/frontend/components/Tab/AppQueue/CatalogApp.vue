<template>
  <li
    :data-id="`app-queue-catalog-app-${appId}`"
    class="flex flex-col gap-3 rounded-xl border border-default p-3 sm:flex-row sm:items-center"
  >
    <div class="flex min-w-0 flex-1 items-center gap-3">
      <TabAppQueueAppIcon
        :app-id="appId"
        class="size-10"
      />

      <div class="min-w-0 flex-1">
        <TabAppQueueTruncatedText
          :text="title"
          class="font-medium"
        />

        <TabAppQueueTruncatedText
          v-if="description"
          :text="description"
          class="text-sm text-toned"
        />

        <p
          v-if="showFinished"
          :class="['flex items-center gap-1 text-sm', finishedClass]"
        >
          <UIcon
            :name="finishedIcon"
            class="size-4 shrink-0"
          />
          <span class="truncate">{{ finishedLabel }}</span>
        </p>
        <p
          v-else
          :class="['flex min-w-0 items-center gap-1 text-sm', isCompatible ? 'text-muted' : 'text-warning']"
        >
          <span class="shrink-0">{{ authorLabel }}</span>
          <UTooltip
            v-if="app.is_official"
            text="Official app"
          >
            <span class="flex shrink-0">
              <UIcon
                name="i-bi-verified-fill"
                class="relative top-px size-4 text-primary"
                aria-label="Official app"
              />
            </span>
          </UTooltip>
          <TabAppQueueTruncatedText
            tag="span"
            :text="`\u2022 ${meta}`"
            class="min-w-0"
          />
        </p>
      </div>
    </div>

    <div class="flex h-10 shrink-0 items-center justify-end gap-2 sm:w-56">
      <span
        v-if="queueItem"
        class="flex w-full items-center gap-2"
      >
        <span class="flex min-w-0 flex-1 flex-col gap-1.5">
          <span class="flex justify-between text-xs text-muted tabular-nums">
            <span class="truncate">{{ queueStatusLabel }}</span>
            <span v-if="downloadProgress !== null">{{ downloadProgress }}%</span>
          </span>
          <UProgress
            :model-value="queueItem.status === 'pending' ? 0 : downloadProgress"
            color="success"
            size="xs"
            :aria-label="`${title}: ${queueStatusLabel}`"
          />
        </span>

        <span
          v-if="queueItem.status === 'pending'"
          class="flex size-8 shrink-0 items-center justify-center"
        >
          <UTooltip text="Cancel">
            <UButton
              :data-id="`app-queue-catalog-app-${appId}-cancel-button`"
              icon="i-bi-cross"
              color="neutral"
              variant="ghost"
              :loading="cancelling"
              aria-label="Cancel operation"
              @click="handleCancel"
            />
          </UTooltip>
        </span>
      </span>

      <template v-else>
        <template v-if="!installedVersion || hasUpdate">
          <UButton
            v-if="!isCompatible"
            :data-id="`app-queue-catalog-app-${appId}-update-firmware-button`"
            label="Update firmware"
            icon="i-bi-firmware"
            color="neutral"
            variant="outline"
            @click="openFirmwareTab"
          />
          <UTooltip
            v-else
            :text="installHint"
            :delay-duration="0"
          >
            <UButton
              v-if="hasUpdate"
              :data-id="`app-queue-catalog-app-${appId}-update-button`"
              label="Update"
              icon="i-bi-refresh"
              :loading="enqueueing === 'install'"
              :disabled="isInstallDisabled"
              @click="enqueue('install')"
            />
            <UButton
              v-else
              :data-id="`app-queue-catalog-app-${appId}-install-button`"
              label="Install"
              icon="i-bi-download"
              color="neutral"
              variant="outline"
              :loading="enqueueing === 'install'"
              :disabled="isInstallDisabled"
              @click="enqueue('install')"
            />
          </UTooltip>
        </template>

        <UButton
          v-if="installedVersion"
          :data-id="`app-queue-catalog-app-${appId}-remove-button`"
          label="Remove"
          icon="i-bi-trash"
          color="error"
          variant="ghost"
          :loading="enqueueing === 'remove'"
          :disabled="areActionsDisabled"
          @click="() => { showRemoveModal = true; }"
        />
      </template>
    </div>

    <ModalGeneric
      v-model:open="showRemoveModal"
      :data-id="`modal-app-queue-remove-${appId}`"
      title="Remove this app?"
      :description="`${title} will be removed from your BUSY Bar.`"
      :primary-action-props="{
        label: 'Remove app',
        variant: 'soft',
        color: 'error',
        onClick: confirmRemove
      }"
      :secondary-action-props="{
        label: 'Cancel',
        variant: 'ghost',
        onClick: () => { showRemoveModal = false; }
      }"
    />
  </li>
</template>

<script setup lang="ts">
import type { AppQueueOperationType, AppQueueRequestOperation } from '@busy-app/busy-lib';
import type { CatalogApplication } from '@/util/catalog';

const props = defineProps<{
  app: CatalogApplication;
}>();

const FINISHED_LABEL_DISPLAY_MS = 3000;
let finishedLabelTimer: ReturnType<typeof setTimeout> | undefined;

const appQueueStore = useAppQueueStore();
const appsStore = useAppsStore();
const tabStore = useTabStore();
const toast = useToast();

const enqueueing = ref<AppQueueOperationType>();
const cancelling = ref(false);
const isFinishedLabelExpired = ref(false);
const showRemoveModal = ref(false);

const appId = computed(() => catalogAppId(props.app));
const title = computed(() => props.app.current_version?.name ?? appId.value);
const catalogVersion = computed(() => props.app.current_version?.version);
const description = computed(() => props.app.current_version?.short_description ?? undefined);
const isCompatible = computed(() => appQueueStore.isCatalogAppCompatible(props.app));
const areActionsDisabled = computed(() => enqueueing.value !== undefined || appQueueStore.isQueueSupported === false);
const installHint = computed(() => (appQueueStore.isBarWifiDisconnected ? CATALOG_WIFI_REQUIRED_HINT : ''));
const isInstallDisabled = computed(() => areActionsDisabled.value || appQueueStore.isBarWifiDisconnected);
const queueItem = computed(() => appQueueStore.itemByApp.get(appId.value));
const finished = computed(() => appQueueStore.recentlyFinished[appId.value]);
const showFinished = computed(() => Boolean(finished.value) && !isFinishedLabelExpired.value && !queueItem.value && !enqueueing.value);

const installedVersion = computed(() => {
  if (finished.value?.outcome.kind === 'success') {
    return finished.value.operation.type === 'install'
      ? finished.value.operation.version ?? catalogVersion.value
      : undefined;
  }

  return appsStore.apps.find(app => app.id === appId.value)?.version;
});

const hasUpdate = computed(() => isNewerVersion(catalogVersion.value, installedVersion.value));

const authorLabel = computed(() => (props.app.author ? `@${props.app.author}` : 'Unknown author'));

const meta = computed(() => {
  const version = hasUpdate.value
    ? `v${installedVersion.value} \u2192 v${catalogVersion.value}`
    : `v${installedVersion.value ?? catalogVersion.value}`;
  const parts = [version];

  if (props.app.downloads) {
    parts.push(formatInstallCount(props.app.downloads));
  }

  if (!isCompatible.value) {
    parts.push('Requires newer firmware');
  }

  return parts.join(' \u2022 ');
});

const queueStatusLabel = computed(() => {
  if (!queueItem.value) {
    return '';
  }

  if (queueItem.value.status === 'pending') {
    return `Queued #${appQueueStore.pendingPosition(queueItem.value.item_id)}`;
  }

  return queueItem.value.step ? appQueueStepLabel(queueItem.value.step) : 'Starting';
});

const downloadProgress = computed(() => appQueueDownloadProgress(queueItem.value?.step, queueItem.value?.progress));

const finishedLabel = computed(() => (finished.value ? appQueueOutcomeLabel(finished.value.operation.type, finished.value.outcome) : ''));

const finishedIcon = computed(() => {
  const outcome = finished.value?.outcome;

  if (outcome?.kind === 'success') {
    return 'i-bi-checkmark-circle-fill';
  }

  if (outcome?.kind === 'error' && outcome.error !== 'cancelled') {
    return 'i-bi-error-fill';
  }

  return 'i-bi-info';
});

const finishedClass = computed(() => {
  const outcome = finished.value?.outcome;

  if (outcome?.kind === 'success') {
    return 'text-success';
  }

  if (outcome?.kind === 'error' && outcome.error !== 'cancelled') {
    return 'text-error';
  }

  return 'text-muted';
});

function showEnqueueError (description: string) {
  toast.add({
    title: 'Not added to the queue',
    description: `${title.value}: ${description}`,
    icon: 'i-bi-error-fill',
    color: 'error'
  });
}

async function enqueue (type: AppQueueOperationType) {
  const operation: AppQueueRequestOperation | null = type === 'install'
    ? catalogInstallOperation(props.app)
    : { type: 'remove' };

  if (!operation) {
    showEnqueueError('the catalog has no package for this version');
    return;
  }

  enqueueing.value = type;

  try {
    const [result] = await appQueueStore.addOperations([{ app_id: appId.value, operation }]);

    if (result?.error) {
      showEnqueueError(appQueueEnqueueErrorLabel(result.error));
    }
  } catch (error) {
    showEnqueueError(error instanceof Error ? error.message : 'request failed');
  } finally {
    enqueueing.value = undefined;
  }
}

function openFirmwareTab () {
  tabStore.currentTab = 'firmware';
}

async function confirmRemove () {
  showRemoveModal.value = false;
  await enqueue('remove');
}

function clearFinishedLabelTimer () {
  if (finishedLabelTimer) {
    clearTimeout(finishedLabelTimer);
    finishedLabelTimer = undefined;
  }
}

function restartFinishedLabelTimer () {
  clearFinishedLabelTimer();
  isFinishedLabelExpired.value = false;
  finishedLabelTimer = setTimeout(() => {
    finishedLabelTimer = undefined;
    isFinishedLabelExpired.value = true;
  }, FINISHED_LABEL_DISPLAY_MS);
}

async function handleCancel () {
  if (!queueItem.value) {
    return;
  }

  cancelling.value = true;

  try {
    await appQueueStore.cancelItem(queueItem.value.item_id);
  } catch (error) {
    toast.add({
      title: 'Failed to cancel',
      description: error instanceof Error ? error.message : undefined,
      icon: 'i-bi-error-fill',
      color: 'error'
    });
  } finally {
    cancelling.value = false;
  }
}

watch(finished, entry => {
  if (entry) {
    restartFinishedLabelTimer();
  }
});

onBeforeUnmount(clearFinishedLabelTimer);
</script>
