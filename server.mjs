import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import { execFileSync } from 'node:child_process';

const PORT = Number(process.env.PORT || 3000);
const ROOT_DIR = process.cwd();
const SHACC_DIR = path.join(ROOT_DIR, 'shacc-compile');
const BUILD_DIR = path.join(os.tmpdir(), 'shacc_compile_host');
const CLI_BIN = path.join(BUILD_DIR, 'shacccg_cli');
const TEST_BIN = path.join(BUILD_DIR, 'shacc_tests');

function ensureCompilerBuilt() {
  const sources = [
    'src/frontend/cg_preprocessor.cpp',
    'src/frontend/cg_lexer.cpp',
    'src/frontend/cg_parser.cpp',
    'src/frontend/cg_lower.cpp',
    'src/backend/usse_encoder.cpp',
    'src/backend/reg_alloc.cpp',
    'src/backend/gxp_builder.cpp',
    'src/abi/shacccg_api.cpp',
  ].map((rel) => path.join(SHACC_DIR, rel));

  const testExtraSources = [
    'ref_vita3k/shader/src/usse_disasm.cpp',
    'ref_vita3k/gxm/src/gxp.cpp',
  ].map((rel) => path.join(SHACC_DIR, rel));

  const watchFiles = [
    ...sources,
    ...testExtraSources,
    path.join(SHACC_DIR, 'src/cli/main.cpp'),
    path.join(SHACC_DIR, 'tests/real_world/test_shacccg.cpp'),
  ];

  if (fs.existsSync(CLI_BIN) && fs.existsSync(TEST_BIN)) {
    const binTime = Math.min(fs.statSync(CLI_BIN).mtimeMs, fs.statSync(TEST_BIN).mtimeMs);
    const anyNewer = watchFiles.some((f) => fs.existsSync(f) && fs.statSync(f).mtimeMs > binTime);
    if (!anyNewer) {
      return;
    }
  }
  fs.mkdirSync(BUILD_DIR, { recursive: true });

  const includes = [
    path.join(SHACC_DIR, 'include'),
    path.join(SHACC_DIR, 'ref_vita3k/gxm/include'),
    path.join(SHACC_DIR, 'ref_vita3k/shader/include'),
    path.join(SHACC_DIR, 'ref_vita3k/util/include'),
  ].flatMap((inc) => ['-I', inc]);

  const objs = [];
  for (const src of sources) {
    const obj = path.join(BUILD_DIR, path.basename(src, '.cpp') + '.o');
    execFileSync('g++', ['-std=c++17', '-O2', '-Wall', '-Wextra', ...includes, '-c', src, '-o', obj], {
      encoding: 'utf8',
    });
    objs.push(obj);
  }

  const testObjs = [...objs];
  for (const src of testExtraSources) {
    const obj = path.join(BUILD_DIR, path.basename(src, '.cpp') + '.o');
    execFileSync('g++', ['-std=c++17', '-O2', '-Wall', '-Wextra', ...includes, '-c', src, '-o', obj], {
      encoding: 'utf8',
    });
    testObjs.push(obj);
  }

  execFileSync('g++', ['-std=c++17', '-O2', ...includes, path.join(SHACC_DIR, 'src/cli/main.cpp'), ...objs, '-o', CLI_BIN], {
    encoding: 'utf8',
  });
  execFileSync('g++', ['-std=c++17', '-O2', ...includes, path.join(SHACC_DIR, 'tests/real_world/test_shacccg.cpp'), ...testObjs, '-o', TEST_BIN], {
    encoding: 'utf8',
  });
}

function readJsonBody(req) {
  return new Promise((resolve, reject) => {
    const chunks = [];
    let total = 0;
    req.on('data', (c) => {
      total += c.length;
      if (total > 1024 * 1024) {
        reject(new Error('Payload too large'));
        req.destroy();
        return;
      }
      chunks.push(c);
    });
    req.on('end', () => {
      try {
        resolve(JSON.parse(Buffer.concat(chunks).toString('utf8') || '{}'));
      } catch (err) {
        reject(err);
      }
    });
    req.on('error', reject);
  });
}

function listProjectFiles(dir, base = dir) {
  const results = [];
  if (!fs.existsSync(dir)) return results;
  for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
    const full = path.join(dir, entry.name);
    if (entry.isDirectory()) {
      results.push(...listProjectFiles(full, base));
    } else {
      results.push(path.relative(base, full));
    }
  }
  return results.sort();
}

const HTML = `<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8" />
  <meta name="viewport" content="width=device-width, initial-scale=1.0" />
  <title>shacc-compile — SceShaccCg &amp; GXP Compiler Workbench</title>
  <style>
    :root {
      --bg: #0f1117;
      --panel: #171a23;
      --border: #282d3d;
      --text: #e6e9f2;
      --muted: #939bb0;
      --accent: #4c8dff;
      --ok: #34d399;
      --err: #f87171;
      --mono: ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, monospace;
    }
    * { box-sizing: border-box; }
    body {
      margin: 0;
      font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
      background: var(--bg);
      color: var(--text);
      min-height: 100vh;
      display: flex;
      flex-direction: column;
    }
    header {
      padding: 14px 20px;
      border-bottom: 1px solid var(--border);
      display: flex;
      align-items: center;
      justify-content: space-between;
      gap: 16px;
      background: var(--panel);
    }
    header h1 {
      margin: 0;
      font-size: 16px;
      font-weight: 600;
    }
    header .sub {
      color: var(--muted);
      font-size: 13px;
    }
    .toolbar {
      display: flex;
      flex-wrap: wrap;
      gap: 10px;
      align-items: center;
      padding: 12px 20px;
      border-bottom: 1px solid var(--border);
      background: #13161e;
    }
    select, input, button {
      background: var(--panel);
      color: var(--text);
      border: 1px solid var(--border);
      border-radius: 6px;
      padding: 7px 11px;
      font-size: 13px;
    }
    button.primary {
      background: var(--accent);
      border-color: var(--accent);
      color: #fff;
      font-weight: 600;
      cursor: pointer;
    }
    button { cursor: pointer; }
    main {
      flex: 1;
      display: grid;
      grid-template-columns: 1.15fr 1fr;
      gap: 1px;
      background: var(--border);
      min-height: 0;
    }
    @media (max-width: 900px) {
      main { grid-template-columns: 1fr; }
    }
    .pane {
      background: var(--bg);
      display: flex;
      flex-direction: column;
      min-height: 420px;
    }
    .pane-title {
      padding: 10px 16px;
      font-size: 12px;
      font-weight: 600;
      text-transform: uppercase;
      letter-spacing: 0.05em;
      color: var(--muted);
      border-bottom: 1px solid var(--border);
      background: var(--panel);
      display: flex;
      justify-content: space-between;
      align-items: center;
    }
    textarea {
      flex: 1;
      width: 100%;
      background: var(--bg);
      color: var(--text);
      border: 0;
      padding: 16px;
      font-family: var(--mono);
      font-size: 13px;
      line-height: 1.5;
      resize: none;
      outline: none;
    }
    pre {
      margin: 0;
      padding: 14px 16px;
      font-family: var(--mono);
      font-size: 12.5px;
      line-height: 1.45;
      white-space: pre-wrap;
      word-break: break-word;
      overflow: auto;
    }
    .output-scroll {
      flex: 1;
      overflow: auto;
      display: flex;
      flex-direction: column;
      gap: 12px;
      padding: 16px;
    }
    .card {
      background: var(--panel);
      border: 1px solid var(--border);
      border-radius: 8px;
      overflow: hidden;
    }
    .card-hd {
      padding: 8px 12px;
      font-size: 12px;
      font-weight: 600;
      color: var(--muted);
      border-bottom: 1px solid var(--border);
    }
    .ok { color: var(--ok); }
    .err { color: var(--err); }
  </style>
</head>
<body>
  <header>
    <div>
      <h1>shacc-compile — SceShaccCg &amp; GXP Compiler</h1>
      <div class="sub">Standalone clean-room PS Vita Cg &rarr; USSE / .gxp compiler (VitaSDK .suprx + host CLI)</div>
    </div>
    <button id="runTestsBtn">Run Unit Tests</button>
  </header>
  <div class="toolbar">
    <label>Preset:
      <select id="preset">
        <option value="pbr_metallic_roughness_f.cg">PBR Metallic-Roughness (GGX Fragment)</option>
        <option value="vitagl_ffp_sprite_v.cg">VitaGL FFP Lights &amp; Clip (Vertex)</option>
        <option value="vitagl_ffp_sprite_f.cg">VitaGL FFP Sampler Array (Fragment)</option>
        <option value="sprite_batch_2d_v.cg">2D Sprite Batch Atlas (Vertex)</option>
        <option value="sdf_font_2d_f.cg">2D SDF Smoothstep Font (Fragment)</option>
        <option value="gaussian_blur_2d_f.cg">2D Separable Gaussian Blur (Fragment)</option>
        <option value="crt_scanline_2d_f.cg">2D CRT Scanline &amp; Curvature (Fragment)</option>
        <option value="normal_map_tangent_v.cg">TBN Normal Mapping (Vertex)</option>
        <option value="shadow_pcf_f.cg">4-Tap PCF Shadow Map (Fragment)</option>
        <option value="water_refraction_f.cg">Water Refraction &amp; Fresnel (Fragment)</option>
        <option value="post_bloom_fx_f.cg">Post-Process Bloom + ACES (Fragment)</option>
        <option value="particle_billboard_v.cg">GPU Particle Billboard (Vertex)</option>
        <option value="cel_toon_outline_f.cg">Cel/Toon + fwidth + Dissolve (Fragment)</option>
        <option value="mvp_transform_v.cg">Skinned Mesh MVP (Vertex)</option>
        <option value="phong_lighting_f.cg">Blinn-Phong Multi-Light (Fragment)</option>
        <option value="multitex_lightmap_f.cg">Multitex Lightmap + Cubemap (Fragment)</option>
        <option value="alpha_cutout_f.cg">Alpha Cutout Sprite clip() (Fragment)</option>
        <option value="vitagl_2d_ui.cg">VitaGL 2D UI (Vertex)</option>
      </select>
    </label>
    <label>Profile:
      <select id="profile">
        <option value="vp">Vertex (-vs)</option>
        <option value="fp">Fragment (-fs)</option>
      </select>
    </label>
    <label>Entry:
      <input id="entry" value="main" size="10" />
    </label>
    <button id="compileBtn" class="primary">Compile to .gxp</button>
    <button id="downloadBtn" disabled>Download .gxp</button>
  </div>
  <main>
    <section class="pane">
      <div class="pane-title">
        <span>Cg Shader Source</span>
        <span id="status"></span>
      </div>
      <textarea id="source" spellcheck="false"></textarea>
    </section>
    <section class="pane">
      <div class="pane-title">
        <span>GXP Reflection, USSE Summary &amp; Files</span>
        <span id="byteCount"></span>
      </div>
      <div class="output-scroll">
        <div class="card">
          <div class="card-hd">Compiler Output</div>
          <pre id="resultOut">Click "Compile to .gxp" to compile the shader.</pre>
        </div>
        <div class="card">
          <div class="card-hd">GXP Binary Hex Preview (first 256 bytes)</div>
          <pre id="hexOut"></pre>
        </div>
        <div class="card">
          <div class="card-hd">shacc-compile/ Project Layout</div>
          <pre id="filesOut"></pre>
        </div>
      </div>
    </section>
  </main>
  <script>
    const sourceEl = document.getElementById('source');
    const profileEl = document.getElementById('profile');
    const presetEl = document.getElementById('preset');
    const entryEl = document.getElementById('entry');
    const resultOut = document.getElementById('resultOut');
    const hexOut = document.getElementById('hexOut');
    const filesOut = document.getElementById('filesOut');
    const statusEl = document.getElementById('status');
    const byteCountEl = document.getElementById('byteCount');
    const downloadBtn = document.getElementById('downloadBtn');
    let lastBytes = null;
    let PRESETS = {};

    async function loadPresets() {
      const res = await fetch('/api/presets');
      const data = await res.json();
      PRESETS = data.presets || {};
      const initial = PRESETS['pbr_metallic_roughness_f.cg'] ? 'pbr_metallic_roughness_f.cg' : Object.keys(PRESETS)[0];
      if (initial) {
        presetEl.value = initial;
        loadPreset(initial);
      }
    }

    function loadPreset(key) {
      if (!PRESETS[key]) return;
      sourceEl.value = PRESETS[key].code;
      profileEl.value = PRESETS[key].profile;
    }

    presetEl.addEventListener('change', () => loadPreset(presetEl.value));
    loadPresets();

    async function loadFiles() {
      const res = await fetch('/api/files');
      const data = await res.json();
      filesOut.textContent = (data.files || []).join('\\n');
    }
    loadFiles();

    document.getElementById('compileBtn').addEventListener('click', async () => {
      statusEl.textContent = 'Compiling...';
      statusEl.className = '';
      downloadBtn.disabled = true;
      lastBytes = null;
      const res = await fetch('/api/compile', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          source: sourceEl.value,
          profile: profileEl.value,
          entry: entryEl.value || 'main'
        })
      });
      const data = await res.json();
      if (data.ok) {
        statusEl.textContent = 'Compiled OK';
        statusEl.className = 'ok';
        byteCountEl.textContent = data.size + ' bytes';
        resultOut.textContent = data.info;
        hexOut.textContent = data.hexPreview || '';
        lastBytes = Uint8Array.from(atob(data.base64), (c) => c.charCodeAt(0));
        downloadBtn.disabled = false;
      } else {
        statusEl.textContent = 'Compile Error';
        statusEl.className = 'err';
        byteCountEl.textContent = '';
        resultOut.textContent = data.error || 'Unknown error';
        hexOut.textContent = '';
      }
    });

    document.getElementById('runTestsBtn').addEventListener('click', async () => {
      resultOut.textContent = 'Running unit tests...';
      const res = await fetch('/api/test', { method: 'POST' });
      const data = await res.json();
      statusEl.textContent = data.ok ? 'Tests Passed' : 'Tests Failed';
      statusEl.className = data.ok ? 'ok' : 'err';
      resultOut.textContent = data.output || data.error || '';
    });

    downloadBtn.addEventListener('click', () => {
      if (!lastBytes) return;
      const blob = new Blob([lastBytes], { type: 'application/octet-stream' });
      const url = URL.createObjectURL(blob);
      const a = document.createElement('a');
      a.href = url;
      a.download = 'shader_' + profileEl.value + '.gxp';
      a.click();
      URL.revokeObjectURL(url);
    });
  </script>
</body>
</html>`;

const server = http.createServer(async (req, res) => {
  const url = req.url || '/';

  if (req.method === 'GET' && url === '/') {
    res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' });
    res.end(HTML);
    return;
  }

  if (req.method === 'GET' && url === '/api/files') {
    res.writeHead(200, { 'Content-Type': 'application/json' });
    res.end(JSON.stringify({ files: listProjectFiles(SHACC_DIR) }));
    return;
  }

  if (req.method === 'GET' && url === '/api/presets') {
    const shaderDir = path.join(SHACC_DIR, 'tests/real_world');
    const presets = {};
    if (fs.existsSync(shaderDir)) {
      for (const file of fs.readdirSync(shaderDir).sort()) {
        if (!file.endsWith('.cg')) continue;
        const isVp = file.endsWith('_v.cg') || file === 'vitagl_2d_ui.cg';
        presets[file] = {
          profile: isVp ? 'vp' : 'fp',
          code: fs.readFileSync(path.join(shaderDir, file), 'utf8'),
        };
      }
    }
    res.writeHead(200, { 'Content-Type': 'application/json' });
    res.end(JSON.stringify({ presets }));
    return;
  }

  if (req.method === 'POST' && url === '/api/compile') {
    try {
      ensureCompilerBuilt();
      const body = await readJsonBody(req);
      const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'shacc_job_'));
      const inPath = path.join(tmpDir, 'shader.cg');
      const outPath = path.join(tmpDir, 'shader.gxp');
      fs.writeFileSync(inPath, String(body.source || ''), 'utf8');
      const profFlag = body.profile === 'fp' ? '-fs' : '-vs';
      const entry = String(body.entry || 'main').replace(/[^a-zA-Z0-9_]/g, '') || 'main';
      try {
        const info = execFileSync(CLI_BIN, [profFlag, '-entry', entry, '-info', '-o', outPath, inPath], {
          encoding: 'utf8',
          stdio: ['ignore', 'pipe', 'pipe'],
        });
        const bin = fs.readFileSync(outPath);
        const previewBytes = bin.subarray(0, Math.min(256, bin.length));
        const lines = [];
        for (let i = 0; i < previewBytes.length; i += 16) {
          const slice = previewBytes.subarray(i, i + 16);
          const hex = Array.from(slice, (b) => b.toString(16).padStart(2, '0')).join(' ');
          const ascii = Array.from(slice, (b) => (b >= 32 && b < 127 ? String.fromCharCode(b) : '.')).join('');
          lines.push(i.toString(16).padStart(4, '0') + ': ' + hex.padEnd(48, ' ') + ' ' + ascii);
        }
        res.writeHead(200, { 'Content-Type': 'application/json' });
        res.end(JSON.stringify({
          ok: true,
          size: bin.length,
          info,
          hexPreview: lines.join('\n'),
          base64: bin.toString('base64'),
        }));
      } catch (err) {
        res.writeHead(200, { 'Content-Type': 'application/json' });
        res.end(JSON.stringify({ ok: false, error: (err.stderr || err.message || String(err)).toString() }));
      } finally {
        fs.rmSync(tmpDir, { recursive: true, force: true });
      }
    } catch (err) {
      res.writeHead(500, { 'Content-Type': 'application/json' });
      res.end(JSON.stringify({ ok: false, error: err.message }));
    }
    return;
  }

  if (req.method === 'POST' && url === '/api/test') {
    try {
      ensureCompilerBuilt();
      const output = execFileSync(TEST_BIN, [], { encoding: 'utf8' });
      res.writeHead(200, { 'Content-Type': 'application/json' });
      res.end(JSON.stringify({ ok: true, output }));
    } catch (err) {
      res.writeHead(200, { 'Content-Type': 'application/json' });
      res.end(JSON.stringify({ ok: false, error: (err.stderr || err.stdout || err.message).toString() }));
    }
    return;
  }

  res.writeHead(404, { 'Content-Type': 'text/plain' });
  res.end('Not Found');
});

server.listen(PORT, '0.0.0.0', () => {
  console.log(`shacc-compile workbench listening on http://0.0.0.0:${PORT}`);
});
