export async function listStorageDirectory (path: string) {
  const deviceStore = useDeviceStore();
  const result = await deviceStore.busyBar.storageListGet({ path });

  if (!result.list) {
    throw new Error('Empty response');
  }

  return result.list;
}

export async function tryRemoveStorageFile (path: string): Promise<unknown> {
  const deviceStore = useDeviceStore();

  try {
    await deviceStore.busyBar.storageRemove({ path }, { timeout: 0 });

    return null;
  } catch (error) {
    return error;
  }
}
