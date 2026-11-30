import type { AppQueueRequestOperation } from '@busy-app/busy-lib';

export interface CatalogApplicationBuild {
  id: string;
  sha256: string;
  size: number;
  download_uri: string;
}

export interface CatalogApplicationVersion {
  id: string;
  status: string;
  name: string;
  version: string;
  api_version: string;
  short_description?: string | null;
  current_build?: CatalogApplicationBuild | null;
  icon_uri?: string | null;
  icon_back_uri?: string | null;
  published_at?: number;
}

export interface CatalogApplication {
  id: string;
  alias: string;
  author?: string | null;
  category_id?: string;
  downloads?: number;
  is_official?: boolean;
  current_version?: CatalogApplicationVersion | null;
}

export interface CatalogApplicationsResponse {
  items: CatalogApplication[];
  total: number;
  limit: number;
  offset: number;
  next?: string | null;
  previous?: string | null;
}

export const CATALOG_PAGE_LIMIT = 16;
export const CATALOG_INDEX_LIMIT = 500;
// The catalog API sends no CORS headers yet, so the dev server proxies it (server/api/catalog).
export const CATALOG_DEV_PROXY_URL = '/api/catalog/v1';

export function catalogAppId (app: CatalogApplication) {
  return app.alias;
}

export function isCatalogAppInstallable (app: CatalogApplication) {
  return Boolean(app.current_version?.current_build?.download_uri);
}

export function catalogInstallOperation (app: CatalogApplication): AppQueueRequestOperation | null {
  const build = app.current_version?.current_build;

  if (!build?.download_uri) {
    return null;
  }

  return {
    type: 'install',
    url: build.download_uri,
    version: app.current_version?.version
  };
}

export async function fetchCatalogApplications (offset: number, query: string, limit = CATALOG_PAGE_LIMIT) {
  const baseURL = import.meta.dev ? CATALOG_DEV_PROXY_URL : String(useRuntimeConfig().public.appsCatalogApiUrl);

  return await $fetch<CatalogApplicationsResponse>('/applications', {
    baseURL,
    query: {
      limit,
      offset,
      sort_by: 'recommended',
      ...(query ? { query } : {})
    }
  });
}
