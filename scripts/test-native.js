// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// Builds and runs the native tests:
//
// - the core, the node, the wait and the MIDI translation with a unit that is
//   none, once with the address and the undefined behaviour sanitizer and
//   once with the thread sanitizer, which Windows does not have,
// - the host with real plugins: on a Mac those of macOS and the one of
//   test/unit, which has to be registered (scripts/test-unit.js --register),
//   on Windows those of test/vst3, which this script builds
//   (scripts/test-vst3.js).
//
// The builds run side by side, the binaries one after the other, because they
// measure times. Only the tests of the catalog on Windows, which mostly wait,
// run beside the others. The binaries are cached under .dart_tool by the hash
// of their inputs. AUD_TEST_FILTER runs the tests whose name contains it.
//
//   node scripts/test-native.js          the tests without a plugin
//   node scripts/test-native.js --unit   the ones with real plugins

'use strict';

const { spawn } = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');

const {
  root,
  windows,
  useVisualStudioLlvm,
  packageSrc,
  listFiles,
  digest,
  clang,
  compile,
  link,
  sanitizerRuntime,
} = require('./toolchain.js');
const { buildModules, hostSources, sdkFlags } = require('./test-vst3.js');

const out = path.join(root, '.dart_tool', 'aud_native_test');
const src = path.join(root, 'src');
const native = path.join(root, 'test', 'native');
const unit = path.join(native, 'unit');
const vst3 = path.join(native, 'vst3');
const coreSrc = packageSrc('aud_audio_core');
const withUnit = process.argv.includes('--unit');
const headers = [
  ...listFiles(src, '.h', '.hpp'),
  ...(windows ? listFiles(path.join(src, 'windows'), '.hpp') : []),
  ...listFiles(native, '.hpp'),
  ...(windows ? listFiles(vst3, '.hpp') : []),
  ...listFiles(coreSrc, '.h', '.hpp'),
];
const common = [
  ...['-std=c++20', '-g', '-O1', '-fno-omit-frame-pointer'],
  ...['-Wall', '-Wextra', '-Wno-unused-parameter', '-Werror'],
  ...[`-I${src}`, `-I${coreSrc}`, `-I${native}`],
  // Windows would have others for the functions of the C library.
  ...(windows ? ['-D_CRT_SECURE_NO_WARNINGS'] : []),
];

const plain = {
  sources: [...listFiles(src, '.cpp'), ...listFiles(native, '.cpp')],
  flags: [],
  frameworks: ['CoreAudio'],
};

function appleVariants() {
  if (!withUnit) {
    return {
      'asan+ubsan': { ...plain, flags: ['-fsanitize=address,undefined'] },
      tsan: { ...plain, flags: ['-fsanitize=thread'] },
    };
  }
  return {
    unit: {
      sources: [...listFiles(src, '.cpp', '.mm'), ...listFiles(unit, '.mm')],
      flags: ['-fobjc-arc', '-fsanitize=address,undefined'],
      frameworks: [
        'AppKit',
        'AudioToolbox',
        'AVFoundation',
        'CoreAudio',
        'CoreAudioKit',
        'Foundation',
      ],
    },
  };
}

// Builds a variant unless it is cached; resolves to its path.
async function buildApple(name, { sources, flags, frameworks }) {
  fs.mkdirSync(out, { recursive: true });
  const hash = digest([flags, frameworks], [...sources, ...headers]);
  const binary = path.join(out, `aud_host_test_${name}_${hash}`);
  if (fs.existsSync(binary)) return binary;
  await clang([
    ...common,
    ...flags,
    ...sources,
    ...frameworks.flatMap((f) => ['-framework', f]),
    ...['-o', binary],
  ]);
  return binary;
}

// Windows compiles the files one by one: those of the SDK are the same in
// every build.
async function buildWindows() {
  useVisualStudioLlvm();
  const portable = listFiles(src, '.cpp').filter(
    (file) => path.basename(file) !== 'aud_host_workgroup.cpp',
  );
  const sanitize = ['-fsanitize=address,undefined'];
  const flags = [...common, ...sanitize, `-I${path.join(src, 'windows')}`];
  if (!withUnit) {
    const core = path.join(src, 'windows', 'aud_host_core_win.cpp');
    const objects = await compile([...portable, core, ...plain.sources.filter(
      (file) => path.dirname(file) === native,
    )], { dir: out, flags, headers });
    return link(objects, { dir: out, name: 'aud_host_test.exe', sanitize });
  }
  const host = await hostSources();
  const [objects, modules] = await Promise.all([
    compile([...portable, ...host.sources, ...listFiles(vst3, '.cpp')], {
      dir: out,
      flags: [...flags, ...sdkFlags],
      headers: [...headers, ...host.headers],
    }),
    buildModules(),
  ]);
  process.env.AUD_TEST_VST3 = modules;
  return link(objects, {
    dir: out,
    name: 'aud_host_vst3_test.exe',
    sanitize,
    beside: [await host.helper()],
  });
}

// Runs a binary; `file` as AUD_TEST_FILE has it.
function run(name, binary, file) {
  process.stdout.write(`${name}: ${path.basename(binary)}\n`);
  const child = spawn(binary, [], {
    stdio: 'inherit',
    env: {
      ...process.env,
      ...(file ? { AUD_TEST_FILE: file } : {}),
      ...(windows ? { PATH: sanitizerRuntime() } : {}),
      UBSAN_OPTIONS: 'print_stacktrace=1:halt_on_error=1',
      ASAN_OPTIONS: 'detect_leaks=0',
      TSAN_OPTIONS: 'halt_on_error=1:second_deadlock_stack=1',
    },
  });
  return new Promise((resolve, reject) => {
    child.on('error', reject);
    child.on('exit', (code, signal) =>
      code === 0
        ? resolve()
        : reject(new Error(`${name} failed: ${code ?? signal}`)),
    );
  });
}

async function runWindows(binary) {
  const files = withUnit ? ['-catalog_test', 'catalog_test'] : [''];
  const runs = files.map((file) => run('asan+ubsan', binary, file));
  const failed = (await Promise.allSettled(runs)).find((r) => r.reason);
  if (failed) throw failed.reason;
}

async function main() {
  if (windows) return runWindows(await buildWindows());
  const built = await Promise.all(
    Object.entries(appleVariants()).map(async ([name, variant]) => [
      name,
      await buildApple(name, variant),
    ]),
  );
  for (const [name, binary] of built) await run(name, binary);
}

main().catch((error) => {
  process.stderr.write(`${error.message}\n`);
  process.exitCode = 1;
});
