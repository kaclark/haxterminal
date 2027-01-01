// Browser bindings only. Keep links, install help and downloads usable
// even if the browser cannot load the WebAssembly module.
if ('serviceWorker' in navigator) navigator.serviceWorker.register('/sw.js');

// The stylesheet follows the OS by default. Storage can be disabled in private tabs.
const theme = document.querySelector('#theme');
const system = matchMedia('(prefers-color-scheme: dark)');
function setTheme(mode) {
  if (mode === 'dark' || mode === 'light') document.documentElement.dataset.theme = mode;
  const dark = (document.documentElement.dataset.theme ?? (system.matches ? 'dark' : 'light')) === 'dark';
  theme.setAttribute('aria-pressed', dark);
  theme.title = dark ? 'Switch to light mode' : 'Switch to dark mode';
}
let savedTheme;
try { savedTheme = localStorage.getItem('hax-theme'); } catch {}
setTheme(savedTheme);
system.addEventListener('change', () => setTheme());
theme.onclick = () => {
  const mode = theme.getAttribute('aria-pressed') === 'true' ? 'light' : 'dark';
  setTheme(mode);
  try { localStorage.setItem('hax-theme', mode); } catch {}
};
theme.hidden = false;

// Installed PWA shortcuts open the matching native download panel.
function openShortcut() {
  if (!location.hash.startsWith('#get-')) return;
  const panel = document.getElementById(location.hash.slice(1));
  if (panel?.showPopover && !panel.matches(':popover-open')) panel.showPopover();
}
addEventListener('hashchange', openShortcut);
openShortcut();

const copyTermux = document.querySelector('#copy-termux');
if (copyTermux && navigator.clipboard?.writeText) {
  copyTermux.hidden = false;
  copyTermux.onclick = async () => {
    try {
      await navigator.clipboard.writeText(document.querySelector('#termux-command').textContent);
      copyTermux.textContent = 'Copied';
    } catch {
      copyTermux.textContent = 'Select the command to copy it manually';
    }
    setTimeout(() => { copyTermux.textContent = 'Copy command'; }, 3000);
  };
}

addEventListener('beforeinstallprompt', event => {
  event.preventDefault();
  document.querySelector('#install').addEventListener('click', click => {
    click.preventDefault();
    event.prompt();
  }, {once: true});
});
addEventListener('appinstalled', () => { document.querySelector('#install').hidden = true; });

async function bindCanvas() {
  const art = document.querySelector('img.art');
  const canvas = document.querySelector('canvas');
  const tools = document.querySelector('.inks');
  const {instance} = await WebAssembly.instantiateStreaming(fetch('/client.wasm'));
  const {memory, pixels, proof} = instance.exports;
  await art.decode();
  const bytes = new Uint8Array(memory.buffer, pixels(), 32768);
  const ctx = canvas.getContext('2d', {willReadFrequently: true});
  canvas.width = art.naturalWidth;
  canvas.height = art.naturalHeight;
  [...tools.children].forEach((button, i) => button.onclick = () => {
    for (const item of tools.children) item.setAttribute('aria-pressed', item === button);
    canvas.hidden = i === 0;
    if (!i) return;
    ctx.drawImage(art, 0, 0);
    const image = ctx.getImageData(0, 0, canvas.width, canvas.height);
    for (let at = 0; at < image.data.length; at += bytes.length) {
      const part = image.data.subarray(at, at + bytes.length);
      bytes.set(part);
      proof(part.length, i - 1);
      part.set(bytes.subarray(0, part.length));
    }
    ctx.putImageData(image, 0, 0);
  });
  tools.hidden = false;
}
bindCanvas().catch(error => console.warn('Ink previews unavailable', error));
