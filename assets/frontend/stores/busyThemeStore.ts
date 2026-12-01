import type { BusyProfileSlot } from '@busy-app/busy-lib';

type BusyThemeConfig = {
  bg_path: string;
  order: number;
};

type SaveStatusThemeOptions = {
  statusFileName: string;
  file: Blob;
  themeName: string;
  previousThemeName?: string | null;
};

type SaveSavedStatusThemeOptions = Pick<SaveStatusThemeOptions, 'themeName' | 'previousThemeName'>;

type ProfileThemeChange = {
  slot: BusyProfileSlot;
  themeName: string;
};

const BUSY_THEMES_DIR = '/ext/apps_assets/busy/themes';
const BUSY_THEME_CONFIG_FILE_NAME = 'theme.json';
const BUSY_DEFAULT_THEME_NAME = 'busy';
const BUSY_THEME_USER_ORDER = 1000;
const BUSY_PROFILE_SLOTS: BusyProfileSlot[] = ['busy', 'custom'];
const THEME_BACKGROUND_VERSION_SEPARATOR = '~';
const THEME_BACKGROUND_VERSION_PATTERN = new RegExp(`${THEME_BACKGROUND_VERSION_SEPARATOR}\\d+(?=(\\.[^.]*)?$)`);
const THEME_BACKGROUND_FILE_PATTERN = /\.(png|anim)$/i;

function createThemeDirectoryPath (themeName: string) {
  return `${BUSY_THEMES_DIR}/${themeName}`;
}

function splitStatusFileName (fileName: string) {
  const extensionIndex = fileName.lastIndexOf('.');

  if (extensionIndex <= 0) {
    return { baseName: fileName, extension: '' };
  }

  return { baseName: fileName.slice(0, extensionIndex), extension: fileName.slice(extensionIndex) };
}

function createThemeBackgroundFileName (statusFileName: string, version: number) {
  const { baseName, extension } = splitStatusFileName(statusFileName);

  return version ? `${baseName}${THEME_BACKGROUND_VERSION_SEPARATOR}${version}${extension}` : statusFileName;
}

function getThemeBackgroundStatusFileName (fileName: string) {
  return fileName.replace(THEME_BACKGROUND_VERSION_PATTERN, '');
}

function isOrphanThemeDirectory (fileNames: string[]) {
  return !fileNames.includes(BUSY_THEME_CONFIG_FILE_NAME)
    && fileNames.every(fileName => THEME_BACKGROUND_FILE_PATTERN.test(fileName));
}

export const useBusyThemeStore = defineStore('busyTheme', () => {
  const dts = useDrawToolStore();

  const themeFileNames = ref<Record<string, string[]>>({});
  const isThemeOperationRunning = ref(false);
  const isThemeLocationHintHidden = ref(false);
  const statusNames = ref<Record<string, string>>({});
  let themeOperationCount = 0;

  const statusThemeNames = computed(() => {
    const statusFileNames = new Set(dts.statusDirectoryFiles.map(file => file.name));
    const nextStatusThemeNames: Record<string, string> = {};

    for (const [themeName, fileNames] of Object.entries(themeFileNames.value)) {
      if (!fileNames.includes(BUSY_THEME_CONFIG_FILE_NAME)) {
        continue;
      }

      fileNames
        .map(getThemeBackgroundStatusFileName)
        .filter(statusFileName => statusFileNames.has(statusFileName))
        .forEach(statusFileName => {
          nextStatusThemeNames[statusFileName] = themeName;
        });
    }

    return nextStatusThemeNames;
  });

  async function listThemeFileNames (themeName: string) {
    return (await listStorageDirectory(createThemeDirectoryPath(themeName)))
      .filter(element => element.type === 'file')
      .map(element => element.name);
  }

  async function fetchThemeFileNames (options?: { force?: boolean }) {
    const themeNames = (await listStorageDirectory(BUSY_THEMES_DIR))
      .filter(element => element.type === 'dir')
      .map(element => element.name);
    const entries = await Promise.all(themeNames.map(async themeName => {
      const cachedFileNames = options?.force ? undefined : themeFileNames.value[themeName];

      return [themeName, cachedFileNames ?? await listThemeFileNames(themeName)] as const;
    }));

    return Object.fromEntries(entries);
  }

  async function refreshThemes (options?: { force?: boolean }) {
    if (isThemeOperationRunning.value) {
      return;
    }

    const operationCount = themeOperationCount;

    try {
      const nextThemeFileNames = await fetchThemeFileNames(options);

      if (operationCount !== themeOperationCount || isThemeOperationRunning.value) {
        return;
      }

      themeFileNames.value = nextThemeFileNames;

      if (getOrphanThemeNames().length) {
        await withThemeOperationLock(prepareThemeOperation);
      }
    } catch (error) {
      console.warn('Couldn\'t load BUSY Bar themes', error);
    }
  }

  async function withThemeOperationLock<T> (operation: () => Promise<T>) {
    if (isThemeOperationRunning.value) {
      throw new Error('Another BUSY Bar theme operation is running');
    }

    isThemeOperationRunning.value = true;
    themeOperationCount += 1;

    try {
      return await operation();
    } finally {
      isThemeOperationRunning.value = false;
    }
  }

  async function prepareThemeOperation () {
    themeFileNames.value = await fetchThemeFileNames({ force: true });
    await tryRemoveOrphanThemeDirectories();
  }

  async function runThemeOperation<T> (operation: () => Promise<T>) {
    return withThemeOperationLock(async () => {
      await prepareThemeOperation();

      return operation();
    });
  }

  function getThemeNamesContainingFile (statusFileName: string) {
    return Object.entries(themeFileNames.value)
      .filter(([, fileNames]) => fileNames.some(fileName => getThemeBackgroundStatusFileName(fileName) === statusFileName))
      .map(([themeName]) => themeName);
  }

  function resolveFreeThemeName (themeName: string, ownedThemeNames: Set<string>) {
    const takenThemeNames = new Set([
      BUSY_DEFAULT_THEME_NAME,
      ...Object.keys(themeFileNames.value)
        .filter(name => !ownedThemeNames.has(name))
        .map(name => name.toLowerCase())
    ]);
    let candidate = themeName;
    let suffix = 2;

    while (takenThemeNames.has(candidate.toLowerCase())) {
      candidate = `${themeName}_${suffix}`;
      suffix += 1;
    }

    return candidate;
  }

  function setCachedThemeFileNames (themeName: string, fileNames: string[] | null) {
    const otherThemeFileNames = Object.entries(themeFileNames.value).filter(([name]) => name !== themeName);

    themeFileNames.value = Object.fromEntries(fileNames ? [...otherThemeFileNames, [themeName, fileNames]] : otherThemeFileNames);
  }

  async function hideThemeDirectory (themeName: string, removeError: unknown) {
    await tryRemoveStorageFile(`${createThemeDirectoryPath(themeName)}/${BUSY_THEME_CONFIG_FILE_NAME}`);

    const fileNames = await listThemeFileNames(themeName);

    setCachedThemeFileNames(themeName, fileNames);

    if (fileNames.includes(BUSY_THEME_CONFIG_FILE_NAME)) {
      throw removeError;
    }
  }

  async function removeThemeDirectory (themeName: string) {
    const deviceStore = useDeviceStore();

    try {
      await deviceStore.busyBar.StorageRemove({ path: createThemeDirectoryPath(themeName) }, { timeout: 0 });
      setCachedThemeFileNames(themeName, null);
    } catch (error) {
      // Firmware can't delete the animation of a playing theme, but without theme.json the theme is gone from the list
      console.warn(`Couldn't remove theme ${themeName}, hiding it instead`, error);
      await hideThemeDirectory(themeName, error);
    }
  }

  function getOrphanThemeNames () {
    return Object.entries(themeFileNames.value)
      .filter(([, fileNames]) => isOrphanThemeDirectory(fileNames))
      .map(([themeName]) => themeName);
  }

  async function tryRemoveOrphanThemeDirectories () {
    const deviceStore = useDeviceStore();

    for (const themeName of getOrphanThemeNames()) {
      try {
        await deviceStore.busyBar.StorageRemove({ path: createThemeDirectoryPath(themeName) }, { timeout: 0 });
        setCachedThemeFileNames(themeName, null);
      } catch (error) {
        console.warn(`Couldn't clean up theme folder ${themeName}`, error);
      }
    }
  }

  async function tryRemoveThemeDirectories (themeNames: string[]) {
    for (const themeName of themeNames) {
      try {
        await removeThemeDirectory(themeName);
      } catch (error) {
        console.warn(`Couldn't remove theme ${themeName}`, error);
      }
    }
  }

  function createFreeThemeBackgroundFileName (statusFileName: string, takenFileNames: string[]) {
    let version = 0;

    while (takenFileNames.includes(createThemeBackgroundFileName(statusFileName, version))) {
      version += 1;
    }

    return createThemeBackgroundFileName(statusFileName, version);
  }

  async function writeThemeDirectory (themeName: string, statusFileName: string, file: Blob) {
    const deviceStore = useDeviceStore();
    const themeDirectoryPath = createThemeDirectoryPath(themeName);
    const previousFileNames = themeFileNames.value[themeName];
    // Never overwrite the current background: a playing theme keeps it open and firmware rejects the write
    const backgroundFileName = createFreeThemeBackgroundFileName(statusFileName, previousFileNames ?? []);
    const backgroundPath = `${themeDirectoryPath}/${backgroundFileName}`;
    const config: BusyThemeConfig = {
      bg_path: backgroundPath,
      order: BUSY_THEME_USER_ORDER
    };

    if (!previousFileNames) {
      await deviceStore.busyBar.StorageMkdir({ path: themeDirectoryPath });
    }

    await deviceStore.busyBar.StorageWrite({ path: backgroundPath, file }, { timeout: 0 });
    await deviceStore.busyBar.StorageWrite({
      path: `${themeDirectoryPath}/${BUSY_THEME_CONFIG_FILE_NAME}`,
      file: new Blob([JSON.stringify(config)], { type: 'application/json' })
    });

    const staleFileNames = (previousFileNames ?? []).filter(fileName => fileName !== BUSY_THEME_CONFIG_FILE_NAME);
    const keptFileNames = [backgroundFileName, BUSY_THEME_CONFIG_FILE_NAME];

    for (const staleFileName of staleFileNames) {
      if (await tryRemoveStorageFile(`${themeDirectoryPath}/${staleFileName}`)) {
        keptFileNames.push(staleFileName);
      }
    }

    setCachedThemeFileNames(themeName, keptFileNames);
  }

  async function replaceProfileTheme (slot: BusyProfileSlot, fromThemeNames: Set<string>, themeName: string) {
    const deviceStore = useDeviceStore();
    const profile = await deviceStore.busyBar.BusyProfileGet({ slot });
    const busyBarSettings = profile.busy_bar_settings;

    if (!busyBarSettings || !fromThemeNames.has(busyBarSettings.theme)) {
      return null;
    }

    // Firmware ignores a profile whose timestamp isn't newer than the stored one
    await deviceStore.busyBar.BusyProfileSet({
      ...profile,
      slot,
      busy_bar_settings: { ...busyBarSettings, theme: themeName },
      profile_timestamp_ms: Math.max(Date.now(), profile.profile_timestamp_ms + 1)
    });

    return busyBarSettings.theme;
  }

  async function restoreProfileThemes (changes: ProfileThemeChange[], themeName: string) {
    for (const change of changes) {
      try {
        await replaceProfileTheme(change.slot, new Set([themeName]), change.themeName);
      } catch (error) {
        console.warn(`Couldn't restore the ${change.slot} profile theme`, error);
      }
    }
  }

  async function migrateProfileThemes (previousThemeNames: Set<string>, themeName: string) {
    if (!previousThemeNames.size) {
      return;
    }

    const changes: ProfileThemeChange[] = [];

    try {
      for (const slot of BUSY_PROFILE_SLOTS) {
        const previousThemeName = await replaceProfileTheme(slot, previousThemeNames, themeName);

        if (previousThemeName) {
          changes.push({ slot, themeName: previousThemeName });
        }
      }
    } catch (error) {
      await restoreProfileThemes(changes, themeName);
      throw error;
    }
  }

  async function saveStatusThemeInternal (options: SaveStatusThemeOptions) {
    const ownedThemeNames = new Set(getThemeNamesContainingFile(options.statusFileName));

    if (options.previousThemeName && themeFileNames.value[options.previousThemeName]) {
      ownedThemeNames.add(options.previousThemeName);
    }

    const themeName = resolveFreeThemeName(options.themeName, ownedThemeNames);
    const isNewDirectory = !ownedThemeNames.has(themeName);
    const replacedThemeNames = new Set([...ownedThemeNames].filter(name => name !== themeName));

    try {
      await writeThemeDirectory(themeName, options.statusFileName, options.file);
      await migrateProfileThemes(replacedThemeNames, themeName);
    } catch (error) {
      if (isNewDirectory) {
        await tryRemoveThemeDirectories([themeName]);
      }

      throw error;
    }

    await tryRemoveThemeDirectories([...replacedThemeNames]);

    return themeName;
  }

  async function saveStatusTheme (options: SaveStatusThemeOptions) {
    return runThemeOperation(() => saveStatusThemeInternal(options));
  }

  async function saveSavedStatusTheme (statusFileName: string, options?: SaveSavedStatusThemeOptions) {
    const file = await dts.readSavedStatusFile(statusFileName);
    const statusName = statusNames.value[statusFileName] ?? splitStatusFileName(statusFileName).baseName;

    return saveStatusTheme({
      statusFileName,
      file,
      themeName: options?.themeName ?? createStatusApiName(statusName),
      previousThemeName: options?.previousThemeName
    });
  }

  async function removeStatusThemeDirectories (statusFileName: string) {
    for (const themeName of getThemeNamesContainingFile(statusFileName)) {
      await removeThemeDirectory(themeName);
    }
  }

  async function removeStatusTheme (statusFileName: string) {
    return runThemeOperation(() => removeStatusThemeDirectories(statusFileName));
  }

  async function removeStatusThemesBeforeDelete (statusFileNames: string[]) {
    const removableFileNames: string[] = [];

    for (const statusFileName of statusFileNames) {
      try {
        await removeStatusThemeDirectories(statusFileName);
        removableFileNames.push(statusFileName);
      } catch (error) {
        await handleHTTPError(error, `Couldn't remove ${statusFileName} from BUSY Bar`, false, 0);
      }
    }

    return removableFileNames;
  }

  function rememberStatusName (statusFileName: string, statusName: string) {
    statusNames.value = { ...statusNames.value, [statusFileName]: statusName };
  }

  function forgetDeletedStatusNames (statusFileNames: string[]) {
    const existingFileNames = new Set(dts.statusDirectoryFiles.map(file => file.name));
    const deletedFileNames = new Set(statusFileNames.filter(statusFileName => !existingFileNames.has(statusFileName)));

    statusNames.value = Object.fromEntries(Object.entries(statusNames.value)
      .filter(([statusFileName]) => !deletedFileNames.has(statusFileName)));
  }

  async function deleteStatuses (statusFileNames: string[]) {
    const hasThemes = statusFileNames.some(statusFileName => !!statusThemeNames.value[statusFileName]);
    let deletableFileNames = statusFileNames;

    if (hasThemes) {
      try {
        deletableFileNames = await runThemeOperation(() => removeStatusThemesBeforeDelete(statusFileNames));
      } catch (error) {
        await handleHTTPError(error, 'Couldn\'t remove statuses from BUSY Bar', false, 0);
        return;
      }
    }

    await dts.deleteStatusFiles(deletableFileNames);
    forgetDeletedStatusNames(deletableFileNames);
  }

  return {
    isThemeOperationRunning,
    isThemeLocationHintHidden,
    statusNames,
    statusThemeNames,
    refreshThemes,
    saveStatusTheme,
    saveSavedStatusTheme,
    removeStatusTheme,
    deleteStatuses,
    rememberStatusName
  };
}, {
  persist: {
    key: 'busyThemeStore',
    storage: piniaPluginPersistedstate.localStorage(),
    pick: ['isThemeLocationHintHidden', 'statusNames']
  }
});
