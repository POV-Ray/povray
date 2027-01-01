// POV-Ray render worker.
//
// Hosts one long-lived instance of the Emscripten module (`povray.js` /
// `povray.wasm`) and runs any number of render jobs on it. POV-Ray's `main()`
// runs on a pthread (PROXY_TO_PTHREAD) and waits for jobs (see
// web/src/webconsole.cpp), so this worker's own event loop stays free to
// service file-system calls and to poll the preview framebuffer.
//
// The instance is reused because creating a fresh one per render leaks: each
// instance reserves a large shared WebAssembly memory, which browsers do not
// reliably reclaim when the worker is terminated.
//
// Emscripten starts its pthread workers from this same script (it uses
// `self.location` as the script URL), so a worker named "em-pthread" only
// needs to load the module; `povray.js` bootstraps itself in that case.
//
// The messages this worker accepts and sends are listed under "Render worker
// protocol" in web/README.md.

'use strict';

// The page passes the build version as a query string (see app.js); pass it
// on to the files loaded from here.
const VERSION_QUERY = self.location.search;

importScripts('povray.js' + VERSION_QUERY);

if (self.name !== 'em-pthread') {
  // Increment when the message format changes in a way that breaks callers.
  const PROTOCOL_VERSION = 1;
  const JOB_ARGS_FILE = '/povweb/job.args';  // see webconsole.cpp
  const OUT_DIR = '/out';
  const LOCAL_ROOT = '/work';

  let povray = null;          // Emscripten module instance
  let startup = null;         // promise resolved once POV-Ray is ready for jobs
  let job = null;             // current job: {cwd, written (path -> data sent), finished}
  let previewTimer = 0;
  let lastSerial = -1;
  const lazyFiles = new Map(); // path -> url of example files mounted lazily

  const post = (msg, transfer) => self.postMessage(msg, transfer || []);

  self.onmessage = (event) => {
    const msg = event.data;
    if (msg.type === 'init') {
      start().catch(reportFatal);
    } else if (msg.type === 'render') {
      start().then(() => runJob(msg), reportFatal);
    } else if (msg.type === 'cancel') {
      if (povray && job) povray._povweb_cancel();
    }
  };

  function reportFatal(err) {
    post({ type: 'fatal', message: String((err && err.stack) || err) });
  }

  // Lines prefixed with \x01 are structured events from webconsole.cpp.
  function handleStdout(line) {
    if (line.charCodeAt(0) === 1) {
      const space = line.indexOf(' ');
      const kind = line.slice(1, space < 0 ? undefined : space);
      const rest = space < 0 ? '' : line.slice(space + 1);
      if (kind === 'STATUS') post({ type: 'status', text: rest });
      else if (kind === 'STATE') post({ type: 'state', state: rest });
      else if (kind === 'FRAME') {
        const [current, total] = rest.split(' ').map(Number);
        post({ type: 'frame', current, total });
      }
      return;
    }
    post({ type: 'log', stream: 'stdout', text: line });
  }

  function start() {
    if (startup) return startup;
    const base = new URL('.', self.location.href).href;
    startup = new Promise((resolve, reject) => {
      createPovray({
        print: handleStdout,
        printErr: (text) => post({ type: 'log', stream: 'stderr', text }),
        locateFile: (path) => base + path + VERSION_QUERY,
        povwebReady: (ok) => (ok ? resolve() : reject(new Error('POV-Ray failed to initialize'))),
        povwebJobDone: (code) => finishJob(code),
        onAbort: (what) => reject(new Error('POV-Ray aborted: ' + what)),
        preRun: [(Module) => {
          const FS = Module.FS;
          // An (empty) user configuration file keeps POV-Ray from warning about it.
          writeFile(FS, '/home/web_user/.povray/3.8/povray.conf', '');
          mkdirTree(FS, OUT_DIR);
          mkdirTree(FS, LOCAL_ROOT);
          mkdirTree(FS, JOB_ARGS_FILE.slice(0, JOB_ARGS_FILE.lastIndexOf('/')));
        }],
      }).then((instance) => {
        povray = instance;
        // Starts the job loop on its own thread; returns immediately.
        povray.callMain([]);
      }, reject);
    });
    startup.then(() => post({
      type: 'ready',
      protocol: PROTOCOL_VERSION,
      povrayVersion: povray.UTF8ToString(povray._povweb_version()),
    }), () => {});
    return startup;
  }

  // ---------------------------------------------------------------------------
  // File system helpers
  // ---------------------------------------------------------------------------

  function mkdirTree(FS, path) {
    let cur = '';
    for (const part of path.split('/')) {
      if (!part) continue;
      cur += '/' + part;
      try { FS.mkdir(cur); } catch (e) { /* exists */ }
    }
  }

  function writeFile(FS, path, data) {
    mkdirTree(FS, path.slice(0, path.lastIndexOf('/')) || '/');
    try { FS.unlink(path); } catch (e) { /* did not exist (or was a lazy file) */ }
    FS.writeFile(path, typeof data === 'string' ? data : new Uint8Array(data));
  }

  function mountLazy(FS, path, url) {
    const slash = path.lastIndexOf('/');
    const dir = path.slice(0, slash);
    mkdirTree(FS, dir);
    FS.createLazyFile(dir, path.slice(slash + 1), url, true, false);
  }

  /** Delete the contents of a directory that holds no lazy files. */
  function clearDir(FS, dir) {
    let names = [];
    try { names = FS.readdir(dir); } catch (e) { return; }
    for (const name of names) {
      if (name === '.' || name === '..') continue;
      const path = dir + '/' + name;
      if (FS.isDir(FS.lstat(path).mode)) {
        clearDir(FS, path);
        FS.rmdir(path);
      } else {
        FS.unlink(path);
      }
    }
  }

  /** Whether a file of the project still has the content that was written before the render. */
  function isAsSent(FS, path, sent) {
    const before = typeof sent === 'string' ? new TextEncoder().encode(sent) : new Uint8Array(sent);
    if (FS.stat(path).size !== before.length) return false;
    const now = FS.readFile(path);
    return before.every((byte, i) => byte === now[i]);
  }

  // Gather regular files under `dir` (recursively), skipping the inputs that
  // the render has not changed.
  function collectFiles(FS, dir, prefix, out) {
    let names = [];
    try { names = FS.readdir(dir); } catch (e) { return out; }
    for (const name of names.sort()) {
      // Skip POV-Ray's internal continue-trace state file.
      if (name === '.' || name === '..' || name.endsWith('.pov-state')) continue;
      const path = dir + '/' + name;
      // Never stat inputs: stat'ing a lazy file would download it.
      if (job.written.has(path)) {
        if (isAsSent(FS, path, job.written.get(path))) continue;
      } else if (lazyFiles.has(path)) continue;
      const mode = FS.stat(path).mode;
      if (FS.isDir(mode)) {
        collectFiles(FS, path, prefix + name + '/', out);
      } else if (FS.isFile(mode)) {
        out.push({ name: prefix + name, path, data: FS.readFile(path).buffer });
      }
    }
    return out;
  }

  // ---------------------------------------------------------------------------
  // Jobs
  // ---------------------------------------------------------------------------

  function runJob(msg) {
    if (job) {
      refuseJob('A render is already running.');
      return;
    }
    try {
      submitJob(msg);
    } catch (e) {
      if (job) restoreFiles(povray.FS, [], job.written);
      job = null;
      refuseJob('Could not start the render: ' + ((e && e.message) || e));
    }
  }

  // Answers a job that did not start. The running job, if any, is unaffected.
  function refuseJob(message) {
    post({ type: 'log', stream: 'stderr', text: message });
    post({ type: 'done', code: 1, refused: true, outputs: [], memory: povray.wasmMemory.buffer.byteLength });
  }

  function submitJob(msg) {
    const FS = povray.FS;
    FS.chdir('/');

    // Example scenes, fetched on demand when POV-Ray opens them.
    for (const file of msg.lazyFiles || []) {
      if (lazyFiles.has(file.path)) continue;
      try { mountLazy(FS, file.path, file.url); } catch (e) { continue; }
      lazyFiles.set(file.path, file.url);
    }

    clearDir(FS, OUT_DIR);
    clearDir(FS, LOCAL_ROOT);

    job = { cwd: msg.cwd, written: new Map(), finished: false };

    // Files of the current project (edited scene text, user-supplied assets).
    for (const file of msg.files || []) {
      writeFile(FS, file.path, file.data);
      job.written.set(file.path, file.data);
    }

    mkdirTree(FS, msg.cwd);
    FS.chdir(msg.cwd);

    FS.writeFile(JOB_ARGS_FILE, msg.args.join('\n') + '\n');
    povray._povweb_set_clear_between_frames(msg.clearBetweenFrames ? 1 : 0);
    lastSerial = -1;
    post({ type: 'started' });
    previewTimer = setInterval(pollPreview, 100);
    povray._povweb_submit();
  }

  function finishJob(code) {
    if (!job || job.finished) return;
    job.finished = true;
    clearInterval(previewTimer);
    pollPreview(true);

    const FS = povray.FS;
    const outputs = [];
    try {
      // Rendered images, then any files the scene itself wrote (#fopen, etc.).
      collectFiles(FS, OUT_DIR, '', outputs);
      collectFiles(FS, job.cwd, '', outputs);
    } catch (e) {
      post({ type: 'log', stream: 'stderr', text: 'Could not read output files: ' + e });
    }

    restoreFiles(FS, outputs, job.written);
    job = null;

    const files = outputs.map((o) => ({ name: o.name, data: o.data }));
    const memory = povray.wasmMemory.buffer.byteLength;  // for diagnostics
    post({ type: 'done', code, outputs: files, memory }, files.map((o) => o.data));
  }

  // Put the file system back the way it was before a job, for the next one.
  function restoreFiles(FS, outputs, written) {
    try {
      FS.chdir('/');
      for (const o of outputs) {
        try { FS.unlink(o.path); } catch (e) { /* already gone */ }
      }
      for (const path of written.keys()) {
        try { FS.unlink(path); } catch (e) { /* already gone */ }
        // Restore example files that the job replaced with edited versions.
        if (lazyFiles.has(path)) mountLazy(FS, path, lazyFiles.get(path));
      }
    } catch (e) {
      post({ type: 'log', stream: 'stderr', text: 'Could not clean up after the render: ' + e });
    }
  }

  function pollPreview(force) {
    if (!povray) return;
    const serial = povray._povweb_frame_serial();
    if (!force && serial === lastSerial) return;
    // Pointers above 2 GB come back from WebAssembly as negative numbers.
    const ptr = povray._povweb_framebuffer() >>> 0;
    const width = povray._povweb_width();
    const height = povray._povweb_height();
    if (!ptr || !width || !height) return;
    lastSerial = serial;
    // Copy out of the shared heap; ImageData cannot wrap shared memory.
    const pixels = new Uint8ClampedArray(povray.wasmMemory.buffer, ptr, width * height * 4).slice();
    post({ type: 'preview', width, height, pixels: pixels.buffer }, [pixels.buffer]);
  }
}
