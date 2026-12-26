// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// Builds and runs the native tests:
//
// - the core, the node, the wait and the MIDI translation with a unit that is
//   none, once with the address and the undefined behaviour sanitizer and
//   once with the thread sanitizer,
// - the host with real plugins, those of macOS and the one of test/unit, which
//   has to be registered (scripts/test-unit.js --register).
//
// The builds run side by side, the binaries one after the other, because they
// measure times. The binaries are cached under .dart_tool by the hash of
// their inputs. AUD_TEST_FILTER runs the tests whose name contains it.
//
//   node scripts/test-native.js          the tests without a plugin
//   node scripts/test-native.js --unit   the ones with real plugins

'use strict';

const { createHash } = require('node:crypto');
const { spawn, spawnSync } = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');
const { fileURLToPath, pathToFileURL } = require('node:url');

const root = path.resolve(__dirname, '..');
const out = path.join(root, '.dart_tool', 'aud_native_test');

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

const src = path.join(root, 'src');
const native = path.join(root, 'test', 'native');
const unit = path.join(native, 'unit');
const coreSrc = packageSrc('aud_audio_core');
const headers = [
  ...listFiles(src, '.h', '.hpp'),
  ...listFiles(native, '.hpp'),
  ...listFiles(coreSrc, '.h', '.hpp'),
];

const plain = {
  sources: [...listFiles(src, '.cpp'), ...listFiles(native, '.cpp')],
  flags: [],
  frameworks: ['CoreAudio'],
};
const variants = process.argv.includes('--unit')
  ? {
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
    }
  : {
      'asan+ubsan': { ...plain, flags: ['-fsanitize=address,undefined'] },
      tsan: { ...plain, flags: ['-fsanitize=thread'] },
    };

// Builds a variant unless it is cached; resolves to its path.
function build(name, { sources, flags, frameworks }) {
  const hash = createHash('sha256').update(JSON.stringify([flags, frameworks]));
  for (const file of [...sources, ...headers]) {
    hash.update(file).update(fs.readFileSync(file));
  }
  fs.mkdirSync(out, { recursive: true });
  const digest = hash.digest('hex').slice(0, 16);
  const binary = path.join(out, `aud_host_test_${name}_${digest}`);
  if (fs.existsSync(binary)) return Promise.resolve(binary);
  const args = [
    ...['-std=c++20', '-g', '-O1', '-fno-omit-frame-pointer'],
    ...['-Wall', '-Wextra', '-Wno-unused-parameter', '-Werror'],
    ...[`-I${src}`, `-I${coreSrc}`, `-I${native}`],
    ...flags,
    ...sources,
    ...frameworks.flatMap((f) => ['-framework', f]),
    ...['-o', binary],
  ];
  return new Promise((resolve, reject) => {
    const child = spawn('clang++', args, { stdio: 'inherit' });
    child.on('error', reject);
    child.on('exit', (code) =>
      code === 0
        ? resolve(binary)
        : reject(new Error(`The build ${name} failed`)),
    );
  });
}

async function main() {
  const built = await Promise.all(
    Object.entries(variants).map(async ([name, variant]) => [
      name,
      await build(name, variant),
    ]),
  );
  for (const [name, binary] of built) {
    process.stdout.write(`${name}: ${path.basename(binary)}\n`);
    const result = spawnSync(binary, [], {
      stdio: 'inherit',
      env: {
        ...process.env,
        UBSAN_OPTIONS: 'print_stacktrace=1:halt_on_error=1',
        ASAN_OPTIONS: 'detect_leaks=0',
        TSAN_OPTIONS: 'halt_on_error=1:second_deadlock_stack=1',
      },
    });
    if (result.status !== 0) {
      throw new Error(`${name} failed: ${result.status ?? result.signal}`);
    }
  }
}

main().catch((error) => {
  process.stderr.write(`${error.message}\n`);
  process.exitCode = 1;
});
