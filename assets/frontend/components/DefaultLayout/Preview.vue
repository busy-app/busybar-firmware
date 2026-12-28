<template>
  <div
    data-id="layout-default-preview"
    class="flex w-full flex-col items-center"
  >
    <StateScreenStream class="py-6" />
  </div>
</template>

<script setup lang="ts">
const deviceStore = useDeviceStore();

async function init () {
  await deviceStore.fetchDeviceStatus();
}

onMounted(async () => {
  await init();
  window.addEventListener(EVENTS_DEVICE_RECONNECTED, init);
});
onBeforeUnmount(() => window.removeEventListener(EVENTS_DEVICE_RECONNECTED, init));
</script>
