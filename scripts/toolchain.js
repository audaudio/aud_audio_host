// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// What the scripts that compile C++ share: the compiler, the sources of
// other packages and of the vendored SDK, and a cache by the hash of all
// inputs.

'use strict';

const { createHash } = require('node:crypto');
const { spawn, spawnSync } = require('node:child_process');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { fileURLToPath, pathToFileURL } = require('node:url');

const root = path.resolve(__dirname, '..');
const windows = process.platform === 'win32';
const sdk = path.join(root, 'src', 'third_party', 'vst3sdk');

// On Windows clang++, lld-link and llvm-lib come from the LLVM of Visual
// Studio (component "C++ Clang compiler for Windows").
function useVisualStudioLlvm() {
  const vswhere = path.join(
    process.env['ProgramFiles(x86)'] || 'C:/Program Files (x86)',
    'Microsoft Visual Studio',
    'Installer',
    'vswhere.exe',
  );
  const args = ['-latest', '-products', '*', '-find'];
  const found = spawnSync(
    vswhere,
    [...args, 'VC/Tools/Llvm/x64/bin/clang++.exe'],
    { encoding: 'utf8' },
  );
  const clang = found.status === 0 ? found.stdout.split(/\r?\n/)[0].trim() : '';
  if (!clang) throw new Error('Install the C++ Clang compiler of Visual Studio');
  const bin = path.dirname(clang);
  if (!process.env.PATH.split(path.delimiter).includes(bin)) {
    process.env.PATH = [bin, process.env.PATH].join(path.delimiter);
  }
}

// The `src` directory of a package, resolved through the package config.
function packageSrc(name) {
  let dir = root;
  while (!fs.existsSync(path.join(dir, '.dart_tool', 'package_config.json'))) {
    if (dir === path.dirname(dir)) throw new Error('Run flutter pub get first');
    dir = path.dirname(dir);
  }
  const file = path.join(dir, '.dart_tool', 'package_config.json');
  const config = JSON.parse(fs.readFileSync(file, 'utf8'));
  const entry = config.packages.find((p) => p.name === name);
  if (!entry) throw new Error(`Package ${name} is not in the package config`);
  return path.join(
    fileURLToPath(new URL(entry.rootUri, pathToFileURL(file))),
    'src',
  );
}

function listFiles(directory, ...extensions) {
  return fs
    .readdirSync(directory)
    .filter((file) => extensions.includes(path.extname(file)))
    .map((file) => path.join(directory, file))
    .sort();
}

// The translation units of the vendored SDK.
function sdkSources() {
  return fs
    .readFileSync(path.join(sdk, 'SOURCES.txt'), 'utf8')
    .split(/\r?\n/)
    .filter(Boolean)
    .map((file) => path.join(sdk, file));
}

// The first letters of the hash over `settings` and the content of `files`.
function digest(settings, files) {
  const hash = createHash('sha256').update(JSON.stringify(settings));
  for (const file of files) hash.update(file).update(fs.readFileSync(file));
  return hash.digest('hex').slice(0, 16);
}

function clang(args) {
  return new Promise((resolve, reject) => {
    const child = spawn('clang++', args, { stdio: 'inherit' });
    child.on('error', reject);
    child.on('exit', (code) =>
      code === 0 ? resolve() : reject(new Error('clang++ failed')),
    );
  });
}

// Compiles `sources` side by side into objects under `dir`; what is there
// already is kept. `headers` are the ones a source may include.
async function compile(sources, { dir, flags, headers }) {
  fs.mkdirSync(dir, { recursive: true });
  const base = digest(flags, headers);
  const objects = sources.map((file) =>
    path.join(dir, `${path.basename(file)}_${digest(base, [file])}.o`),
  );
  const waiting = sources
    .map((file, i) => [file, objects[i]])
    .filter(([, object]) => !fs.existsSync(object));
  const work = async () => {
    for (let job = waiting.pop(); job; job = waiting.pop()) {
      const [file, object] = job;
      // Complete or not there: a build that is stopped leaves no half object.
      const part = `${object}.${process.pid}`;
      // The warnings of the SDK are not ours.
      const quiet = file.startsWith(sdk) ? ['-w'] : [];
      await clang([...flags, ...quiet, '-c', file, '-o', part]);
      fs.renameSync(part, object);
    }
  };
  const lanes = Math.max(2, Math.floor(os.availableParallelism() / 2));
  await Promise.all(Array.from({ length: lanes }, work));
  return objects;
}

// The libraries of Windows that the host and its tests need.
const systemLibraries = [
  ...['advapi32', 'avrt', 'gdi32', 'ole32', 'shell32', 'user32'],
];

// Where the runtime of the sanitizers lies, before the PATH.
function sanitizerRuntime() {
  const found = spawnSync('clang++', ['-print-resource-dir'], {
    encoding: 'utf8',
  });
  const lib = path.join(found.stdout.trim(), 'lib', 'windows');
  return [lib, process.env.PATH].join(path.delimiter);
}

// Links objects of Windows into `name` in a folder of its own below `dir`,
// with the files `beside` next to it; resolves to its path.
async function link(objects, { dir, name, sanitize = [], flags = [], beside = [] }) {
  const folder = path.join(
    dir,
    `${path.parse(name).name}_${digest(flags, [...objects, ...beside])}`,
  );
  const binary = path.join(folder, name);
  if (fs.existsSync(binary)) return binary;
  fs.mkdirSync(folder, { recursive: true });
  for (const file of beside) {
    fs.copyFileSync(file, path.join(folder, path.basename(file)));
  }
  await clang([
    ...objects,
    ...sanitize,
    ...flags,
    '-fuse-ld=lld',
    ...systemLibraries.map((library) => `-l${library}`),
    ...['-o', binary],
  ]);
  return binary;
}

module.exports = {
  root,
  windows,
  sdk,
  useVisualStudioLlvm,
  packageSrc,
  listFiles,
  sdkSources,
  digest,
  clang,
  compile,
  link,
  sanitizerRuntime,
};
