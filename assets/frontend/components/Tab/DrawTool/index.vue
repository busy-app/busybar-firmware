<template>
  <TabDrawToolStatusGallery
    v-if="!isEditorOpen"
    @new-status="openEditor"
  />

  <TabDrawToolEditor
    v-else
    @back="handleEditorBack"
  />
</template>

<script setup lang="ts">
const dts = useDrawToolStore();
const bts = useBusyThemeStore();
const editorStore = useDrawToolEditorStore();

const isEditorOpen = ref(false);
const statusDirectoryRefreshTimer = ref<NodeJS.Timeout | null>(null);

const STATUS_DIRECTORY_REFRESH_INTERVAL_MS = 30000;

async function refreshStatuses (options?: { silent?: boolean }) {
  await dts.refreshStatusDirectory(options);
  await bts.refreshThemes({ force: !options?.silent });
}

function openEditor () {
  editorStore.resetEditor();
  isEditorOpen.value = true;
}

async function handleEditorBack () {
  isEditorOpen.value = false;
  await refreshStatuses();
}

onMounted(async () => {
  await refreshStatuses();

  statusDirectoryRefreshTimer.value = setInterval(async () => {
    await refreshStatuses({ silent: true });
  }, STATUS_DIRECTORY_REFRESH_INTERVAL_MS);
});

onBeforeUnmount(() => {
  if (statusDirectoryRefreshTimer.value !== null) {
    window.clearInterval(statusDirectoryRefreshTimer.value);
  }
});
</script>
