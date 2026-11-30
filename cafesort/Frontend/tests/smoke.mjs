import assert from "node:assert/strict";
import { execFileSync, spawn } from "node:child_process";
import { existsSync, readFileSync, rmSync } from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

import { chromium } from "playwright";

const frontendRoot = path.resolve(fileURLToPath(new URL("..", import.meta.url)));
const backendDir = path.resolve(frontendRoot, "..", "Backend");
const python =
  process.platform === "win32"
    ? path.join(backendDir, ".venv", "Scripts", "python.exe")
    : path.join(backendDir, ".venv", "bin", "python");
const smokeDb = path.join(backendDir, "data", "smoke.db");
const smokeFrame = path.join(backendDir, "data", "smoke-frame.jpg");
const smokeFramesDir = path.join(backendDir, "data", "smoke-frames");
const base = "http://127.0.0.1:8010";
const distIndex = path.join(frontendRoot, "dist", "index.html");

function sleep(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

function cleanupSmokeDb() {
  for (const suffix of ["", "-wal", "-shm"]) {
    rmSync(`${smokeDb}${suffix}`, { force: true });
  }
  rmSync(smokeFrame, { force: true });
  rmSync(smokeFramesDir, { recursive: true, force: true });
}

function makeSmokeFrame() {
  const script = [
    "import sys, cv2, numpy as np",
    "img = np.full((2160, 3840, 3), 70, np.uint8)",
    "x1, x2 = int(3840*0.36), int(3840*0.44)",
    "cv2.rectangle(img, (x1, 0), (x2, 2160), (0, 180, 0), -1)",
    "cv2.ellipse(img, (int(3840*0.40), int(2160*0.80)), (90, 60), 0, 0, 360, (20, 20, 20), -1)",
    "cv2.putText(img, 'CafeSort smoke', (1450, 2050), cv2.FONT_HERSHEY_SIMPLEX, 0.8, (230, 230, 230), 2)",
    "ok, encoded = cv2.imencode('.jpg', img, [int(cv2.IMWRITE_JPEG_QUALITY), 80])",
    "assert ok",
    "open(sys.argv[1], 'wb').write(encoded.tobytes())",
  ].join("\n");
  execFileSync(python, ["-c", script, smokeFrame], { stdio: "pipe" });
}

async function healthOk() {
  try {
    const response = await fetch(`${base}/api/v1/health`, {
      signal: AbortSignal.timeout(700),
    });
    return response.ok;
  } catch {
    return false;
  }
}

async function waitForHealth() {
  for (let i = 0; i < 60; i += 1) {
    if (await healthOk()) return;
    await sleep(500);
  }
  throw new Error("uvicorn no respondió /api/v1/health en 30 s");
}

async function waitForCamera() {
  for (let i = 0; i < 40; i += 1) {
    try {
      const status = await (await fetch(`${base}/api/v1/camera/status`)).json();
      if (status.available && status.latest_frame_id > 0) {
        return status;
      }
    } catch {
      // el backend aún está arrancando
    }
    await sleep(250);
  }
  throw new Error("la captura no publicó frames en 10 s");
}

async function stopServer(child) {
  if (!child || child.exitCode !== null) return;
  child.kill();
  await new Promise((resolve) => {
    const timer = setTimeout(resolve, 5000);
    child.once("exit", () => {
      clearTimeout(timer);
      resolve();
    });
  });
}

assert.ok(existsSync(distIndex), "falta dist/index.html; ejecuta pnpm build");
assert.ok(existsSync(python), `falta el venv del backend: ${python}`);

cleanupSmokeDb();
assert.equal(await healthOk(), false, "el puerto 8010 ya está ocupado");

execFileSync(python, ["seed.py", "--reset", "--db", smokeDb], {
  cwd: backendDir,
  stdio: "pipe",
});
makeSmokeFrame();

let server;
let browser;
try {
  server = spawn(
    python,
    ["-m", "uvicorn", "app.main:app", "--host", "127.0.0.1", "--port", "8010"],
    {
      cwd: backendDir,
      stdio: "ignore",
      env: {
        ...process.env,
        CAFESORT_DB: smokeDb,
        CAFESORT_CAPTURE_SOURCE: smokeFrame,
        CAFESORT_TCP_ENABLED: "0",
        CAFESORT_FRAMES_DIR: smokeFramesDir,
        CAFESORT_THUMBNAIL_LIMIT: "10",
        CAFESORT_PX_PER_CM: "28",
        CAFESORT_ROI_X_CENTER_NORM: "0.40",
        CAFESORT_ROI_FEED_EDGE_CONFIRMED: "1",
        CAFESORT_BEAN_PX_TYPICAL: "42",
        CAFESORT_DOMAIN_TEST: "pending",
        CAFESORT_MACRO_F1: "0",
      },
    },
  );
  server.on("error", (error) => {
    console.error("uvicorn spawn error", error);
  });
  await waitForHealth();
  const camera = await waitForCamera();
  assert.ok(camera.capture_index === -1 || camera.capture_index >= 0);

  browser = await chromium.launch({ channel: "msedge", headless: true });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const externalRequests = [];
  page.on("request", (request) => {
    const url = new URL(request.url());
    if (!["http:", "https:"].includes(url.protocol)) return;
    if (!["127.0.0.1", "localhost"].includes(url.hostname)) {
      externalRequests.push(request.url());
    }
  });

  await page.goto(`${base}/`, { waitUntil: "domcontentloaded" });
  await page.waitForFunction(
    () => document.querySelector("#total-grains")?.textContent?.trim() === "50",
    null,
    { timeout: 10000 },
  );
  assert.equal(await page.textContent("#total-grains"), "50");
  assert.equal(await page.isVisible("#synthetic-note"), true);
  assert.equal(await page.locator("#class-bars .bar-track").count(), 4);

  await page.goto(`${base}/events`, { waitUntil: "domcontentloaded" });
  await page.waitForFunction(
    () => document.querySelector("#page-info")?.textContent?.includes("de 50"),
    null,
    { timeout: 10000 },
  );
  assert.ok((await page.textContent("#page-info"))?.includes("1–50 de 50"));

  await page.selectOption("#filter-class", "maduro");
  await page.waitForFunction(
    () => document.querySelector("#page-info")?.textContent?.includes("de 13"),
    null,
    { timeout: 10000 },
  );
  assert.ok((await page.textContent("#page-info"))?.includes("1–13 de 13"));

  await page.selectOption("#filter-class", "");
  await page.selectOption("#filter-result", "rechazo");
  await page.waitForFunction(
    () => document.querySelector("#page-info")?.textContent?.includes("de 12"),
    null,
    { timeout: 10000 },
  );
  assert.ok((await page.textContent("#page-info"))?.includes("1–12 de 12"));

  await page.selectOption("#filter-result", "");
  await page.waitForFunction(
    () => document.querySelector("#page-info")?.textContent?.includes("de 50"),
    null,
    { timeout: 10000 },
  );
  const [download] = await Promise.all([
    page.waitForEvent("download"),
    page.click("#export-csv"),
  ]);
  const downloadPath = await download.path();
  assert.ok(downloadPath);
  const lines = readFileSync(downloadPath, "utf8").split(/\r?\n/);
  assert.equal(lines.length, 51);

  await page.goto(`${base}/health`, { waitUntil: "domcontentloaded" });
  await page.waitForFunction(
    () => document.querySelector("#firmware")?.textContent?.includes("seed"),
    null,
    { timeout: 10000 },
  );
  const firmware = await page.textContent("#firmware");
  const counters = await page.locator("#counters-body tr").count();
  assert.ok(firmware?.includes("seed-0.1.0") && counters > 0);

  // MJPEG directo: full y crop, boundary y primera parte JPEG.
  for (const path of ["/video", "/video?crop=1"]) {
    const controller = new AbortController();
    const stream = await fetch(`${base}${path}`, { signal: controller.signal });
    assert.equal(stream.status, 200);
    assert.ok(
      (stream.headers.get("content-type") ?? "").startsWith(
        "multipart/x-mixed-replace",
      ),
    );
    const reader = stream.body.getReader();
    const first = await reader.read();
    controller.abort();
    const chunk = Buffer.from(first.value ?? []);
    assert.ok(chunk.includes(Buffer.from("--frame")));
    assert.ok(chunk.includes(Buffer.from("Content-Type: image/jpeg")));
    assert.ok(chunk.includes(Buffer.from([0xff, 0xd8])));
  }

  // Banner de cámara caída, simulado en el navegador.
  const cameraStatus = JSON.stringify({
    available: false,
    capture_index: null,
    width: 0,
    height: 0,
    frames: 0,
    ring_frames: 0,
    latest_frame_id: null,
    frame_missing: 0,
    fov_cm: 0,
    distance_cm: 0,
    bean_px_typical: 0,
    last_error: "smoke camera down",
    mode: "unavailable",
    apt: false,
    apt_geometry: false,
    apt_performance: "pending",
  });
  const roiDown = JSON.stringify({
    available: false,
    mode: "unavailable",
    apt: false,
    apt_geometry: false,
    apt_performance: "pending",
    macro_f1: 0,
    domain_test: "pending",
    calibration: "unmeasured",
    x: 0, y: 0, w: 0, h: 0,
    px_per_cm: 0,
    roi_x_center_norm: 0.4,
    source_w: 0,
    source_h: 0,
    crop_cm: null,
    window_cm: [8, 22],
    band_margins_px: null,
    bean_px_typical: 0,
    fps_capture: 0,
    fps_processed: 0,
    fourcc: "----",
    usb_port: "unknown",
    reasons: ["camera_down"],
  });
  await page.route("**/api/v1/camera/status", (route) =>
    route.fulfill({ status: 200, contentType: "application/json", body: cameraStatus }),
  );
  await page.route("**/api/v1/capture/roi", (route) =>
    route.fulfill({ status: 200, contentType: "application/json", body: roiDown }),
  );
  await page.route("**/video*", (route) =>
    route.fulfill({ status: 503, body: "camera unavailable" }),
  );
  await page.goto(`${base}/live`, { waitUntil: "domcontentloaded" });
  await page.waitForFunction(
    () => !document.querySelector("#camera-banner")?.classList.contains("hidden"),
    null,
    { timeout: 10000 },
  );
  assert.ok((await page.textContent("#camera-banner"))?.includes("Cámara no disponible"));
  await page.unroute("**/api/v1/camera/status");
  await page.unroute("**/api/v1/capture/roi");
  await page.unroute("**/video*");

  // /live con cámara, overlay, toggle y evento sintético nuevo.
  await page.goto(`${base}/live`, { waitUntil: "domcontentloaded" });
  await page.waitForFunction(
    () => document.querySelector("#camera-label")?.textContent?.includes("4k"),
    null,
    { timeout: 10000 },
  );
  await page.waitForFunction(
    () => {
      const image = document.querySelector("#live-video");
      return Boolean(image && image.naturalWidth > 0);
    },
    null,
    { timeout: 10000 },
  );
  assert.ok(await page.isVisible("#live-video"));
  assert.ok((await page.textContent("body"))?.includes("Vista completa con ROI"));
  await page.waitForFunction(
    () => !document.querySelector("#roi-overlay")?.classList.contains("hidden"),
    null,
    { timeout: 10000 },
  );
  assert.ok((await page.textContent("#roi-label"))?.includes("ventana 8-22 cm · recorte"));
  assert.ok((await page.textContent("#apt-badge"))?.includes("no apto"));

  await page.check("#show-crop");
  await page.waitForFunction(
    () => document.querySelector("#live-video")?.getAttribute("src")?.includes("crop=1"),
    null,
    { timeout: 10000 },
  );
  assert.equal(await page.isVisible("#roi-overlay"), false);
  await page.uncheck("#show-crop");
  await page.waitForFunction(
    () => !document.querySelector("#live-video")?.getAttribute("src")?.includes("crop=1"),
    null,
    { timeout: 10000 },
  );
  await page.waitForFunction(
    () => !document.querySelector("#roi-overlay")?.classList.contains("hidden"),
    null,
    { timeout: 10000 },
  );

  const latest = await (await fetch(`${base}/api/v1/capture/roi`)).json();
  assert.ok(latest.available && latest.apt_geometry);
  assert.equal(latest.apt_performance, "pending");
  assert.equal(latest.apt, false);
  const status = await (await fetch(`${base}/api/v1/camera/status`)).json();
  const currentFrameId = status.latest_frame_id;
  assert.ok(currentFrameId > 0);
  const postedAt = Date.now();
  const event = {
    schema_version: 1,
    event_id: "smoke-live:1",
    boot_id: "smoke-live",
    seq: 1,
    frame_id: currentFrameId,
    ts_ms: Date.now(),
    ts_mono_ns: 1_000_000,
    class_id: 0,
    class_name: "maduro",
    score: 0.91,
    bbox: [180, 170, 460, 330],
    weight_g: 1.6,
    latency_ms: { decode: 1.0, infer: 1.0, post: 1.0, total: 3.0 },
    decision_ms: 1.0,
    result: "maduro",
    gate: "mg90s",
    belt_state: "running",
    fault: null,
    firmware: "smoke-live-0.1.0",
    config_hash: "smoke-live",
    synthetic: true,
  };
  const post = await fetch(`${base}/api/v1/events`, {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(event),
  });
  assert.equal(post.status, 201);

  const thumbnail = await fetch(
    `${base}/api/v1/events/smoke-live:1/frame.jpg`,
  );
  assert.equal(thumbnail.status, 200);
  assert.equal(thumbnail.headers.get("content-type"), "image/jpeg");
  assert.ok((await thumbnail.arrayBuffer()).byteLength > 1000);

  await page.waitForFunction(
    () => {
      const image = document.querySelector('#live-strip img[src*="/frame.jpg"]');
      if (!(image && image.complete && image.naturalWidth >= 300)) return false;
      return Boolean(image.closest("article")?.querySelector(".badge-synth"));
    },
    null,
    { timeout: 5000 },
  );
  const elapsed = Date.now() - postedAt;
  assert.ok(elapsed < 2500, `la tira tardó ${elapsed} ms en mostrar el evento`);
  assert.ok((await page.textContent("#live-strip"))?.includes("91.0%"));

  assert.deepEqual(externalRequests, []);

  await stopServer(server);
  await page.waitForTimeout(7000);
  assert.equal(await page.isVisible("#global-banner"), true);

  console.log(`smoke: OK (evento live visible en ${elapsed} ms)`);
} finally {
  if (browser) await browser.close();
  if (server) await stopServer(server);
  cleanupSmokeDb();
}
