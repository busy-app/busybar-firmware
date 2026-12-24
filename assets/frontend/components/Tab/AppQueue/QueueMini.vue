<template>
  <section
    ref="root"
    data-id="app-queue-mini"
    aria-label="App queue"
    class="overflow-hidden rounded-2xl bg-elevated/95 shadow-lg ring-1 ring-glass backdrop-blur-md"
    @mouseenter="handleMouseEnter"
    @mouseleave="() => { isHovered = false; }"
    @focusin="handleFocusIn"
    @focusout="handleFocusOut"
  >
    <div :class="['overflow-hidden transition-all duration-300 ease-in-out', expanded ? 'max-h-96' : 'max-h-17']">
      <TabAppQueueList
        :max-visible="EXPANDED_ROWS_MAX_COUNT"
        :show-more="false"
        flat
      />
    </div>

    <Transition v-bind="FOOTER_TRANSITION">
      <div
        v-if="rowsCount > 1"
        class="flex h-10 items-center border-t border-default px-2"
      >
        <UButton
          data-id="app-queue-mini-toggle"
          :label="toggleLabel"
          trailing-icon="i-bi-chevron-down"
          color="neutral"
          variant="ghost"
          size="sm"
          :aria-expanded="expanded"
          :ui="{ trailingIcon: ['transition-transform duration-300', expanded ? 'rotate-180' : ''] }"
          @click="() => { isPinnedOpen = !expanded; }"
        />
      </div>
    </Transition>
  </section>
</template>

<script setup lang="ts">
const EXPANDED_ROWS_MAX_COUNT = 5;
const FOOTER_TRANSITION = collapseTransition();
const canHover = window.matchMedia('(hover: hover)').matches;

const appQueueStore = useAppQueueStore();
const root = useTemplateRef<HTMLElement>('root');

const isHovered = ref(false);
const isKeyboardFocused = ref(false);
const isPinnedOpen = ref(false);

const expanded = computed(() => isPinnedOpen.value || isHovered.value || isKeyboardFocused.value);
const rowsCount = computed(() => appQueueStore.items.length + appQueueStore.finishedRows.length);
const moreCount = computed(() => rowsCount.value - Math.min(rowsCount.value, expanded.value ? EXPANDED_ROWS_MAX_COUNT : 1));

const toggleLabel = computed(() => {
  if (moreCount.value > 0) {
    return `+${moreCount.value} more`;
  }

  return expanded.value ? 'Show less' : 'Show all';
});

function releaseFinishedRows () {
  appQueueStore.holdFinishedRows(false);
}

function handleMouseEnter () {
  if (canHover) {
    isHovered.value = true;
  }
}

function handleFocusIn (event: FocusEvent) {
  if (event.target instanceof Element && event.target.matches(':focus-visible')) {
    isKeyboardFocused.value = true;
  }
}

function handleFocusOut (event: FocusEvent) {
  if (!(event.relatedTarget instanceof Node) || !root.value?.contains(event.relatedTarget)) {
    isKeyboardFocused.value = false;
  }
}

watch(() => isHovered.value || isKeyboardFocused.value, isHeld => {
  appQueueStore.holdFinishedRows(isHeld);
});

onBeforeUnmount(releaseFinishedRows);
</script>
