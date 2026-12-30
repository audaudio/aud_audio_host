// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// Builds the VST3 modules of test/vst3 for the tests on Windows and prints the
// folder they lie in. Below it is a folder `good` with a module that works, as
// a bundle, and a folder `broken` with files that do not: one crashes, one
// hangs, one is text. Nothing is installed: a test names the folder to the
// host.
//
//   node scripts/test-vst3.js

'use strict';

const fs = require('node:fs');
const path = require('node:path');

const {
  root,
  sdk,
  windows,
  useVisualStudioLlvm,
  packageSrc,
  listFiles,
  sdkSources,
  digest,
  compile,
  link,
} = require('./toolchain.js');

const out = path.join(root, '.dart_tool', 'aud_vst3_test');
const src = path.join(root, 'src');
const host = path.join(src, 'windows');
const plugins = path.join(root, 'test', 'vst3');

// The headers of the SDK as those of the system: their warnings are not ours.
const sdkFlags = [
  ...['-isystem', sdk, '-DRELEASE=1', '-DUNICODE', '-D_UNICODE'],
  // The SDK uses std::codecvt, and its interfaces have no virtual destructor.
  '-D_SILENCE_ALL_CXX17_DEPRECATION_WARNINGS',
  '-Wno-non-virtual-dtor',
];

const flags = [
  ...['-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror'],
  ...['-Wno-unused-parameter', '-D_CRT_SECURE_NO_WARNINGS'],
  ...[`-I${src}`, `-I${host}`, `-I${packageSrc('aud_audio_core')}`],
  ...sdkFlags,
];

const headers = [
  ...listFiles(src, '.h', '.hpp'),
  ...listFiles(host, '.hpp'),
  path.join(sdk, 'SOURCES.txt'),
];

// The interfaces a module needs of the SDK.
function interfaceSources() {
  return sdkSources().filter(
    (file) =>
      file.includes('pluginterfaces') || /iids\.cpp$/.test(path.basename(file)),
  );
}

// The host for Windows: its sources with those of the SDK, its headers, and
// the helper, which has to lie next to it.
async function hostSources() {
  return {
    sources: [...listFiles(host, '.cpp'), ...sdkSources()].filter(
      (file) => !file.endsWith('aud_host_workgroup.cpp'),
    ),
    headers,
    helper: async () => {
      const own = ['module', 'scan', 'text'].map((n) => `aud_host_${n}.cpp`);
      const objects = await compile(
        [
          path.join(host, 'helper', 'aud_host_scan_main.cpp'),
          ...own.map((name) => path.join(host, name)),
          ...interfaceSources(),
        ],
        { dir: out, flags, headers },
      );
      return link(objects, { dir: out, name: 'aud_host_scan.exe' });
    },
  };
}

// Builds the modules unless they are there; resolves to their folder.
async function buildModules() {
  useVisualStudioLlvm();
  const sources = [
    path.join(plugins, 'aud_test_plugin.cpp'),
    path.join(plugins, 'aud_test_broken.cpp'),
  ];
  const all = digest(flags, [...sources, ...headers]);
  const folder = path.join(out, `modules_${all}`);
  if (fs.existsSync(folder)) return folder;
  const library = async (files, name, extra = []) => {
    const objects = await compile(files, {
      dir: out,
      flags: [...flags, ...extra],
      headers,
    });
    return link(objects, { dir: out, name, flags: ['-shared'] });
  };
  const [unit, crash, hang] = await Promise.all([
    library([sources[0], ...interfaceSources()], 'unit.dll'),
    library([sources[1]], 'crash.dll', ['-DAUD_TEST_CRASH']),
    library([sources[1]], 'hang.dll'),
  ]);
  const part = `${folder}.${process.pid}`;
  const place = (file, ...to) => {
    const target = path.join(part, ...to);
    fs.mkdirSync(path.dirname(target), { recursive: true });
    fs.copyFileSync(file, target);
  };
  const name = 'Test Unit.vst3';
  place(unit, 'good', 'audaudio', name, 'Contents', 'x86_64-win', name);
  place(crash, 'broken', 'Crash.vst3');
  place(hang, 'broken', 'Hang.vst3');
  fs.writeFileSync(path.join(part, 'broken', 'Text.vst3'), 'No library.\n');
  fs.renameSync(part, folder);
  return folder;
}

module.exports = { sdkFlags, hostSources, buildModules };

if (require.main === module) {
  if (!windows) throw new Error('VST3 plugins are hosted on Windows only');
  buildModules()
    .then((folder) => console.log(folder))
    .catch((error) => {
      console.error(error.message);
      process.exitCode = 1;
    });
}
