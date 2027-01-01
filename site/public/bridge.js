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

// The static page keeps native controls and direct links without this bridge.
const screening = document.querySelector('#screening');
if (screening?.showModal && 'IntersectionObserver' in window) {
  const reduced = matchMedia('(prefers-reduced-motion: reduce)');
  const cinema = document.querySelector('.cinema');
  const film = cinema.querySelector('video');
  const cards = [];
  const automatic = () => !reduced.matches && !navigator.connection?.saveData;
  function play(video) {
    if (video.preload === 'none') {
      video.preload = 'auto';
      video.load();
    }
    return video.play();
  }
  function sync() {
    const available = !screening.open && film.paused && !document.hidden && navigator.onLine;
    for (const card of cards) {
      if (available && card.visible && (card.manual ?? automatic())) {
        if (card.video.paused) play(card.video).catch(card.update);
      } else card.video.pause();
    }
  }
  function enlarge(video, title) {
    const player = video.cloneNode(true);
    player.controls = true;
    screening.querySelector('strong').textContent = title;
    screening.append(player);
    screening.showModal();
    const resume = video === film && !video.paused ? video.currentTime : 0;
    stopFilm();
    sync();
    play(player).catch(() => {});
    if (resume) player.currentTime = resume;
    screening.onclose = () => { player.pause(); player.remove(); sync(); };
  }

  let timer;
  function stopFilm() {
    clearTimeout(timer);
    film.pause();
    cinema.classList.remove('showing');
  }
  cinema.onpointerenter = event => {
    if (event.pointerType !== 'mouse' || !automatic() || !navigator.onLine) return;
    timer = setTimeout(() => {
      if (screening.open || document.hidden) return;
      film.currentTime = 0;
      play(film).catch(stopFilm);
    }, 280);
  };
  film.onplaying = () => { cinema.classList.add('showing'); sync(); };
  film.onpause = sync;
  cinema.onpointerleave = film.onended = stopFilm;
  cinema.onclick = document.querySelector('.watch').onclick = event => {
    if (event.ctrlKey || event.metaKey || event.shiftKey) return;
    event.preventDefault();
    enlarge(film, 'Hax Suite · Launch film');
  };

  for (const demo of document.querySelectorAll('.demo')) {
    const name = demo.closest('article').querySelector('h2').textContent;
    const video = demo.querySelector('video');
    const caption = demo.querySelector('figcaption');
    const title = name + ' · ' + caption.textContent;
    caption.append(document.querySelector('#demo-buttons').content.cloneNode(true));
    const toggle = caption.querySelector('.playback');
    const expand = caption.querySelector('.enlarge');
    video.controls = false;
    function update() {
      demo.classList.toggle('playing', !video.paused);
      toggle.setAttribute('aria-label', (video.paused ? 'Play ' : 'Pause ') + name + ' demo');
    }
    const card = {video, update, visible: false};
    cards.push(card);
    video.onplay = video.onpause = update;
    update();
    toggle.onclick = () => { card.manual = video.paused; sync(); };
    expand.setAttribute('aria-label', 'Enlarge ' + name + ' demo');
    expand.onclick = video.onclick = () => enlarge(video, title);
    new IntersectionObserver(([entry]) => {
      card.visible = entry.intersectionRatio >= 0.2;
      sync();
    }, {threshold: 0.2}).observe(video);
  }
  reduced.addEventListener('change', () => {
    for (const card of cards) card.manual = undefined;
    stopFilm();
    sync();
  });
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) stopFilm();
    sync();
  });
  function connection() {
    document.body.classList.toggle('offline', !navigator.onLine);
    if (!navigator.onLine) stopFilm();
    sync();
  }
  addEventListener('online', connection);
  addEventListener('offline', connection);
  connection();
}
