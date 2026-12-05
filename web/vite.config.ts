import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';

// base './' so the built files work when opened from any static server (demo.sh, GitHub Pages).
export default defineConfig({ plugins: [react()], base: './' });
