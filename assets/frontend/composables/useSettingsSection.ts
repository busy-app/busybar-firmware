import type { LocationQueryValue } from 'vue-router';

export type SettingsSectionId = typeof SETTINGS_SECTION_IDS[number];

export const SETTINGS_SECTION_QUERY_KEY = 'section';
export const SETTINGS_SECTION_IDS = ['home-assistant', 'system'] as const;

export function isSettingsSectionId (value: LocationQueryValue | LocationQueryValue[] | undefined): value is SettingsSectionId {
  return typeof value === 'string' && (SETTINGS_SECTION_IDS as readonly string[]).includes(value);
}

export function useSettingsSection () {
  const route = useRoute();
  const router = useRouter();

  const activeSection = computed(() => {
    const value = route.query[SETTINGS_SECTION_QUERY_KEY];

    return isSettingsSectionId(value) ? value : null;
  });

  function openSection (id: SettingsSectionId) {
    router.push({ query: { ...route.query, [SETTINGS_SECTION_QUERY_KEY]: id } });
  }

  function closeSection () {
    const query = { ...route.query, [SETTINGS_SECTION_QUERY_KEY]: undefined };

    if (window.history.state?.back === router.resolve({ query }).fullPath) {
      router.back();
      return;
    }

    router.replace({ query });
  }

  return {
    activeSection,
    openSection,
    closeSection
  };
}
