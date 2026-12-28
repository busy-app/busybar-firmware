<template>
  <UTooltip
    :text="text"
    :disabled="!isTruncated"
  >
    <component
      :is="tag"
      ref="element"
      v-bind="$attrs"
      class="truncate"
      @mouseenter="measure"
      @focus="measure"
    >
      {{ text }}
    </component>
  </UTooltip>
</template>

<script setup lang="ts">
withDefaults(defineProps<{
  text: string;
  tag?: string;
}>(), {
  tag: 'p'
});

defineOptions({ inheritAttrs: false });

const element = useTemplateRef<HTMLElement>('element');

const isTruncated = ref(false);

function measure () {
  isTruncated.value = Boolean(element.value && element.value.scrollWidth > element.value.clientWidth);
}
</script>
