// Injected into the ESPHome web UI (served by the board itself, no external host needed)
(function () {
  const host = location.hostname;
  const box = document.createElement('div');
  box.style.cssText = 'max-width:960px;margin:12px auto;padding:0 12px;font-family:system-ui';
  box.innerHTML =
    '<img id="cam" style="width:100%;background:#000;border-radius:8px;display:block" alt="live">' +
    '<div style="margin:8px 0;display:flex;gap:8px;flex-wrap:wrap;align-items:center">' +
    '<button id="cpause">Pause</button><button id="csnap">Snapshot</button>' +
    '<button id="cfs">Fullscreen</button><span id="cst" style="font-size:14px;opacity:.7"></span></div>';
  function mount() { document.body.insertBefore(box, document.body.firstChild); start(); }
  let on = true, retry;
  function start() {
    const img = box.querySelector('#cam'), st = box.querySelector('#cst');
    const play = () => { clearTimeout(retry); img.src = 'http://' + host + ':8080/?t=' + Date.now(); st.textContent = 'connecting…'; };
    img.onload = () => st.textContent = 'live';
    img.onerror = () => { st.textContent = 'retrying…'; if (on) retry = setTimeout(play, 3000); };
    box.querySelector('#cpause').onclick = e => {
      on = !on; e.target.textContent = on ? 'Pause' : 'Resume';
      if (on) play(); else { img.removeAttribute('src'); st.textContent = 'paused'; }
    };
    box.querySelector('#csnap').onclick = () => window.open('http://' + host + ':8081/?t=' + Date.now(), '_blank');
    box.querySelector('#cfs').onclick = () => img.requestFullscreen && img.requestFullscreen();
    play();
  }
  if (document.body) mount(); else addEventListener('DOMContentLoaded', mount);
})();
