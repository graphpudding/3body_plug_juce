import { defineConfig } from 'vite';
import path from 'path';

// BUILD_TARGET=plugin → бандлим в plugin/web (там его ищет resource provider
// плагина). Обычная сборка (npm run build) идёт в dist/.
const isPluginBuild = process.env.BUILD_TARGET === 'plugin';

export default defineConfig({
  build: isPluginBuild
    ? {
        outDir: path.resolve(__dirname, 'plugin/web'),
        emptyOutDir: true,
      }
    : {},
});
