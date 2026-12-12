"""Check the desktop pet's moving props and typing feedback in Edge WebGL."""

from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from threading import Thread

from playwright.sync_api import sync_playwright


def check_typing_feedback(page):
    page.evaluate("""() => {
      const layer = document.querySelector('#key-glyphs');
      const send = data => chrome.webview.dispatchEvent(new MessageEvent('message', {data}));
      const state = (keys, rest = {}) => send({type: 'state', keys, ...rest});
      const press = (vk, flags = {}) => ({vk, down: true, ...flags});
      const expect = (want, message) => {
        if (layer.textContent !== want) throw new Error(message + ': ' + layer.textContent);
      };

      state([press(0x51), {vk: 0x51, down: false}, press(0x50, {shift: true})]);
      expect('qP', 'physical keys and releases');
      const [q, p] = window.firstKeyPositions;
      // The model's keyboard faces the pet, so Q appears to the right of P on screen.
      if (q.x - p.x < 45 || q.y < innerHeight * 0.5 || q.y > innerHeight * 0.95) {
        throw new Error(`unexpected glyph positions: Q=(${q.x}, ${q.y}), P=(${p.x}, ${p.y}), `
                        + `viewport=${innerWidth}x${innerHeight}`);
      }
      state([press(0x41, {caps: true}), press(0x41, {caps: true, shift: true}),
             press(0x31, {shift: true}), press(0xBF, {shift: true}), press(0x36)]);
      expect('qPAa!?6', 'Caps Lock, Shift, number or punctuation');
      state([press(0x43, {shortcut: true}), press(0xFF)]);
      state([], {key_pulse: 1});
      expect('qPAa!?6', 'shortcuts or unknown keys produced characters');

      state([press(0x51)], {privacy: true});
      expect('', 'privacy must clear visible glyphs and drop the current batch');
      state([press(0x51)]);
      state([press(0x50)], {suppress_glyphs: true});
      expect('', 'suppressed focus must clear old glyphs and hide new ones');
      for (const setting of ['on_typing', 'enabled']) {
        state([press(0x41)]);
        expect('a', 're-enabling typing');
        state([press(0x42)], {config: {[setting]: false}});
        expect('', 'disabled setting must clear glyphs and drop keys');
        send({type: 'config', config: {[setting]: true}});
      }

      state(Array.from({length: 20}, (_, i) => press(0x41 + i)));
      if (!layer.childElementCount || layer.childElementCount > 8 ||
          !layer.textContent.endsWith('t')) throw new Error('unbounded or stale burst feedback');
    }""")
    page.wait_for_function("document.querySelector('#key-glyphs').childElementCount === 0", timeout=3000)


def run():
    ui = Path(__file__).resolve().parents[1] / "ui"
    with ThreadingHTTPServer(("127.0.0.1", 0), partial(SimpleHTTPRequestHandler, directory=str(ui))) as server:
        Thread(target=server.serve_forever, daemon=True).start()
        try:
            with sync_playwright() as pw:
                browser = pw.chromium.launch(channel="msedge", args=["--enable-unsafe-swiftshader"])
                page = browser.new_page(viewport={"width": 420, "height": 320})
                errors = []
                page.on("pageerror", lambda exc: errors.append(str(exc)))
                page.add_init_script("""
                    window.chrome.webview = new EventTarget();
                    window.chrome.webview.postMessage = msg => {
                      if (msg.type !== 'ready') return;
                      // Native key events can arrive before the first animation frame.
                      const send = data => chrome.webview.dispatchEvent(new MessageEvent('message', {data}));
                      send({type: 'state', keys: [{vk: 0x51, down: true}, {vk: 0x50, down: true}]});
                      window.firstKeyPositions = [...document.querySelector('#key-glyphs').children]
                        .map(el => el.getBoundingClientRect());
                      send({type: 'config', config: {on_typing: false}});
                      send({type: 'config', config: {on_typing: true}});
                    };
                """)
                page.goto(f"http://127.0.0.1:{server.server_port}/pet.html")
                page.wait_for_function("window.firstKeyPositions?.length === 2")
                page.evaluate("""async () => {
                  const {Desk3D, TaperTube3D} = await import('/assets/pet/pet_props.js');
                  const {Vector3} = await import('/assets/vendor/three.module.min.js');
                  function check(ok, label) { if (!ok) throw new Error(label); }

                  const tube = new TaperTube3D(22, 8);
                  tube.update((u, p) => p.set(0.4*u*u, 0.12*Math.sin(2*u), u), () => 0.08);
                  const {position, normal} = tube.geo.attributes;
                  const index = tube.geo.index.array;
                  const vertex = i => new Vector3().fromBufferAttribute(position, i);
                  for (let i = 0; i < index.length; i += 3) {
                    const origin = vertex(index[i]);
                    const face = vertex(index[i+1]).sub(origin).cross(vertex(index[i+2]).sub(origin));
                    const outward = new Vector3().fromBufferAttribute(normal, index[i]);
                    check(face.normalize().dot(outward) > 0.85, 'inward or twisted limb surface');
                  }

                  const desk = new Desk3D();
                  check(desk.mouseHome.x > 0 && desk.deck.position.x < 0, 'mouse should be on the right of the keyboard');
                  desk.group.rotation.y = 0.3;
                  desk.group.position.x = 0.7;
                  const key = desk.setKeyDown(74, true);
                  const rest = desk.getKeyWorldPos(key);
                  desk.update(1/30);
                  const capTop = key.mesh.localToWorld(new Vector3(0, key.mesh.geometry.parameters.height / 2, 0));
                  const contact = desk.getKeyWorldPos(key);
                  check(contact.distanceTo(capTop) < 1e-6 && rest.y > contact.y, 'paw missed moving keycap');
                  desk.setKeyDown(74, false);
                  const unknown = desk.setKeyDown(255, true);
                  check(desk.setKeyDown(255, false) === unknown, 'released a different fallback key');
                  for (let i = 0; i < 45; i++) desk.update(1/60);
                  check(desk.getKeyWorldPos(key).distanceTo(rest) < 1e-6 && !desk.movingKeys.size, 'stuck key');

                  desk.setMouseState(0.4, 0.7, false, true);
                  desk.update(1/60);
                  const button = desk.mouseRBtn;
                  const top = button.localToWorld(new Vector3(0, button.geometry.parameters.height / 2, 0));
                  check(desk.getMouseTopWorld().distanceTo(top) < 1e-6, 'paw missed mouse button');
                }""")
                check_typing_feedback(page)
                browser.close()
                assert not errors, errors
        finally:
            server.shutdown()
    print("PASS limb winding, key and mouse contact, typing glyphs, privacy and cleanup")


if __name__ == "__main__":
    run()
