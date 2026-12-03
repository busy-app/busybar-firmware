<template>
  <TabSettingsSystemItem
    data-id="settings-section-system-charge-limit"
    icon="i-bi-battery-care"
    title="Charge limit"
    :description="`Stops charging at ${CHARGE_LIMIT_ENABLED_PERCENT}% to help extend battery life`"
  >
    <template #action>
      <USwitch
        :model-value="isEnabled"
        data-id="settings-section-system-charge-limit-switch"
        :loading="saving"
        :disabled="!powerStore.chargingSettings || saving"
        @update:model-value="setEnabled"
      />
    </template>
  </TabSettingsSystemItem>
</template>

<script setup lang="ts">
const CHARGE_LIMIT_ENABLED_PERCENT = 80;
const CHARGE_LIMIT_DISABLED_PERCENT = 100;

const powerStore = usePowerStore();

const saving = ref(false);

const isEnabled = computed(() => {
  const chargeLimit = powerStore.chargingSettings?.charge_limit;

  return chargeLimit !== undefined && chargeLimit < CHARGE_LIMIT_DISABLED_PERCENT;
});

async function setEnabled (value: boolean) {
  saving.value = true;
  await powerStore.setChargingSettings({
    charge_limit: value ? CHARGE_LIMIT_ENABLED_PERCENT : CHARGE_LIMIT_DISABLED_PERCENT
  });
  saving.value = false;
}

onMounted(async () => {
  await powerStore.fetchChargingSettings();
  window.addEventListener('device-reconnected', powerStore.fetchChargingSettings);
});

onBeforeUnmount(() => {
  window.removeEventListener('device-reconnected', powerStore.fetchChargingSettings);
});
</script>
