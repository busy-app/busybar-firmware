<template>
  <div class="rounded-group flex flex-col gap-1">
    <div
      class="flex flex-col gap-4 bg-accented/25 p-4 dark:bg-[var(--ui-surface-card)]"
      :class="manual ? 'rounded-[12px_12px_4px_4px]!' : 'rounded-[12px]'"
    >
      <div class="flex w-full items-center gap-2">
        <div class="min-w-0 flex-1 truncate">
          Auto-detect location
        </div>
        <USwitch
          :model-value="!manual"
          @update:model-value="setAutoDetect"
        />
      </div>

      <USeparator class="-mx-4 w-auto" />

      <div class="flex w-full items-center gap-2">
        <div class="flex min-w-0 flex-1 flex-col items-start gap-2">
          <div class="w-full truncate text-muted">
            {{ label }}
          </div>
          <div class="flex w-full min-w-0 items-center gap-3">
            <UIcon
              name="i-bi-location"
              class="size-6 shrink-0"
            />
            <USkeleton
              v-if="resolvingLocation"
              data-id="app-settings-geolocation-loading"
              aria-label="Detecting location"
              class="h-5 w-40 max-w-full rounded-md"
            />
            <div
              v-else
              class="flex min-w-0 flex-col"
            >
              <div
                data-id="app-settings-geolocation-name"
                class="truncate font-medium text-toned"
              >
                {{ locationName }}
              </div>

              <div
                v-if="showsTimezoneName"
                data-id="app-settings-geolocation-hint"
                class="flex min-w-0 items-center gap-1 text-xs text-muted"
              >
                Based on your time zone
              </div>
            </div>
          </div>
        </div>
      </div>
    </div>

    <UInputMenu
      v-if="manual"
      ref="cityMenu"
      v-model="selectedCity"
      v-model:search-term="searchTerm"
      :items="cityItems"
      ignore-filter
      placeholder="Search city"
      icon="i-bi-search"
      variant="none"
      color="neutral"
      size="xl"
      class="w-full"
      :ui="{
        root: 'rounded-[4px_4px_12px_12px]!',
        base: 'rounded-[inherit] py-3 text-base bg-accented/25 dark:bg-[var(--ui-surface-card)]',
        leadingIcon: 'size-6',
        trailing: 'hidden',
        content: 'shadow-[0_10px_15px_-3px_rgba(0,0,0,0.1),0_4px_6px_-2px_rgba(0,0,0,0.05)]',
        viewport: 'me-2 [&::-webkit-scrollbar]:w-1 [&::-webkit-scrollbar-track]:my-2 [&::-webkit-scrollbar-thumb]:rounded-full [&::-webkit-scrollbar-thumb]:bg-accented'
      }"
      @update:model-value="selectCity"
    >
      <template #empty="{ searchTerm: term }">
        <div class="flex items-center gap-2">
          <UIcon
            v-if="searching"
            name="i-busy-loader"
            class="size-4 shrink-0 animate-spin"
          />
          <span>{{ emptyLabel(term) }}</span>
        </div>
      </template>
    </UInputMenu>
  </div>
</template>

<script setup lang="ts">
import type { AppSettingsGeolocationValue } from '@/stores/appsStore';

type CityItem = CitySuggestion & { label: string };

interface FullLocationName {
  name: string;
  lat: number;
  lon: number;
  label: string;
}

const SEARCH_DEBOUNCE_MS = 300;
const NAME_MAX_LENGTH = 128;
const AUTO_LOCATION_NAME = 'Auto';

let searchTimeout: ReturnType<typeof setTimeout> | undefined;
let searchController: AbortController | undefined;
let autoController: AbortController | undefined;
let fullNameController: AbortController | undefined;

const props = defineProps<{
  label: string;
  defaultValue: AppSettingsGeolocationValue;
}>();

const value = defineModel<AppSettingsGeolocationValue>({ required: true });

const cityMenu = useTemplateRef('cityMenu');
const manual = ref(value.value.mode === 'fixed');
const fromTimezone = ref(false);
const resolvingLocation = ref(false);
const searchTerm = ref('');
const selectedCity = ref<CityItem>();
const suggestions = ref<CitySuggestion[]>([]);
const searching = ref(false);
const fullName = ref<FullLocationName>();

const cityItems = computed<CityItem[]>(() => suggestions.value.map(city => ({ ...city, label: cityLabel(city) })));

const locationName = computed(() => {
  if (value.value.mode !== 'fixed') {
    return AUTO_LOCATION_NAME;
  }

  return fullNameOf(value.value) ?? value.value.name;
});

// The name came from the bar's time zone, which the app's own geoip may disagree with.
const showsTimezoneName = computed(() => value.value.mode === 'fixed' && fromTimezone.value);

function setAutoDetect (enabled: boolean) {
  manual.value = !enabled;

  if (enabled) {
    autoController?.abort();
    fromTimezone.value = false;
    resolvingLocation.value = false;

    value.value = {
      mode: 'auto',
      name: props.defaultValue.mode === 'auto' ? props.defaultValue.name : AUTO_LOCATION_NAME
    };
  } else if (value.value.mode === 'auto') {
    loadTimezoneLocation();
  }
}

/**
 * Fills the manual field in from the bar's time zone, which names a city. It is only a starting
 * point: the automatic mode resolves the place on the device itself, by address.
 */
async function loadTimezoneLocation () {
  autoController?.abort();

  const controller = new AbortController();
  autoController = controller;
  resolvingLocation.value = true;

  try {
    const zone = await useTimezoneStore().fetchTimezone();

    if (controller.signal.aborted || autoController !== controller) {
      return;
    }

    const city = zone ? await resolveByTimezone(zone, controller.signal).catch(() => undefined) : undefined;

    if (controller.signal.aborted || autoController !== controller || !manual.value) {
      return;
    }

    if (city) {
      setFixedLocation(city);
      fromTimezone.value = true;
    }
  } catch {
    // No time zone, no suggestion: the field stays empty and waits for the city search.
  } finally {
    if (autoController === controller) {
      resolvingLocation.value = false;
    }
  }
}

function setFixedLocation (city: CitySuggestion) {
  const name = truncateUtf8(city.name, NAME_MAX_LENGTH);

  fromTimezone.value = false;
  fullName.value = { name, lat: city.lat, lon: city.lng, label: cityLabel(city) };
  value.value = {
    mode: 'fixed',
    name,
    lat: city.lat,
    lon: city.lng
  };
}

function fullNameOf (location: AppSettingsGeolocationValue) {
  const known = fullName.value;

  return known?.name === location.name && known.lat === location.lat && known.lon === location.lon
    ? known.label
    : undefined;
}

async function loadFullName () {
  fullNameController?.abort();

  const location = value.value;
  const { name, lat, lon } = location;

  if (location.mode !== 'fixed' || lat === undefined || lon === undefined || name.includes(',') || fullNameOf(location)) {
    return;
  }

  const controller = new AbortController();
  fullNameController = controller;

  try {
    const city = await findCity(name, lat, lon, controller.signal);

    if (city && !controller.signal.aborted) {
      fullName.value = { name, lat, lon, label: cityLabel(city) };
    }
  } catch {
    // Without the search the city alone is shown, as the bar shows it.
  }
}

async function selectCity (city: CityItem | undefined) {
  if (!city) {
    return;
  }

  setFixedLocation(city);

  await nextTick();

  selectedCity.value = undefined;
  searchTerm.value = '';
  suggestions.value = [];
  cityMenu.value?.inputRef?.$el?.blur();
}

function emptyLabel (term: string | undefined) {
  if (searching.value) {
    return 'Searching…';
  }

  return (term ?? '').trim().length < GEOCODING_MIN_QUERY_LENGTH
    ? `Type at least ${GEOCODING_MIN_QUERY_LENGTH} characters`
    : 'No cities found';
}

async function findCities (query: string) {
  searchController?.abort();

  const trimmed = query.trim();

  if (trimmed.length < GEOCODING_MIN_QUERY_LENGTH) {
    suggestions.value = [];
    searching.value = false;
    return;
  }

  const controller = new AbortController();
  searchController = controller;

  try {
    suggestions.value = await searchCities(trimmed, controller.signal);
  } catch {
    if (!controller.signal.aborted) {
      suggestions.value = [];
    }
  } finally {
    if (!controller.signal.aborted) {
      searching.value = false;
    }
  }
}

watch(searchTerm, query => {
  clearTimeout(searchTimeout);
  searching.value = query.trim().length >= GEOCODING_MIN_QUERY_LENGTH;
  searchTimeout = setTimeout(() => findCities(query), SEARCH_DEBOUNCE_MS);
});

watch(value, () => loadFullName(), { immediate: true });

onBeforeUnmount(() => {
  clearTimeout(searchTimeout);
  searchController?.abort();
  autoController?.abort();
  fullNameController?.abort();
});
</script>
