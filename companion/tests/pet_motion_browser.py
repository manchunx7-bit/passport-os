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


def check_touch(page):
    page.evaluate("""async () => {
      const {state, timers} = window.petTest;
      const send = data => chrome.webview.dispatchEvent(new MessageEvent('message', {data}));
      const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
      send({type:'state', privacy:false, keys:[]});
      send({type:'drag', active:true, vx:3});
      await wait(500);
      if (!state.dragging || state.lift < 0.85) throw Error('failed to lift');
      send({type:'drag', active:false});
      await wait(500);
      if (state.dragging || state.lift > 0.05) throw Error('failed to land');
      const rub = async () => {
        for (let i=0; i<12; i++) {
          send({type:'cursor', nx:0.50 + Math.sin(i*0.6)*0.065, ny:0.33, gx:0.5, gy:0.5});
          await wait(30);
        }
      };
      send({type:'state', privacy:true});
      await rub();
      if (state.stroke > 0.05) throw Error('petting during privacy');
      send({type:'state', privacy:false});
      await rub();
      if (state.stroke < 0.5 || state.mousing || timers.happyUntil < timers.now)
        throw Error('head stroke failed to soothe pet');
    }""")


def check_personality(page):
    page.evaluate("""async () => {
      const {PetBehavior} = await import('/assets/pet/pet_behavior.js');
      const check = (ok, why) => { if (!ok) throw Error(why); };
      for (const id of ['rongrong', 'shiba', 'rabbit', 'penguin', 'xiaozhi', 'redpanda', 'duck', 'ghost']) {
        const b = new PetBehavior(id);
        const tick = (t, idle, allow = true) => b.update(t, 0.05, idle, allow, false, true);
        tick(15, 15, false);
        check(!b.loafing, 'disabled break');
        tick(16, 16);
        check(b.loafing, id + ' failed to take a break');
        let taps = [];
        for (let i = 0; i < 60; i++) {
          const now = 17 + i / 20;
          tick(now, i / 20);
          const tap = b.nextTap(now);
          if (tap !== -1) taps.push(tap);
        }
        check(taps.join('') === '010101', id + ' missed alternating taps');
        b.pointer(21, 0.45, 0);
        b.pointer(21.3, 0.20, 0);
        tick(21.9, 0);
        check(b.seek > 0 && !b.flinch, 'gentle approach');
        b.remember('tease', 22);
        b.pointer(22.1, 0.45, 0);
        b.pointer(22.4, 0.2, 0);
        tick(22.95, 0);
        check(b.flinch > 0, 'missing cautious reaction');
        for (let i = 0; i <= 100; i++) {
          const t = 23 + i / 20;
          b.stroke(t, -0.4, 0.5);
          tick(t, 0);
        }
        check(b.relax > 0.9 && b.contentUntil > 28 && b.cautiousUntil < 28, 'failed to relax');
        tick(29.4, 1.4);
        check(b.request > 0, 'no follow-up nuzzle');
        for (let i = 0; i < 30; i++) tick(32 + i / 20, 4 + i / 20);
        check(b.request < 0.01, 'repeated nuzzle');
        b.remember('treat', 34);
        tick(35, 0);
        check(b.pleased, 'missing post-treat reaction');
        tick(60, 0);
        check(!b.pleased && b.contentUntil < 60, 'memory did not expire');
      }

      const {state, timers} = window.petTest;
      const send = data => chrome.webview.dispatchEvent(new MessageEvent('message', {data}));
      send({type:'state', hw_mode:'offline', config:{character:'rabbit', idle_fidgets:true}});
      timers.lastActionAt -= 16;
      const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
      await wait(240);
      check(state.behavior.loafing, 'offline break');
      send({type:'cursor', nx:1.2, ny:0.4, gx:0.8, gy:0.7});
      for (let k = 0; k < 40 && !state.behavior.busy; k++) await wait(40);
      check(state.behavior.busy && !document.querySelector('#key-glyphs').childElementCount,
        'pretend typing must not produce glyphs');
      send({type:'state', keys:[{vk:65, down:true}]});
      await wait(160);
      check(!state.behavior.busy && state.mode === 'type', 'real key should interrupt');
      send({type:'state', keys:[{vk:65, down:false}]});
    }""")


def check_ux_polish(page):
    # Reset to a clean pet state with treats available (matching backend config contract)
    page.evaluate("""async () => {
      const send = data => chrome.webview.dispatchEvent(new MessageEvent('message', {data}));
      send({type: 'state', privacy: false, keys: [],
            config: {character: 'duck', skin: 'butter', treats: 2, scale: 1.0, double_click_action: 'trick', sound: true}});
      await new Promise(resolve => setTimeout(resolve, 180));
      window.petMsgs.length = 0;
    }""")

    # Single click on pet must NOT trigger premature drag_start
    page.mouse.click(210, 173)
    page.wait_for_timeout(60)
    assert not page.evaluate("() => window.petMsgs.some(m => m.type === 'drag_start')"), "single click emitted drag_start"

    # Double click triggers configured double_click_action ('trick') without stale single-tap
    page.mouse.click(210, 173)
    page.wait_for_timeout(120)
    dbl = page.evaluate("() => ({trickId: window.petTest.timers.trickId, singleTap: Boolean(window.petTest.timers.singleTapTimer)})")
    assert dbl["trickId"], f"double click did not start trick: {dbl}"
    assert not dbl["singleTap"], f"double click did not cancel singleTapTimer: {dbl}"

    # Ctrl+Wheel direct scaling updates cfg.scale and statusBadge
    prev_scale = page.evaluate("""async () => {
      const send = data => chrome.webview.dispatchEvent(new MessageEvent('message', {data}));
      send({type: 'cursor', nx: 0.5, ny: 0.54, gx: 0.5, gy: 0.5});
      await new Promise(resolve => setTimeout(resolve, 40));
      return window.petTest.cfg.scale;
    }""")
    page.mouse.move(210, 173)
    page.keyboard.down("Control")
    page.mouse.wheel(0, -100)
    page.keyboard.up("Control")
    page.wait_for_timeout(60)
    after_wheel = page.evaluate("""() => {
      const b = document.getElementById('statusBadge');
      return {scale: window.petTest.cfg.scale, show: b.classList.contains('show'), text: b.textContent};
    }""")
    assert abs(after_wheel["scale"] - (prev_scale + 0.05)) < 1e-6, f"wheel scale failed: {prev_scale} -> {after_wheel}"
    assert after_wheel["show"] and "大小" in after_wheel["text"], f"wheel badge missing: {after_wheel}"

    # Direct-click #treatBubble appears with count and posts feed
    tb = page.evaluate("""() => {
      const el = document.getElementById('treatBubble');
      return {show: el.classList.contains('show'), text: el.textContent};
    }""")
    assert tb["show"] and "×2" in tb["text"], f"treatBubble missing: {tb}"
    page.evaluate("() => { window.petMsgs.length = 0; }")
    page.click("#treatBubble")
    page.wait_for_timeout(40)
    assert page.evaluate("() => window.petMsgs.some(m => m.type === 'feed')"), "treatBubble click did not post feed"

    # Compact visual right-click menu: zero overflow, 8 circular avatars, 4 skins, live switch keeps menu open
    page.mouse.click(20, 160, button="right")
    page.wait_for_timeout(80)
    menu = page.evaluate("""() => {
      const m = document.getElementById('ctxMenu');
      return {
        open: m.classList.contains('open'),
        scrollH: m.scrollHeight,
        clientH: m.clientHeight,
        chars: m.querySelectorAll('.menu-char-btn').length,
        skins: m.querySelectorAll('.menu-skin-btn').length,
      };
    }""")
    assert menu["open"], f"ctxMenu did not open: {menu}"
    assert menu["scrollH"] <= menu["clientH"] + 2, f"ctxMenu overflowed: {menu}"
    assert menu["chars"] == 8 and menu["skins"] == 4, f"unexpected menu counts: {menu}"

    page.click('#ctxMenu .menu-char-btn[data-char="ghost"]')
    page.wait_for_timeout(80)
    after_switch = page.evaluate("""() => {
      const m = document.getElementById('ctxMenu');
      return {
        char: window.petTest.cfg.character,
        open: m.classList.contains('open'),
        active: m.querySelector('.menu-char-btn[data-char="ghost"]').classList.contains('active'),
      };
    }""")
    assert after_switch == {"char": "ghost", "open": True, "active": True}, f"menu switch failed: {after_switch}"

    page.evaluate("() => { window.petMsgs.length = 0; }")
    page.click('#ctxMenu [data-act="open_settings"]')
    page.wait_for_timeout(40)
    after_settings = page.evaluate("""() => ({
      sent: window.petMsgs.some(m => m.type === 'open_settings'),
      open: document.getElementById('ctxMenu').classList.contains('open'),
    })""")
    assert after_settings == {"sent": True, "open": False}, f"open_settings failed: {after_settings}"

    # Verify right-click toggle close, X close button, Escape close, host close_menu, and menu_bounds stage pinning
    page.mouse.click(20, 160, button="right")
    page.wait_for_timeout(40)
    assert page.evaluate("() => document.getElementById('ctxMenu').classList.contains('open')"), "ctxMenu did not reopen"
    page.mouse.click(20, 160, button="right")
    page.wait_for_timeout(40)
    assert not page.evaluate("() => document.getElementById('ctxMenu').classList.contains('open')"), "right-click did not toggle close ctxMenu"

    page.mouse.click(20, 160, button="right")
    page.wait_for_timeout(40)
    page.evaluate("""() => {
      chrome.webview.dispatchEvent(new MessageEvent('message', {
        data: {type: 'menu_bounds', open: true, petRect: {x: 14, y: 120, w: 315, h: 240}}
      }));
    }""")
    pinned = page.evaluate("""() => {
      const s = document.getElementById('stage');
      return {left: s.style.left, top: s.style.top, width: s.style.width, height: s.style.height};
    }""")
    assert pinned == {"left": "14px", "top": "120px", "width": "315px", "height": "240px"}, f"stage not pinned: {pinned}"

    page.click('#ctxMenu [data-act="close_menu"]')
    page.wait_for_timeout(40)
    after_x = page.evaluate("""() => {
      const s = document.getElementById('stage');
      return {open: document.getElementById('ctxMenu').classList.contains('open'), left: s.style.left, width: s.style.width};
    }""")
    assert after_x == {"open": False, "left": "", "width": ""}, f"X close failed to reset stage: {after_x}"

    page.mouse.click(20, 160, button="right")
    page.wait_for_timeout(40)
    page.keyboard.press("Escape")
    page.wait_for_timeout(40)
    assert not page.evaluate("() => document.getElementById('ctxMenu').classList.contains('open')"), "Escape did not close ctxMenu"

    page.mouse.click(20, 160, button="right")
    page.wait_for_timeout(40)
    page.evaluate("() => chrome.webview.dispatchEvent(new MessageEvent('message', {data: {type: 'close_menu'}}))")
    page.wait_for_timeout(40)
    assert not page.evaluate("() => document.getElementById('ctxMenu').classList.contains('open')"), "host close_menu did not close ctxMenu"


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
                def expose_state(route):
                    response = route.fetch()
                    route.fulfill(response=response, body=response.text() + "\nwindow.petTest={state,timers,cfg};")

                page.route("**/assets/pet/pet_app.js", expose_state)
                page.add_init_script("""
                    window.petMsgs = [];
                    window.chrome.webview = new EventTarget();
                    window.chrome.webview.postMessage = msg => {
                      window.petMsgs.push(msg);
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
                check_touch(page)
                check_personality(page)
                check_ux_polish(page)
                browser.close()
                assert not errors, errors
        finally:
            server.shutdown()
    print("PASS limb winding, key and mouse contact, typing glyphs, privacy, lift, petting, and UX polish")


if __name__ == "__main__":
    run()
