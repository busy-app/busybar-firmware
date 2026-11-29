<template>
  <SectionCard
    data-id="app-queue-section-catalog"
    title="Catalog"
    subtitle="Add apps from the BUSY apps catalog to the queue"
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

        <UTooltip text="Refresh">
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
        <UAlert
          v-if="appQueueStore.catalogError"
          data-id="app-queue-section-catalog-error"
          title="Catalog is unavailable"
          description="Couldn't load the apps catalog. Check your internet connection and try again."
          icon="i-bi-alert"
          color="neutral"
          variant="subtle"
          :actions="[{ label: 'Retry', color: 'neutral', variant: 'outline', onClick: () => appQueueStore.fetchCatalog() }]"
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

          <p
            v-if="appQueueStore.catalogLoading && appQueueStore.catalogApps.length === 0"
            data-id="app-queue-section-catalog-loading"
            class="flex items-center justify-center gap-2 py-8 text-muted"
          >
            <UIcon
              name="i-busy-loader"
              class="size-5 animate-spin"
            />
            <span>Loading catalog…</span>
          </p>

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
let searchTimer: ReturnType<typeof setTimeout> | undefined;

const appQueueStore = useAppQueueStore();
const toast = useToast();

const search = ref(appQueueStore.catalogQuery);
const updatingAll = ref(false);

function clearSearchTimer () {
  if (searchTimer) {
    clearTimeout(searchTimer);
    searchTimer = undefined;
  }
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
