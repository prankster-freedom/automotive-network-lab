import { defineConfig } from 'vite';
import vcpkgManifest from '../vcpkg.json' with { type: 'json' };

declare const process: { env: Record<string, string | undefined> };

const appVersion =
  process.env.AUTOMOTIVE_NETWORK_LAB_VERSION_OVERRIDE || vcpkgManifest['version-semver'];

export default defineConfig({
  define: {
    __ANL_VERSION__: JSON.stringify(appVersion),
  },
  server: {
    host: '127.0.0.1',
    port: 5173,
    proxy: {
      '/api': {
        target: 'http://127.0.0.1:8080',
        changeOrigin: true,
      },
    },
  },
  build: {
    target: 'es2023',
    sourcemap: true,
  },
});
