<template>
  <SectionCard
    data-id="app-queue-section-catalog"
    title="Catalog"
    icon="i-bi-apps-add"
    :ui="{ title: 'font-medium' }"
  >
    <template #actions>
      <div class="flex items-center gap-2">
        <UButton
          v-if="appQueueStore.updatableApps.length > 0 && appQueueStore.isQueueSupported !== false"
          data-id="app-queue-section-catalog-update-all-button"
          :label="`Update all (${appQueueStore.updatableApps.length})`"
          icon="i-bi-refresh"
          :loading="updatingAll"
          @click="handleUpdateAll"
        />

        <UTooltip
          v-if="isWifiConnected"
          text="Refresh"
        >
          <UButton
            data-id="app-queue-section-catalog-refresh-button"
            icon="i-bi-refresh"
            color="neutral"
            variant="outline"
            :loading="appQueueStore.catalogLoading"
            aria-label="Refresh catalog"
            @click="appQueueStore.fetchCatalog()"
          />
        </UTooltip>
      </div>
    </template>

    <template #raw-body>
      <div class="flex flex-col gap-4">
        <section
          v-if="isWifiDisconnected"
          data-id="app-queue-section-catalog-no-wifi"
          class="flex flex-col items-center justify-center gap-2 rounded-xl border border-dashed border-accented py-8 text-center"
        >
          <UIcon
            name="i-bi-wifi-off"
            class="size-8 text-muted"
          />
          <p class="text-muted">
            BUSY Bar is not connected to Wi-Fi
          </p>
          <p class="max-w-96 text-sm text-balance text-dimmed">
            Connect BUSY Bar to Wi-Fi to browse and download apps from the catalog.
          </p>
          <UButton
            data-id="app-queue-section-catalog-no-wifi-network-button"
            label="Go to Network"
            trailing-icon="i-bi-arrow-right"
            color="neutral"
            variant="outline"
            class="mt-2"
            @click="openNetworkTab"
          />
        </section>

        <TabAppQueueNotice
          v-else-if="appQueueStore.catalogError"
          data-id="app-queue-section-catalog-error"
          icon="i-bi-alert"
          icon-class="text-muted"
          title="Catalog is unavailable"
          description="Couldn't load the apps catalog. Check your internet connection and try again."
          action-label="Retry"
          action-icon="i-bi-refresh"
          @action="appQueueStore.fetchCatalog()"
        />

        <template v-else>
          <UInput
            v-model="search"
            data-id="app-queue-section-catalog-search"
            icon="i-bi-search"
            placeholder="Search all apps"
            :loading="appQueueStore.catalogLoading && appQueueStore.catalogApps.length > 0"
            class="w-full"
            :ui="{ trailing: 'pe-1' }"
          >
            <template
              v-if="search"
              #trailing
            >
              <UButton
                data-id="app-queue-section-catalog-search-clear-button"
                icon="i-bi-cross"
                color="neutral"
                variant="link"
                size="sm"
                aria-label="Clear search"
                @click="() => { search = ''; }"
              />
            </template>
          </UInput>

          <ul
            v-if="(appQueueStore.catalogLoading || !appQueueStore.catalogLoaded) && appQueueStore.catalogApps.length === 0"
            data-id="app-queue-section-catalog-loading"
            class="flex flex-col gap-2"
            aria-busy="true"
            aria-label="Loading catalog"
          >
            <li
              v-for="index in SKELETON_ROWS_COUNT"
              :key="index"
              class="flex items-center gap-3 rounded-xl border border-default p-3"
            >
              <USkeleton class="size-10 shrink-0 rounded-lg" />
              <span class="flex min-w-0 flex-1 flex-col gap-2">
                <USkeleton class="h-4 w-1/3 rounded-full" />
                <USkeleton class="h-3 w-2/3 rounded-full" />
                <USkeleton class="h-3 w-1/4 rounded-full" />
              </span>
              <USkeleton class="h-8 w-24 shrink-0 rounded-md" />
            </li>
          </ul>

          <p
            v-else-if="appQueueStore.catalogLoaded && appQueueStore.catalogApps.length === 0"
            data-id="app-queue-section-catalog-empty"
            class="py-8 text-center text-muted"
          >
            {{ appQueueStore.catalogQuery ? 'No apps match the search' : 'No apps in the catalog' }}
          </p>

          <ul
            v-else
            class="flex flex-col gap-2"
          >
            <TabAppQueueCatalogApp
              v-for="app in appQueueStore.catalogApps"
              :key="app.id"
              :app="app"
            />
          </ul>

          <UButton
            v-if="appQueueStore.hasMoreCatalogApps"
            data-id="app-queue-section-catalog-load-more-button"
            label="Load more"
            color="neutral"
            variant="outline"
            class="self-center"
            :loading="appQueueStore.catalogLoading"
            @click="appQueueStore.loadMoreCatalog()"
          />
        </template>
      </div>
    </template>
  </SectionCard>
</template>

<script setup lang="ts">
const SEARCH_DEBOUNCE_MS = 300;
const SKELETON_ROWS_COUNT = 5;
let searchTimer: ReturnType<typeof setTimeout> | undefined;

const appQueueStore = useAppQueueStore();
const tabStore = useTabStore();
const wifiStore = useWifiStore();
const toast = useToast();

const search = ref(appQueueStore.catalogQuery);
const updatingAll = ref(false);

const isWifiConnected = computed(() => wifiStore.wifi?.state === 'connected');
const isWifiDisconnected = computed(() => Boolean(wifiStore.wifi) && !isWifiConnected.value);

function clearSearchTimer () {
  if (searchTimer) {
    clearTimeout(searchTimer);
    searchTimer = undefined;
  }
}

function openNetworkTab () {
  tabStore.currentTab = 'network';
}

async function handleUpdateAll () {
  updatingAll.value = true;

  try {
    const results = await appQueueStore.updateAll();
    const rejectedCount = results.filter(result => result.error).length;

    if (rejectedCount > 0) {
      toast.add({
        title: `${rejectedCount} of ${results.length} updates not added to the queue`,
        icon: 'i-bi-error-fill',
        color: 'error'
      });
    }
  } catch (error) {
    toast.add({
      title: 'Updates not added to the queue',
      description: error instanceof Error ? error.message : undefined,
      icon: 'i-bi-error-fill',
      color: 'error'
    });
  } finally {
    updatingAll.value = false;
  }
}

watch(search, value => {
  clearSearchTimer();
  searchTimer = setTimeout(() => {
    searchTimer = undefined;
    appQueueStore.searchCatalog(value);
  }, SEARCH_DEBOUNCE_MS);
});

onBeforeUnmount(clearSearchTimer);
</script>
