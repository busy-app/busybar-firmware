import { defineStore } from 'pinia';
import type {
  AppQueueAddResultItem,
  AppQueueItem,
  AppQueueItemId,
  AppQueueOperation,
  AppQueueRequestItem,
  AppQueueResultError,
  AppQueueStatus,
  AppQueueStep
} from '@busy-app/busy-lib';
import unknownAppIcon from '@/assets/images/unknown-app-icon.png';
import type { CatalogApplication } from '@/util/catalog';

export interface AppQueueEntry {
  item_id: AppQueueItemId;
  app_id: string;
  operation: AppQueueOperation;
  status: AppQueueStatus;
  step?: AppQueueStep | null;
  progress?: number | null;
  addedAt: number;
}

export type AppQueueOutcome =
  | { kind: 'success' }
  | { kind: 'error'; error: AppQueueResultError }
  | { kind: 'unknown' };

export interface AppQueueFinishedEntry {
  item_id: AppQueueItemId;
  app_id: string;
  operation: AppQueueOperation;
  outcome: AppQueueOutcome;
  finishedAt: number;
}

interface AppQueueDetailUpdate {
  itemId?: number | null;
  step?: AppQueueStep | null;
  progress?: number | null;
}

interface AppQueueResultUpdate {
  itemId?: number | null;
  error: AppQueueResultError | null;
}

interface KnownQueueItem {
  app_id: string;
  operation: AppQueueOperation;
}

const FINISHED_DISPLAY_MS = 8000;
const FINISHED_ROW_LINGER_MS = 2500;
const INSTALLED_ROW_LINGER_MS = 6000;
const RELEASED_ROW_LINGER_MS = 750;
const FINISHED_IDS_MAX_COUNT = 64;
const RECONCILE_DELAY_MS = 300;
const APPS_REFRESH_DELAY_MS = 500;
const HTTP_STATUS_NOT_FOUND = 404;
const QUEUE_MIN_API_VERSION = '28.0.0';

export const useAppQueueStore = defineStore('appQueue', () => {
  const deviceStore = useDeviceStore();
  const appsStore = useAppsStore();
  const wifiStore = useWifiStore();

  const knownItems = new Map<AppQueueItemId, KnownQueueItem>();
  const finishedItemIds = new Set<AppQueueItemId>();
  const finishedTimers = new Map<string, ReturnType<typeof setTimeout>>();
  let reconcileTimer: ReturnType<typeof setTimeout> | undefined;
  let appsRefreshTimer: ReturnType<typeof setTimeout> | undefined;
  let refreshPromise: Promise<void> | undefined;
  let releaseFinishedRowsTimer: ReturnType<typeof setTimeout> | undefined;
  let isFinishedRowsHeld = false;
  const expiredFinishedRowIds = new Set<AppQueueItemId>();
  let catalogRequestId = 0;
  let catalogFetchedCount = 0;

  const items = ref<AppQueueEntry[]>([]);
  const recentlyFinished = ref<Record<string, AppQueueFinishedEntry>>({});
  const finishedRows = ref<AppQueueFinishedEntry[]>([]);
  const lastFinished = ref<AppQueueFinishedEntry | null>(null);
  const queueLoading = ref(false);
  const queueLoaded = ref(false);
  const queueError = ref<string>();

  const catalogApps = ref<CatalogApplication[]>([]);
  const catalogTotal = ref(0);
  const catalogLoading = ref(false);
  const catalogLoaded = ref(false);
  const catalogError = ref<string>();
  const catalogQuery = ref('');
  const knownCatalogApps = ref<Record<string, CatalogApplication>>({});

  const pendingItems = computed(() => items.value.filter(item => item.status === 'pending'));
  const hasRows = computed(() => items.value.length > 0 || finishedRows.value.length > 0);
  const hasMoreCatalogApps = computed(() => catalogApps.value.length < catalogTotal.value);
  const isBarWifiDisconnected = computed(() => Boolean(wifiStore.wifi) && wifiStore.wifi?.state !== 'connected');

  const itemByApp = computed(() => {
    const map = new Map<string, AppQueueEntry>();

    for (const item of items.value) {
      if (!map.has(item.app_id)) {
        map.set(item.app_id, item);
      }
    }

    return map;
  });

  const catalogByApp = computed(() => new Map(Object.entries(knownCatalogApps.value)));
  const deviceApiVersion = computed(() => deviceStore.apiVersion?.api_semver);

  const isQueueSupported = computed(() => {
    if (!deviceApiVersion.value) {
      return undefined;
    }

    return !isNewerVersion(QUEUE_MIN_API_VERSION, deviceApiVersion.value);
  });

  const updatableApps = computed(() => appsStore.apps.flatMap(app => {
    const catalogApp = knownCatalogApps.value[app.id];
    const isUpdatable = catalogApp
      && isCatalogAppCompatible(catalogApp)
      && isNewerVersion(catalogApp.current_version?.version, app.version)
      && !itemByApp.value.has(app.id);

    return isUpdatable ? [catalogApp] : [];
  }));

  function remember (itemId: AppQueueItemId, appId: string, operation: AppQueueOperation) {
    knownItems.set(itemId, { app_id: appId, operation });
  }

  function markFinished (itemId: AppQueueItemId) {
    finishedItemIds.add(itemId);
    knownItems.delete(itemId);

    if (finishedItemIds.size > FINISHED_IDS_MAX_COUNT) {
      const oldest = finishedItemIds.values().next().value;

      if (oldest !== undefined) {
        finishedItemIds.delete(oldest);
      }
    }
  }

  function showFinished (entry: AppQueueFinishedEntry) {
    const timer = finishedTimers.get(entry.app_id);

    if (timer) {
      clearTimeout(timer);
    }

    recentlyFinished.value = { ...recentlyFinished.value, [entry.app_id]: entry };
    finishedTimers.set(entry.app_id, setTimeout(() => {
      finishedTimers.delete(entry.app_id);

      recentlyFinished.value = Object.fromEntries(Object.entries(recentlyFinished.value).filter(([appId]) => appId !== entry.app_id));
    }, FINISHED_DISPLAY_MS));
  }

  function lingerFinishedRow (entry: AppQueueFinishedEntry) {
    finishedRows.value = [...finishedRows.value, entry];

    const isInstalled = entry.outcome.kind === 'success' && entry.operation.type === 'install';

    setTimeout(() => {
      if (isFinishedRowsHeld) {
        expiredFinishedRowIds.add(entry.item_id);
      } else {
        removeFinishedRows([entry.item_id]);
      }
    }, isInstalled ? INSTALLED_ROW_LINGER_MS : FINISHED_ROW_LINGER_MS);
  }

  function removeFinishedRows (itemIds: AppQueueItemId[]) {
    finishedRows.value = finishedRows.value.filter(row => !itemIds.includes(row.item_id));
  }

  function holdFinishedRows (isHeld: boolean) {
    isFinishedRowsHeld = isHeld;

    if (releaseFinishedRowsTimer) {
      clearTimeout(releaseFinishedRowsTimer);
      releaseFinishedRowsTimer = undefined;
    }

    if (isHeld || expiredFinishedRowIds.size === 0) {
      return;
    }

    releaseFinishedRowsTimer = setTimeout(() => {
      releaseFinishedRowsTimer = undefined;
      removeFinishedRows([...expiredFinishedRowIds]);
      expiredFinishedRowIds.clear();
    }, RELEASED_ROW_LINGER_MS);
  }

  function scheduleAppsRefresh () {
    if (appsRefreshTimer) {
      clearTimeout(appsRefreshTimer);
    }

    appsRefreshTimer = setTimeout(() => {
      appsRefreshTimer = undefined;
      appsStore.fetchApps();
    }, APPS_REFRESH_DELAY_MS);
  }

  function finish (itemId: AppQueueItemId, known: KnownQueueItem, outcome: AppQueueOutcome) {
    const entry: AppQueueFinishedEntry = {
      item_id: itemId,
      app_id: known.app_id,
      operation: known.operation,
      outcome,
      finishedAt: Date.now()
    };

    items.value = items.value.filter(item => item.item_id !== itemId);
    markFinished(itemId);
    showFinished(entry);
    lingerFinishedRow(entry);

    if (outcome.kind !== 'unknown') {
      lastFinished.value = entry;
    }

    scheduleAppsRefresh();
  }

  function scheduleReconcile () {
    if (reconcileTimer) {
      return;
    }

    reconcileTimer = setTimeout(() => {
      reconcileTimer = undefined;
      refreshQueue(true);
    }, RECONCILE_DELAY_MS);
  }

  function mergeQueue (response: AppQueueItem[], requestedAt: number) {
    const present = new Set(response.map(item => item.item_id));

    for (const item of items.value) {
      if (!present.has(item.item_id) && item.addedAt < requestedAt) {
        finish(item.item_id, item, { kind: 'unknown' });
      }
    }

    items.value = response
      .filter(item => !finishedItemIds.has(item.item_id))
      .map(item => {
        const existing = items.value.find(entry => entry.item_id === item.item_id);
        remember(item.item_id, item.app_id, item.operation);

        return {
          item_id: item.item_id,
          app_id: item.app_id,
          operation: item.operation,
          status: item.status,
          step: item.detail?.step ?? existing?.step,
          progress: item.detail?.progress ?? existing?.progress,
          addedAt: existing?.addedAt ?? requestedAt
        };
      });
  }

  async function loadQueue (silent: boolean) {
    const requestedAt = Date.now();

    if (!silent) {
      queueLoading.value = true;
    }

    try {
      const response = await deviceStore.busyBar.appsQueueGet();
      mergeQueue(response.result, requestedAt);
      queueError.value = undefined;
      queueLoaded.value = true;
    } catch (error) {
      if (!silent) {
        queueError.value = errorMessage(error, 'Failed to load the app queue');
      }
    } finally {
      queueLoading.value = false;
      refreshPromise = undefined;
    }
  }

  function refreshQueue (silent = false) {
    refreshPromise ??= loadQueue(silent);

    return refreshPromise;
  }

  async function ensureApiVersion () {
    if (!deviceStore.apiVersion) {
      await deviceStore.fetchApiVersion();
    }
  }

  async function initializeQueue () {
    await ensureApiVersion();

    if (isQueueSupported.value !== false) {
      await refreshQueue(queueLoaded.value);
    }
  }

  async function addOperations (operations: AppQueueRequestItem[]): Promise<AppQueueAddResultItem[]> {
    const response = await deviceStore.busyBar.appsQueueAdd({ operations });
    const addedAt = Date.now();

    for (const result of response.result) {
      if (result.item_id === undefined || finishedItemIds.has(result.item_id)) {
        continue;
      }

      remember(result.item_id, result.app_id, result.operation);

      if (!items.value.some(item => item.item_id === result.item_id)) {
        items.value = [...items.value, {
          item_id: result.item_id,
          app_id: result.app_id,
          operation: result.operation,
          status: 'pending',
          addedAt
        }];
      }
    }

    return response.result;
  }

  async function cancelItem (itemId: AppQueueItemId) {
    try {
      await deviceStore.busyBar.appsQueueCancel({ item_id: itemId });
    } catch (error) {
      if (errorStatus(error) !== HTTP_STATUS_NOT_FOUND) {
        throw error;
      }

      scheduleReconcile();
    }
  }

  async function cancelAll () {
    await deviceStore.busyBar.appsQueueCancel({ all: true });
  }

  function applyOperationDetail (detail: AppQueueDetailUpdate) {
    if (detail.itemId === null || detail.itemId === undefined || finishedItemIds.has(detail.itemId)) {
      return;
    }

    const item = items.value.find(entry => entry.item_id === detail.itemId);

    if (!item) {
      scheduleReconcile();
      return;
    }

    item.status = 'in_progress';
    item.step = detail.step ?? item.step;
    item.progress = detail.progress;
  }

  function upgradeUnknownOutcome (itemId: AppQueueItemId, outcome: AppQueueOutcome) {
    const entry = Object.values(recentlyFinished.value).find(finished => finished.item_id === itemId);

    if (entry?.outcome.kind !== 'unknown') {
      return;
    }

    const upgraded = { ...entry, outcome, finishedAt: Date.now() };
    showFinished(upgraded);
    finishedRows.value = finishedRows.value.map(row => (row.item_id === itemId ? upgraded : row));
    lastFinished.value = upgraded;
  }

  function applyOperationResult (result: AppQueueResultUpdate) {
    if (result.itemId === null || result.itemId === undefined) {
      return;
    }

    const outcome: AppQueueOutcome = !result.error || result.error === 'ok'
      ? { kind: 'success' }
      : { kind: 'error', error: result.error };

    if (finishedItemIds.has(result.itemId)) {
      upgradeUnknownOutcome(result.itemId, outcome);
      return;
    }

    const known = items.value.find(entry => entry.item_id === result.itemId) ?? knownItems.get(result.itemId);

    if (!known) {
      scheduleReconcile();
      scheduleAppsRefresh();
      return;
    }

    finish(result.itemId, known, outcome);
  }

  function rememberCatalogApps (apps: CatalogApplication[]) {
    knownCatalogApps.value = {
      ...knownCatalogApps.value,
      ...Object.fromEntries(apps.map(app => [catalogAppId(app), app]))
    };
  }

  async function loadCatalogPage (offset: number) {
    catalogRequestId += 1;
    const requestId = catalogRequestId;
    catalogLoading.value = true;

    try {
      const response = await fetchCatalogApplications(offset, catalogQuery.value);

      if (requestId !== catalogRequestId) {
        return;
      }

      const page = response.items.filter(isCatalogAppInstallable);
      catalogFetchedCount = offset + response.items.length;
      catalogApps.value = offset === 0 ? page : [...catalogApps.value, ...page];
      catalogTotal.value = response.total - (catalogFetchedCount - catalogApps.value.length);
      catalogError.value = undefined;
      catalogLoaded.value = true;
      rememberCatalogApps(page);
    } catch (error) {
      if (requestId === catalogRequestId) {
        catalogError.value = errorMessage(error, 'Failed to load the apps catalog');
      }
    } finally {
      if (requestId === catalogRequestId) {
        catalogLoading.value = false;
      }
    }
  }

  async function fetchCatalog () {
    await loadCatalogPage(0);
  }

  async function searchCatalog (query: string) {
    catalogQuery.value = query.trim();
    await loadCatalogPage(0);
  }

  async function loadMoreCatalog () {
    if (!catalogLoading.value) {
      await loadCatalogPage(catalogFetchedCount);
    }
  }

  async function loadCatalogIndex () {
    try {
      const response = await fetchCatalogApplications(0, '', CATALOG_INDEX_LIMIT);
      rememberCatalogApps(response.items.filter(isCatalogAppInstallable));
    } catch {
      // The paged catalog request shows the error; the index only adds update checks and titles.
    }
  }

  function isCatalogAppCompatible (app: CatalogApplication) {
    return !deviceApiVersion.value || !isNewerVersion(app.current_version?.api_version, deviceApiVersion.value);
  }

  async function updateAll () {
    return await addOperations(updatableApps.value.flatMap(app => {
      const operation = catalogInstallOperation(app);

      return operation ? [{ app_id: catalogAppId(app), operation }] : [];
    }));
  }

  function retryOperationFor (entry: AppQueueFinishedEntry): AppQueueRequestItem | null {
    if (entry.operation.type === 'remove') {
      return { app_id: entry.app_id, operation: { type: 'remove' } };
    }

    const catalogApp = knownCatalogApps.value[entry.app_id];
    const operation = catalogApp ? catalogInstallOperation(catalogApp) : null;

    return operation ? { app_id: entry.app_id, operation } : null;
  }

  async function retry (entry: AppQueueFinishedEntry) {
    const operation = retryOperationFor(entry);

    return operation ? await addOperations([operation]) : [];
  }

  async function quitAndRetry (entry: AppQueueFinishedEntry) {
    await appsStore.quitApp();

    return await retry(entry);
  }

  function appTitle (appId: string) {
    return catalogByApp.value.get(appId)?.current_version?.name
      ?? appsStore.apps.find(app => app.id === appId)?.name
      ?? appId;
  }

  function appIcon (appId: string) {
    return catalogByApp.value.get(appId)?.current_version?.icon_uri
      ?? appsStore.icons[appId]
      ?? unknownAppIcon;
  }

  function pendingPosition (itemId: AppQueueItemId) {
    return pendingItems.value.findIndex(item => item.item_id === itemId) + 1;
  }

  return {
    items,
    recentlyFinished,
    finishedRows,
    holdFinishedRows,
    lastFinished,
    queueLoading,
    queueLoaded,
    queueError,
    pendingItems,
    hasRows,
    itemByApp,

    catalogApps,
    catalogTotal,
    catalogLoading,
    catalogLoaded,
    catalogError,
    catalogQuery,
    hasMoreCatalogApps,
    isBarWifiDisconnected,
    isQueueSupported,
    updatableApps,

    initializeQueue,
    refreshQueue,
    addOperations,
    cancelItem,
    cancelAll,
    applyOperationDetail,
    applyOperationResult,
    fetchCatalog,
    searchCatalog,
    loadMoreCatalog,
    loadCatalogIndex,
    isCatalogAppCompatible,
    updateAll,
    retryOperationFor,
    retry,
    quitAndRetry,

    appTitle,
    appIcon,
    pendingPosition
  };
});

function errorStatus (error: unknown) {
  if (typeof error === 'object' && error !== null && 'status' in error && typeof error.status === 'number') {
    return error.status;
  }

  return undefined;
}

function errorMessage (error: unknown, fallback: string) {
  return error instanceof Error ? error.message : fallback;
}
