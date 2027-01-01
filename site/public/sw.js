// Cache only the guide and UI. Packages and checksums always use the network.
const version = 'hax-suite-5';
const shell = ['/', '/style.css', '/bridge.js', '/client.wasm', '/eye.webp',
  '/inter-tight.woff2', '/mark.svg', '/hax8.svg', '/haxterminal.svg', '/haxbrowser.svg',
  '/launch.webp', '/hax8-demo.webp', '/haxterminal-demo.webp', '/haxbrowser-demo.webp',
  '/maskable-512.png', '/hax8-192.png', '/haxterminal-192.png', '/haxbrowser-192.png',
  '/icon-180.png', '/icon-192.png', '/icon-512.png', '/suite.webmanifest'];
self.addEventListener('install', event =>
  event.waitUntil(caches.open(version).then(cache => cache.addAll(shell))));
self.addEventListener('activate', event => event.waitUntil((async () => {
  for (const key of await caches.keys())
    if (key.startsWith('hax-suite-') && key !== version) await caches.delete(key);
  await clients.claim();
})()));
self.addEventListener('fetch', event => {
  const url = new URL(event.request.url);
  if (url.origin !== location.origin || event.request.method !== 'GET') return;
  const key = url.pathname === '/index.html' ? '/' : url.pathname;
  if (!shell.includes(key)) return;
  event.respondWith((async () => {
    const cache = await caches.open(version);
    try {
      const response = await fetch(event.request);
      if (response.ok) await cache.put(key, response.clone()).catch(() => {});
      return response;
    } catch {
      return await cache.match(key) || Response.error();
    }
  })());
});
