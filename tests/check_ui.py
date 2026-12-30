"""Optional offline check of the Web Serial page, without a serial port."""
import json
import shutil

from playwright.sync_api import sync_playwright
from test_monitor import ROOT, replay

rows = replay()
with sync_playwright() as playwright:
    browser = playwright.chromium.launch(
        executable_path=shutil.which("google-chrome") or shutil.which("chromium"))
    page = browser.new_page(offline=True)
    page.goto((ROOT / "ui/index.html").as_uri())
    for row in rows:
        page.evaluate("(line) => handleIncomingLine(line)", json.dumps(row))
        assert page.inner_text("#busV") == f"{row['bus_v']:.2f}"
        assert page.inner_text("#powerW") == f"{row['power_w']:.2f}"
        assert page.inner_text("#currentA") == f"{row['current_a']:.3f}"
        assert page.inner_text("#inaStatus") == ("OK" if row["ina_ok"] else "NO")
        assert page.locator("#inaStatus.danger").count() == 1 - row["ina_ok"]
    browser.close()
    print(f"Web UI: {len(rows)} synthetic packets checked")
