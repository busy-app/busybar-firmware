<template>
  <TabSettingsSystemItem
    data-id="settings-section-debug"
    icon="i-bi-bug"
    title="Debug log"
  >
    <template #description>
      Download a debug log file for sharing with
      <ULink
        class="text-muted underline"
        href="https://go.busy.app/support"
        target="_blank"
      >
        support
      </ULink>
    </template>

    <template #action>
      <UButton
        data-id="settings-section-debug-download-button"
        class="justify-center rounded-full px-4 py-2.5"
        label="Download debug log"
        icon="i-bi-download"
        variant="soft"
        color="neutral"
        :loading="loading"
        @click="handleDownload"
      />
    </template>
  </TabSettingsSystemItem>
</template>

<script setup lang="ts">
const deviceStore = useDeviceStore();

const loading = ref(false);

async function handleDownload () {
  loading.value = true;

  try {
    const path = await deviceStore.requestDebugLogDump();
    if (!path) {
      return;
    }

    const blob = await deviceStore.fetchDebugLog(path);
    if (!blob) {
      return;
    }

    // YYYY-MM-DDTHH:mm:ss -> YYYY-MM-DD_HH-mm-ss
    const timestamp = new Date().toISOString().slice(0, 19).replace('T', '_').replaceAll(':', '-');
    downloadFile(blob, `busybar-debug-log-${timestamp}.txt`);
  } finally {
    loading.value = false;
  }
}
</script>
