<template>
  <SectionCard
    data-id="apps-section-catalog"
    title="Apps Catalog"
    subtitle="Explore free apps made by our team and community"
    icon="i-bi-apps-add"
    :ui="{ title: 'font-medium' }"
  >
    <template #actions>
      <UButton
        data-id="apps-section-catalog-open-button"
        :to="LINKS_APPS_CATALOG"
        target="_blank"
        label="Open catalog"
        trailing-icon="i-ri-arrow-right-up-line"
        color="neutral"
        class="w-fit min-w-20 justify-center"
        :ui="{
          base: UI_LARGE_BUTTON_CLASS,
          trailingIcon: 'size-5'
        }"
      />
    </template>
  </SectionCard>
</template>
