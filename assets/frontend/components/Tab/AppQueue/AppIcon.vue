<template>
  <img
    :src="broken ? unknownAppIcon : appQueueStore.appIcon(appId)"
    alt=""
    width="32"
    height="32"
    class="shrink-0 [image-rendering:pixelated]"
    @error="broken = true"
  >
</template>

<script setup lang="ts">
import unknownAppIcon from '@/assets/images/unknown-app-icon.png';

const props = defineProps<{
  appId: string;
}>();

const appQueueStore = useAppQueueStore();

const broken = ref(false);

watch(() => appQueueStore.appIcon(props.appId), () => {
  broken.value = false;
});
</script>
