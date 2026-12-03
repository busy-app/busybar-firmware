<template>
  <article class="flex flex-col gap-5 rounded-3xl bg-accented/25 p-6 dark:bg-elevated/75">
    <div class="flex flex-wrap items-center gap-x-3 gap-y-4">
      <div class="flex min-w-0 grow basis-64 items-start gap-3">
        <UIcon
          :name="props.icon"
          class="size-6 shrink-0"
        />
        <div class="flex min-w-0 flex-col gap-1">
          <h3 class="font-medium">{{ props.title }}</h3>
          <p class="text-sm text-muted">
            <slot name="description">{{ props.description }}</slot>
          </p>
        </div>
      </div>

      <div
        v-if="$slots.action"
        class="ml-auto flex shrink-0 justify-end"
      >
        <slot name="action" />
      </div>
    </div>

    <slot />
  </article>
</template>

<script setup lang="ts">
const props = withDefaults(defineProps<{
  icon: string;
  title: string;
  description?: string;
}>(), {
  description: undefined
});
</script>
