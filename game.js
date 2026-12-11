// JavaScript is only the "bridge": it loads the C++ (WebAssembly),
// forwards input, copies pixels to the screen and updates the menus.
// There are no game rules in this file.

const $ = (id) => document.getElementById(id);
const MENU = 0, PLAYING = 1, PAUSED = 2, GAME_OVER = 3, WON = 4;
const BEST_KEY = 'neonSnakeBest';

let cpp = null;               // the functions exported by snake.cpp

function loadBest() {
  try { return Number(localStorage.getItem(BEST_KEY)) || 0; } catch { return 0; }
}
function saveBest(value) {
  try { localStorage.setItem(BEST_KEY, String(value)); } catch { /* private mode */ }
}

async function main() {
  const response = await fetch('snake.wasm');
  if (!response.ok) throw new Error('snake.wasm not found (' + response.status + ')');
  const module = await WebAssembly.compile(await response.arrayBuffer());

  // Give harmless placeholders for any system functions the compiler asks for
  const imports = {};
  for (const item of WebAssembly.Module.imports(module)) {
    imports[item.module] ??= {};
    imports[item.module][item.name] = () => 0;
  }
  const instance = await WebAssembly.instantiate(module, imports);
  cpp = instance.exports;
  if (cpp._initialize) cpp._initialize();

  cpp.init((Date.now() % 2147483647) >>> 0);
  cpp.set_best(loadBest());

  const canvas = $('canvas');
  canvas.width = cpp.board_width();
  canvas.height = cpp.board_height();
  const screen = canvas.getContext('2d');

  let savedBest = cpp.get_best();
  let shownState = -1;
  let last = performance.now();

  function loop(now) {
    cpp.update(Math.max(0, now - last) / 1000);
    last = now;
    cpp.render();

    // Copy the picture that C++ painted onto the canvas
    const bytes = new Uint8ClampedArray(
      cpp.memory.buffer, cpp.pixels(), canvas.width * canvas.height * 4);
    screen.putImageData(new ImageData(bytes, canvas.width, canvas.height), 0, 0);

    $('score').textContent = cpp.get_score();
    $('best').textContent = cpp.get_best();
    if (cpp.get_best() > savedBest) {
      savedBest = cpp.get_best();
      saveBest(savedBest);
    }

    const state = cpp.get_state();
    if (state !== shownState) {
      shownState = state;
      $('menu').classList.toggle('hidden', state !== MENU);
      $('paused').classList.toggle('hidden', state !== PAUSED);
      $('over').classList.toggle('hidden', state !== GAME_OVER && state !== WON);
      $('overTitle').textContent = state === WON ? 'You Win!' : 'Game Over';
      $('final').textContent = 'Score: ' + cpp.get_score() + '  |  Best: ' + cpp.get_best();
    }
    requestAnimationFrame(loop);
  }
  requestAnimationFrame(loop);

  $('status').textContent = 'Eat the red food. Avoid walls and yourself.';
  $('playBtn').disabled = false;
}

// ---------- Buttons ----------
function onClick(id, action) {
  $(id).addEventListener('click', (e) => {
    e.currentTarget.blur();
    if (cpp) action();
  });
}
onClick('playBtn', () => cpp.start_game());
onClick('restartBtn', () => cpp.start_game());
onClick('menuBtn', () => cpp.go_menu());
onClick('quitBtn', () => cpp.go_menu());
onClick('resumeBtn', () => cpp.toggle_pause());
onClick('pauseBtn', () => cpp.toggle_pause());

// ---------- Touch arrows ----------
for (const button of document.querySelectorAll('#pad button')) {
  button.addEventListener('pointerdown', (e) => {
    e.preventDefault();
    if (cpp) cpp.set_direction(Number(button.dataset.dir));
  });
}

// ---------- Swipe ----------
let start = null;
const stage = $('stage');
stage.addEventListener('pointerdown', (e) => { start = { x: e.clientX, y: e.clientY }; });
stage.addEventListener('pointermove', (e) => {
  if (!start || !cpp) return;
  const dx = e.clientX - start.x, dy = e.clientY - start.y;
  if (Math.max(Math.abs(dx), Math.abs(dy)) < 24) return;
  if (Math.abs(dx) > Math.abs(dy)) cpp.set_direction(dx > 0 ? 1 : 3);
  else cpp.set_direction(dy > 0 ? 2 : 0);
  start = { x: e.clientX, y: e.clientY };   // allows several turns in one swipe
});
addEventListener('pointerup', () => { start = null; });
addEventListener('pointercancel', () => { start = null; });

// ---------- Keyboard ----------
const KEYS = { ArrowUp: 0, KeyW: 0, ArrowRight: 1, KeyD: 1,
               ArrowDown: 2, KeyS: 2, ArrowLeft: 3, KeyA: 3 };
addEventListener('keydown', (e) => {
  if (!cpp) return;
  if (e.code in KEYS) {
    e.preventDefault();
    cpp.set_direction(KEYS[e.code]);
  } else if (e.code === 'Space' || e.code === 'Enter') {
    e.preventDefault();
    if (e.repeat) return;
    const state = cpp.get_state();
    if (state === PLAYING || state === PAUSED) cpp.toggle_pause();
    else cpp.start_game();
  }
});

// Pause automatically when you switch apps (for example, for a phone call)
document.addEventListener('visibilitychange', () => {
  if (document.hidden && cpp && cpp.get_state() === PLAYING) cpp.toggle_pause();
});

main().catch((error) => {
  $('status').textContent = 'Could not start: ' + error.message;
});
