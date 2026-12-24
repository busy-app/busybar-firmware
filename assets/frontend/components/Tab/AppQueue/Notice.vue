<template>
  <section class="flex flex-col gap-3 rounded-xl bg-accented/25 p-4 sm:flex-row sm:items-center dark:bg-elevated/75">
    <div class="flex min-w-0 flex-1 items-start gap-3">
      <UIcon
        :name="icon"
        :class="['size-6 shrink-0', iconClass]"
      />

      <div class="min-w-0 flex-1">
        <p class="font-medium">
          {{ title }}
        </p>
        <p
          v-if="description"
          class="text-sm text-toned"
        >
          {{ description }}
        </p>
      </div>
    </div>

    <UButton
      v-if="actionLabel"
      :label="actionLabel"
      :icon="actionIcon"
      :trailing-icon="actionTrailingIcon"
      color="neutral"
      variant="outline"
      class="self-end sm:self-auto"
      @click="emit('action')"
    />
  </section>
</template>

<script setup lang="ts">
defineProps<{
  icon: string;
  iconClass?: string;
  title: string;
  description?: string;
  actionLabel?: string;
  actionIcon?: string;
  actionTrailingIcon?: string;
}>();

const emit = defineEmits<{
  action: [];
}>();
</script>
