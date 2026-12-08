"""Browser-level behaviour checks for the React app (Playwright, Chromium).
Run:  npm run dev   (other terminal)  then  python scripts/ui_check.py [url]
Prints PASS/FAIL per check; the exit code is the number of failures.
iTunes is mocked, so the cover-loading path is tested without internet."""
import asyncio, base64, json, sys
from playwright.async_api import async_playwright

URL = sys.argv[1] if len(sys.argv) > 1 else "http://127.0.0.1:1420/"
fails = []
# a 2x2 PNG, served as the "album cover"
PNG = base64.b64decode("iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAYAAABytg0kAAAAEklEQVR4nGP4z8Dwn4EBiAEAGgYC/q6cjk4AAAAASUVORK5CYII=")

def check(name, ok, detail=""):
    print(("PASS " if ok else "FAIL ") + name + (f"  [{detail}]" if detail and not ok else ""))
    if not ok: fails.append(name)

async def nav(pg, label):
    await pg.get_by_role("button", name=label).first.click(); await pg.wait_for_timeout(650)

async def drag_slider(pg, label, a, b):
    sl = pg.get_by_label(label).first
    await sl.scroll_into_view_if_needed(); await pg.wait_for_timeout(120)
    box = await sl.bounding_box(); y = box["y"] + box["height"] / 2
    await pg.mouse.move(box["x"] + box["width"] * a, y); await pg.mouse.down()
    await pg.mouse.move(box["x"] + box["width"] * b, y, steps=10); await pg.mouse.up()
    await pg.wait_for_timeout(250)
    return int(await sl.input_value())

async def pick(pg, label, option):
    """Open a Glisse Combobox and choose an option with a real click."""
    box = pg.get_by_role("combobox", name=label).first
    await box.scroll_into_view_if_needed(); await box.click(); await pg.wait_for_timeout(450)
    opt = pg.get_by_role("option", name=option, exact=True).first
    await opt.wait_for(timeout=3000)
    bb = await opt.bounding_box()
    await pg.mouse.move(bb["x"] + bb["width"] / 2, bb["y"] + bb["height"] / 2); await pg.wait_for_timeout(120)
    await pg.mouse.down(); await pg.wait_for_timeout(60); await pg.mouse.up(); await pg.wait_for_timeout(450)
    return await box.input_value()

async def dialog_gone(pg):
    for _ in range(25):
        await pg.wait_for_timeout(150)
        if await pg.locator("dialog[open]").count() == 0: return True
    return False

async def main():
    async with async_playwright() as p:
        b = await p.chromium.launch()
        ctx = await b.new_context(viewport={"width": int(__import__("os").environ.get("VW", 1440)), "height": int(__import__("os").environ.get("VH", 950))})
        pg = await ctx.new_page()
        errors = []
        pg.on("pageerror", lambda e: errors.append(str(e)))
        pg.on("console", lambda m: errors.append(m.text) if m.type == "error" else None)
        itunes_calls = []
        async def itunes(route):
            itunes_calls.append(route.request.url)
            await route.fulfill(status=200, content_type="application/json", headers={"access-control-allow-origin": "*"},
                body=json.dumps({"results": [{"trackName": "Midnight City", "artistName": "M83", "collectionName": "Hurry Up, We're Dreaming",
                                              "artworkUrl100": "https://is1-ssl.mzstatic.com/image/thumb/x/100x100bb.jpg"}]}))
        async def cover(route):
            await route.fulfill(status=200, content_type="image/png", headers={"access-control-allow-origin": "*"}, body=PNG)
        await pg.route("https://itunes.apple.com/**", itunes)
        await pg.route("https://*.mzstatic.com/**", cover)
        await pg.route("https://api.deezer.com/**", lambda r: r.fulfill(status=200, content_type="application/json", headers={"access-control-allow-origin": "*"}, body='{"data":[]}'))
        await pg.route("https://musicbrainz.org/**", lambda r: r.fulfill(status=200, content_type="application/json", headers={"access-control-allow-origin": "*"}, body='{"recordings":[]}'))
        await pg.add_init_script("if(!localStorage.getItem('audiohub.desktop.settings.v1'))localStorage.setItem('audiohub.desktop.settings.v1',JSON.stringify({language:'en'}))")
        await pg.goto(URL); await pg.wait_for_timeout(1300)

        # ---------- home + demo ----------
        await pg.get_by_role("button", name="Demo mode").first.click(); await pg.wait_for_timeout(1500)
        check("demo connects", "Demo" in await pg.locator(".connection-badge").inner_text())
        check("cover: iTunes lookup runs for the playing track", len(itunes_calls) >= 1)
        await pg.wait_for_timeout(600)
        check("cover: appears on Home for the playing track", await pg.locator(".mini-art img").count() == 1)
        check("cover: only one lookup per track (no request storm)", len(itunes_calls) <= 2, str(len(itunes_calls)))

        # ---------- player ----------
        await nav(pg, "Music Player")
        check("cover: shown on the Player artwork", await pg.locator(".artwork img").count() == 1)
        ok = await pg.evaluate("()=>{const i=document.querySelector('.artwork img');return i.complete&&i.naturalWidth>0}")
        check("cover: image actually decodes", ok)
        check("cover: used as the blurred backdrop", await pg.locator(".player-backdrop img").count() == 1)
        t0 = await pg.locator(".player-info-column h2").inner_text()
        await pg.get_by_role("button", name="Next track").click(); await pg.wait_for_timeout(900)
        t1 = await pg.locator(".player-info-column h2").inner_text()
        check("next track changes the title", t0 != t1, f"{t0}->{t1}")
        check("cover: lookup repeats for the new track", len(itunes_calls) >= 2, str(len(itunes_calls)))
        await pg.get_by_role("button", name="Previous track").click(); await pg.wait_for_timeout(900)
        check("previous track returns", await pg.locator(".player-info-column h2").inner_text() == t0)
        play = pg.get_by_role("button", name=["Pause", "Play"][0]) if await pg.get_by_role("button", name="Play").count() else pg.get_by_role("button", name="Pause")
        before = await play.get_attribute("aria-label")
        await play.click(); await pg.wait_for_timeout(700)
        after = await pg.locator(".main-play-button").get_attribute("aria-label")
        check("play/pause toggles", before != after, f"{before}->{after}")
        v0 = int(await pg.get_by_label("Device volume").input_value())
        v1 = await drag_slider(pg, "Device volume", 0.4, 0.9)
        check("volume: drag right raises it", v1 > v0, f"{v0}->{v1}")
        for lbl in ("Player layout", "Backdrop style"):
            r = pg.get_by_role("radiogroup", name=lbl).get_by_role("radio")
            await r.nth(1).scroll_into_view_if_needed(); await r.nth(1).click(); await pg.wait_for_timeout(350)
            check(f"player: {lbl} selects", await r.nth(1).is_checked())
            await r.nth(0).click(); await pg.wait_for_timeout(250)
        # artwork menu: remove my image / search again do not crash and re-resolve
        n = len(itunes_calls)
        await pg.get_by_role("button", name="Artwork actions").click(); await pg.wait_for_timeout(500)
        await pg.get_by_role("menuitem", name="Search artwork again").click(); await pg.wait_for_timeout(1200)
        check("cover: 'Search artwork again' queries again", len(itunes_calls) > n, f"{n}->{len(itunes_calls)}")
        check("cover: still shown after searching again", await pg.locator(".artwork img").count() == 1)

        # ---------- desktop settings (tabs) ----------
        await nav(pg, "Desktop Settings")
        tabs = pg.get_by_role("radiogroup", name="Desktop settings sections").get_by_role("radio")
        boxes = [await tabs.nth(i).bounding_box() for i in range(await tabs.count())]
        gaps_ok = all(boxes[i]["x"] + boxes[i]["width"] <= boxes[i + 1]["x"] + 2 or boxes[i + 1]["x"] + boxes[i + 1]["width"] <= boxes[i]["x"] + 2 for i in range(len(boxes) - 1))
        check("tabs: four tabs that do not overlap", len(boxes) == 4 and gaps_ok, str([round(x["x"]) for x in boxes]))
        for name, marker in (("Backdrop", "Album blur strength"), ("Liquid Glass", "Glass transparency"), ("Motion", "Transition duration"), ("Layout", "Sidebar mode")):
            await pg.get_by_role("radio", name=name).click(); await pg.wait_for_timeout(450)
            check(f"tab '{name}' shows its page", await pg.get_by_label(marker).count() >= 1)
        await pg.get_by_role("radio", name="Backdrop").click(); await pg.wait_for_timeout(400)
        for lang in ("en", "fa"):
            if lang == "fa":
                await pg.get_by_role("radio", name="Layout").click(); await pg.wait_for_timeout(300)
                await pg.get_by_role("radio", name="فارسی").click(); await pg.wait_for_timeout(600)
                await pg.get_by_role("radio", name="پس‌زمینه").click(); await pg.wait_for_timeout(450)
            check(f"[{lang}] direction", await pg.evaluate("document.documentElement.dir") == ("rtl" if lang == "fa" else "ltr"))
            v0 = int(await pg.get_by_label("Album blur strength").input_value())
            v1 = await drag_slider(pg, "Album blur strength", 0.5, 0.95)
            check(f"[{lang}] slider: right raises", v1 > v0, f"{v0}->{v1}")
            v2 = await drag_slider(pg, "Album blur strength", 0.9, 0.15)
            check(f"[{lang}] slider: left lowers", v2 < v1, f"{v1}->{v2}")
            lab = await pg.evaluate("""()=>document.querySelector('[aria-label="Album blur strength"]').closest('.setting-line').querySelector('.value-label').textContent""")
            check(f"[{lang}] slider label matches value", lab.strip() == f"{v2}%", lab)
            sw = pg.get_by_role("switch", name="Album artwork backdrop")
            bx = await sw.bounding_box(); check(f"[{lang}] switch keeps its width", bx["width"] < 80, f"w={bx['width']}")
            was = await sw.get_attribute("aria-checked"); await sw.click(); await pg.wait_for_timeout(450)
            check(f"[{lang}] switch toggles", was != await sw.get_attribute("aria-checked"))
            await sw.click(); await pg.wait_for_timeout(300)
        await pg.get_by_role("radio", name="چیدمان").click(); await pg.wait_for_timeout(400)
        await pg.get_by_role("radio", name="English").click(); await pg.wait_for_timeout(600)

        # segmented rows on the General tab
        await pg.get_by_role("radio", name="Layout").click(); await pg.wait_for_timeout(400)
        for lbl in ("Sidebar mode", "Player layout"):
            r = pg.get_by_role("radiogroup", name=lbl).get_by_role("radio")
            for i in range(await r.count()):
                await r.nth(i).click(); await pg.wait_for_timeout(300)
                check(f"{lbl}: option {i} selects", await r.nth(i).is_checked())
            await r.nth(0).click(); await pg.wait_for_timeout(300)
        # combobox
        shown = await pick(pg, "Backdrop mode", "Signature dark")
        check("combobox: choosing an option shows it", shown == "Signature dark", shown)
        again = await pg.evaluate("JSON.parse(localStorage.getItem('audiohub.desktop.settings.v1')||'{}').backdrop_mode")
        check("combobox: the setting is saved", again == "signature", str(again))
        await pick(pg, "Backdrop mode", "Adaptive hybrid")
        # typing then leaving does not wipe the value
        cb = pg.get_by_role("combobox", name="Backdrop mode"); await cb.click(); await cb.fill("zzz"); await pg.wait_for_timeout(300)
        await pg.keyboard.press("Escape"); await pg.get_by_role("heading", name="Desktop Settings").click(); await pg.wait_for_timeout(400)
        check("combobox: abandoned typing restores the value", await cb.input_value() == "Adaptive hybrid", await cb.input_value())

        # liquid glass tab: switches/segmented/colours persist
        await pg.get_by_role("radio", name="Liquid Glass").click(); await pg.wait_for_timeout(500)
        r = pg.get_by_role("radiogroup", name="Glass variant").get_by_role("radio")
        await r.nth(1).click(); await pg.wait_for_timeout(300); check("glass variant: Clear selects", await r.nth(1).is_checked())
        await r.nth(0).click(); await pg.wait_for_timeout(300)
        g0 = int(await pg.get_by_label("Glass transparency").input_value()); g1 = await drag_slider(pg, "Glass transparency", 0.4, 0.9)
        check("glass transparency slider moves right", g1 > g0, f"{g0}->{g1}")
        rs = pg.get_by_role("switch", name="Refraction"); was = await rs.get_attribute("aria-checked"); await rs.click(); await pg.wait_for_timeout(300)
        check("refraction switch toggles", was != await rs.get_attribute("aria-checked"))
        check("refraction strength disabled when off", await pg.get_by_label("Refraction intensity").is_disabled() == (was == "true"))
        await rs.click(); await pg.wait_for_timeout(300)
        col = pg.get_by_label("Glisse accent color"); await col.fill("#ff5500")
        await pg.wait_for_timeout(300)
        check("accent colour reaches --lg-fill", (await pg.evaluate("getComputedStyle(document.querySelector('.app-root')).getPropertyValue('--lg-fill')")).strip().lower() == "#ff5500")
        await col.fill("#43c5e5")
        # playground opens and closes
        await pg.get_by_role("button", name="Settings actions").click(); await pg.wait_for_timeout(600)
        await pg.get_by_role("menuitem", name="Glisse Playground").click(); await pg.wait_for_timeout(1200)
        check("playground opens", await pg.locator("dialog[open]").count() == 1)
        await pg.keyboard.press("Escape"); check("playground closes", await dialog_gone(pg))
        # reset needs confirmation
        await pg.get_by_role("button", name="Settings actions").click(); await pg.wait_for_timeout(500)
        await pg.get_by_role("menuitem", name="Reset desktop settings").click(); await pg.wait_for_timeout(700)
        check("reset opens a confirmation", await pg.locator("dialog[open]").count() == 1)
        await pg.get_by_role("button", name="Cancel").click(); check("cancel closes it", await dialog_gone(pg))

        # ---------- sidebar modes ----------
        await pg.get_by_role("radio", name="Layout").click(); await pg.wait_for_timeout(400)
        r = pg.get_by_role("radiogroup", name="Sidebar mode").get_by_role("radio")
        async def width(small):
            w = 0
            for _ in range(30):
                await pg.wait_for_timeout(150)
                w = (await pg.locator(".lg-sidebar-panel").first.bounding_box())["width"]
                if (w < 120) == small: break
            return w
        await r.nth(1).click(); w = await width(True); check("sidebar: compact is an icon rail", w < 120, f"w={w}")
        await r.nth(0).click(); await width(False); await pg.wait_for_timeout(900)
        w = (await pg.locator(".lg-sidebar-panel").first.bounding_box())["width"]; check("sidebar: expanded is full width", w > 200, f"w={w}")

        # ---------- designer ----------
        await nav(pg, "Display Designer")
        canvas = pg.locator(".device-canvas"); el = pg.locator(".device-element").first
        b0 = await el.bounding_box(); await el.click(); await pg.wait_for_timeout(200)
        await pg.mouse.move(b0["x"] + b0["width"] / 2, b0["y"] + b0["height"] / 2); await pg.mouse.down()
        await pg.mouse.move(b0["x"] + b0["width"] / 2 + 60, b0["y"] + b0["height"] / 2 + 30, steps=8); await pg.mouse.up(); await pg.wait_for_timeout(300)
        b1 = await el.bounding_box()
        check("designer: drag right/down moves element right/down", b1["x"] > b0["x"] + 30 and b1["y"] > b0["y"] + 15, f"{b0['x']},{b0['y']}->{b1['x']},{b1['y']}")
        await canvas.focus(); await pg.keyboard.press("ArrowLeft"); await pg.keyboard.press("ArrowLeft"); await pg.wait_for_timeout(200)
        check("designer: ArrowLeft moves left", (await el.bounding_box())["x"] < b1["x"])
        await pg.get_by_role("button", name="Undo").click(); await pg.wait_for_timeout(250)
        await pg.get_by_role("button", name="Undo").click(); await pg.wait_for_timeout(250)   # back to the start so the SE handle is not clipped by the canvas edge
        await el.click(); await pg.wait_for_timeout(200)
        await pg.locator(".resize-br").first.scroll_into_view_if_needed(); await pg.wait_for_timeout(300); hb = await pg.locator(".resize-br").first.bounding_box(); eb = await el.bounding_box()
        await pg.mouse.move(hb["x"] + 4, hb["y"] + 4); await pg.mouse.down(); await pg.mouse.move(hb["x"] + 44, hb["y"] + 24, steps=6); await pg.mouse.up(); await pg.wait_for_timeout(250)
        check("designer: SE handle widens", (await el.bounding_box())["width"] > eb["width"] + 10)
        x0 = int(await pg.get_by_label("X position").input_value()); x1 = await drag_slider(pg, "X position", 0.3, 0.8)
        check("designer: X slider right => larger X", x1 > x0, f"{x0}->{x1}")
        # alignment segmented + grid combobox
        r = pg.get_by_role("radiogroup", name="Text alignment").get_by_role("radio")
        await r.nth(0).scroll_into_view_if_needed(); await r.nth(0).click(); await pg.wait_for_timeout(300); check("designer: alignment segmented selects", await r.nth(0).is_checked())
        shown = await pick(pg, "Grid size", "16 px") if await pg.get_by_role("combobox", name="Grid size").count() else ""
        check("designer: grid size combobox", shown.startswith("16"), shown)
        # context menu
        n0 = await pg.locator(".device-element").count()
        await canvas.scroll_into_view_if_needed(); await pg.wait_for_timeout(500)
        await el.click(button="right", force=True)
        item = pg.get_by_role("menuitem", name="Duplicate")
        try: await item.wait_for(timeout=3000)
        except Exception: pass
        check("designer: right-click opens the context menu", await item.count() == 1)
        if await item.count():
            await pg.wait_for_timeout(700); bb = await item.bounding_box()
            await pg.mouse.move(bb["x"] + bb["width"] / 2, bb["y"] + bb["height"] / 2); await pg.wait_for_timeout(200)
            await pg.mouse.down(); await pg.wait_for_timeout(80); await pg.mouse.up(); await pg.wait_for_timeout(600)
            check("designer: Duplicate adds an element", await pg.locator(".device-element").count() == n0 + 1)
        # save profile: header button works with an empty name field and shows a spinner
        await pg.evaluate("window.scrollTo(0,0)")
        sb = pg.get_by_role("button", name="Save profile"); await sb.scroll_into_view_if_needed(); await sb.click(); await pg.wait_for_timeout(120)
        check("designer: Save shows a spinner", await pg.locator(".lg-spinner").count() >= 1 or await sb.get_attribute("aria-busy") == "true" or await sb.get_attribute("data-loading") is not None)
        await pg.wait_for_timeout(900)
        saved = await pg.evaluate("Object.keys(localStorage).filter(k=>/layout|profile/i.test(k))")
        check("designer: Save writes a profile", len(saved) >= 1, str(saved))
        # new named profile, then delete it through the confirm dialog
        inp = pg.get_by_label("New profile name"); await inp.scroll_into_view_if_needed(); await inp.fill("Night"); await pg.get_by_role("button", name="Save", exact=True).click(); await pg.wait_for_timeout(900)
        check("designer: new profile becomes current", await pg.get_by_role("combobox", name="Layout profile").input_value() == "Night")
        await pg.locator(".profile-actions").get_by_role("button", name="Delete").click(); await pg.wait_for_timeout(600)
        check("designer: delete asks first", await pg.locator("dialog[open]").count() == 1)
        await pg.locator("dialog[open]").get_by_role("button", name="Delete").click(); check("designer: dialog closes", await dialog_gone(pg))
        check("designer: deleted profile falls back to Default", await pg.get_by_role("combobox", name="Layout profile").input_value() == "Default")

        # ---------- widgets ----------
        await nav(pg, "Widget Studio")
        r = pg.get_by_role("radiogroup", name="Widget target").get_by_role("radio")
        await r.nth(1).click(); await pg.wait_for_timeout(300); check("widgets: target segmented selects", await r.nth(1).is_checked())
        await pick(pg, "Component type", "text")
        before = await pg.locator(".main-content").inner_text()
        await pg.get_by_role("button", name="Add").first.click(); await pg.wait_for_timeout(300)
        check("widgets: Add component changes the list", await pg.locator(".main-content").inner_text() != before)
        sv = pg.get_by_role("button", name="Save widget definition"); await sv.scroll_into_view_if_needed(); await sv.click(); await pg.wait_for_timeout(1000)
        check("widgets: saved widget appears", await pg.locator(".saved-widget-row").count() >= 1)
        await pg.locator(".saved-widget-row").first.get_by_role("button", name="Delete").click(); await pg.wait_for_timeout(600)
        check("widgets: delete asks first", await pg.locator("dialog[open]").count() == 1)
        await pg.locator("dialog[open]").get_by_role("button", name="Delete").click(); await dialog_gone(pg)
        check("widgets: widget removed", await pg.locator(".saved-widget-row").count() == 0)

        # ---------- rgb ----------
        await nav(pg, "RGB Studio")
        await pick(pg, "RGB effect", "Rainbow")
        h0 = int(await pg.get_by_label("RGB hue").input_value()); h1 = await drag_slider(pg, "RGB hue", 0.2, 0.7)
        check("rgb: hue slider right raises", h1 > h0, f"{h0}->{h1}")
        ap = pg.get_by_role("button", name="Apply profile"); await ap.click(); await pg.wait_for_timeout(150)
        await pg.wait_for_timeout(900)
        await nav(pg, "Diagnostics")
        logs = await pg.locator(".log-console").inner_text()
        check("rgb: Apply sent an RGB command (visible in the serial log)", "RGB" in logs.upper(), logs[-160:])

        # ---------- device settings ----------
        await nav(pg, "Device Settings")
        s = await pick(pg, "Persian font", "Vazirmatn"); check("device: Persian font combobox", s == "Vazirmatn", s)
        await pg.wait_for_timeout(800)
        await nav(pg, "Diagnostics"); logs = await pg.locator(".log-console").inner_text()
        check("device: font change was sent", "persian_font" in logs, logs[-200:])
        await nav(pg, "Device Settings")
        r = pg.get_by_role("radiogroup", name="Display theme").get_by_role("radio"); await r.nth(1).click(); await pg.wait_for_timeout(900)
        check("device: theme Light selects", await r.nth(1).is_checked())
        bl0 = int(await pg.get_by_role("slider", name="Backlight brightness").input_value()); bl1 = await drag_slider(pg, "Backlight brightness", 0.3, 0.9)
        check("device: backlight right raises", bl1 > bl0, f"{bl0}->{bl1}")

        # ---------- diagnostics ----------
        await nav(pg, "Diagnostics")
        await pg.get_by_role("button", name="PING").click(); await pg.wait_for_timeout(700)
        check("diagnostics: PING logged", "PING" in await pg.locator(".log-console").inner_text())
        await pg.get_by_label("Filter logs").fill("PING"); await pg.wait_for_timeout(300)
        lines = await pg.locator(".log-line").count()
        await pg.get_by_label("Filter logs").fill("zzzzzz"); await pg.wait_for_timeout(300)
        check("diagnostics: filter narrows lines", lines >= 1 and await pg.locator(".log-line").count() == 0)
        await pg.get_by_label("Filter logs").fill("")
        await pg.get_by_role("button", name="Clear").click(); await pg.wait_for_timeout(600)
        check("diagnostics: clear asks first", await pg.locator("dialog[open]").count() == 1)
        await pg.locator("dialog[open]").get_by_role("button", name="Clear").click(); await dialog_gone(pg); await pg.wait_for_timeout(300)
        check("diagnostics: log cleared", await pg.locator(".log-line").count() == 0)

        # ---------- sidebar toggle + elastic buttons ----------
        st = lambda: pg.evaluate("document.querySelector('.lg-sidebar').dataset.state")
        await nav(pg, "Home"); a0 = await st()
        await pg.get_by_role("button", name="Toggle Sidebar").first.click(); await pg.wait_for_timeout(700); a1 = await st()
        await pg.get_by_role("button", name="Toggle Sidebar").first.click(); await pg.wait_for_timeout(700); a2 = await st()
        check("sidebar trigger: closes then opens", (a0, a1, a2) == ("expanded", "collapsed", "expanded"), str((a0, a1, a2)))
        stretch = await pg.evaluate("[...document.querySelectorAll('.surface .lg-button')].slice(0,6).map(b=>getComputedStyle(b).getPropertyValue('--lg-press-stretch').trim())")
        check("buttons inside cards keep elastic press", len(stretch) > 0 and all(v == "normal" for v in stretch), str(stretch))
        # ---------- toolbar ----------
        tb = pg.get_by_role("toolbar").first
        check("toolbar: present", await tb.count() == 1)
        await pg.get_by_role("button", name="Disconnect").first.click(); await pg.wait_for_timeout(900)
        check("toolbar: Disconnect ends the demo", "Offline" in await pg.locator(".sidebar-connection").inner_text())

        # ---------- all pages render; no errors ----------
        for fa in ["Home", "Music Player", "Display Designer", "Widget Studio", "RGB Studio", "Desktop Settings", "Device Settings", "Diagnostics"]:
            await nav(pg, fa); check(f"page '{fa}' renders", await pg.locator(".main-content").inner_text() != "")
        for en in ["Home", "Music Player", "Display Designer", "Widget Studio", "RGB Studio", "Desktop Settings", "Device Settings", "Diagnostics"]:
            await nav(pg, en)
            leak = await pg.evaluate("""()=>[...document.body.innerText.matchAll(/[\u0600-\u06FF]+/g)].map(m=>m[0]).filter(w=>!['شب','های','روشن','همایون','شجریان','آلبوم','نمونه','شب‌های','فارسی'].includes(w)).slice(0,5)""")
            check(f"English UI has no Persian text on '{en}'", not leak, str(leak))
        bad = [e for e in errors if "GPU stall" not in e and "ReadPixels" not in e]
        check("no page errors / console errors", not bad, "; ".join(bad[:3]))
        await b.close()
    print(f"\n{len(fails)} failure(s)")
    sys.exit(len(fails))
asyncio.run(main())
