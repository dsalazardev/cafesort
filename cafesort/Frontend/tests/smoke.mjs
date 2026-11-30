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
const base = "http://127.0.0.1:8010";
const distIndex = path.join(frontendRoot, "dist", "index.html");

function sleep(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

function cleanupSmokeDb() {
  for (const suffix of ["", "-wal", "-shm"]) {
    rmSync(`${smokeDb}${suffix}`, { force: true });
  }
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

let server;
let browser;
try {
  server = spawn(
    python,
    ["-m", "uvicorn", "app.main:app", "--host", "127.0.0.1", "--port", "8010"],
    {
      cwd: backendDir,
      stdio: "ignore",
      env: { ...process.env, CAFESORT_DB: smokeDb },
    },
  );
  server.on("error", (error) => {
    console.error("uvicorn spawn error", error);
  });
  await waitForHealth();

  browser = await chromium.launch({ channel: "msedge", headless: true });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });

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

  await stopServer(server);
  await page.waitForTimeout(7000);
  assert.equal(await page.isVisible("#global-banner"), true);

  console.log("smoke: 9/9 assertions passed");
} finally {
  if (browser) await browser.close();
  if (server) await stopServer(server);
  cleanupSmokeDb();
}
