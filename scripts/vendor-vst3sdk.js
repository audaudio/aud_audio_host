// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// Vendors the part of the VST3 SDK that hosts a plugin: the interfaces and the
// few helper classes of a host. Nothing of what a plugin is built from comes
// along. The script collects the headers of the translation units below with
// `clang -MM`, copies both with their licenses into src/third_party/vst3sdk
// and writes SOURCES.txt, which the build reads, and NOTICES.md.
//
// Without --sdk it clones the SDK at the pinned tag into
// .dart_tool/vst3sdk-<tag>, without line end conversion.
//
//   node scripts/vendor-vst3sdk.js [--sdk <folder>]

'use strict';

const { execFileSync } = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');

const { useVisualStudioLlvm } = require('./toolchain.js');

const root = path.resolve(__dirname, '..');
const dest = path.join(root, 'src', 'third_party', 'vst3sdk');

// The release and the commits of its submodules.
const tag = 'v3.8.1_build_84';
const commits = {
  pluginterfaces: '4f547e8',
  'public.sdk': '586dc5e',
};

const hosting = 'public.sdk/source/vst/hosting';
const sources = [
  'pluginterfaces/base/coreiids.cpp',
  'pluginterfaces/base/funknown.cpp',
  'public.sdk/source/common/commoniids.cpp',
  'public.sdk/source/common/commonstringconvert.cpp',
  `${hosting}/eventlist.cpp`,
  `${hosting}/hostclasses.cpp`,
  `${hosting}/pluginterfacesupport.cpp`,
  'public.sdk/source/vst/utility/stringconvert.cpp',
  'public.sdk/source/vst/vstinitiids.cpp',
];
// Headers that only the host itself includes.
const extra = [
  'pluginterfaces/base/funknownimpl.h',
  'pluginterfaces/vst/ivstmidicontrollers.h',
];

function run(command, args, cwd) {
  return execFileSync(command, args, {
    cwd,
    encoding: 'utf8',
    stdio: ['ignore', 'pipe', 'inherit'],
    maxBuffer: 64 * 1024 * 1024,
  });
}

// Clones the SDK at the tag with the submodules it needs, unless it is there.
function checkout() {
  const dir = path.join(root, '.dart_tool', `vst3sdk-${tag}`);
  const git = (args, cwd) => run('git', ['-c', 'core.autocrlf=false', ...args], cwd);
  if (!fs.existsSync(path.join(dir, 'public.sdk', 'source'))) {
    fs.mkdirSync(path.dirname(dir), { recursive: true });
    git([
      ...['clone', '--quiet', '--depth', '1', '--branch', tag],
      ...['https://github.com/steinbergmedia/vst3sdk.git', dir],
    ]);
    git(
      ['submodule', 'update', '--init', '--depth', '1', ...Object.keys(commits)],
      dir,
    );
  }
  for (const [name, commit] of Object.entries(commits)) {
    const head = git(['rev-parse', 'HEAD'], path.join(dir, name));
    if (!head.startsWith(commit)) throw new Error(`${name} is at ${head}`);
  }
  return dir;
}

// The headers of the SDK that `file` includes, relative to the SDK.
function headersOf(sdk, file) {
  const args = [
    '--target=x86_64-pc-windows-msvc',
    ...['-MM', '-MG', '-std=c++20', '-DRELEASE=1', '-I', sdk],
    path.join(sdk, file),
  ];
  return run('clang++', args, sdk)
    .replace(/\\\r?\n/g, ' ')
    .split(/\s+/)
    .slice(1)
    .filter(Boolean)
    .map((name) => path.relative(sdk, path.resolve(sdk, name)))
    .filter((name) => !name.startsWith('..') && !path.isAbsolute(name))
    .filter((name) => name.endsWith('.h') && fs.existsSync(path.join(sdk, name)))
    .map((name) => name.split(path.sep).join('/'));
}

const notices = `# Third-party notices of aud_audio_host

\`vst3sdk\` holds the part of the VST3 SDK that hosts a plugin on Windows: the
interfaces, the helper classes of a host named in \`vst3sdk/SOURCES.txt\` and the
headers they include. Source: https://github.com/steinbergmedia/vst3sdk at tag
\`${tag}\` (${Object.entries(commits)
  .map(([name, commit]) => `\`${name}\` ${commit}`)
  .join(', ')}),
unchanged, vendored by \`scripts/vendor-vst3sdk.js\`. iOS and macOS compile none
of it.

| Component | Path | Version | License |
| --- | --- | --- | --- |
| VST 3 SDK | \`vst3sdk\` | ${tag} | MIT, \`vst3sdk/LICENSE.txt\` and the \`LICENSE.txt\` of each folder |

VST is a registered trademark of Steinberg Media Technologies GmbH.
`;

function main() {
  if (process.platform === 'win32') useVisualStudioLlvm();
  const at = process.argv.indexOf('--sdk');
  const sdk = path.resolve(at < 0 ? checkout() : process.argv[at + 1]);
  const headers = [
    ...new Set([
      ...extra,
      ...[...extra, ...sources].flatMap((file) => headersOf(sdk, file)),
    ]),
  ].sort();
  const licenses = [
    'LICENSE.txt',
    'pluginterfaces/LICENSE.txt',
    'public.sdk/LICENSE.txt',
  ];
  fs.rmSync(dest, { recursive: true, force: true });
  for (const file of [...sources, ...headers, ...licenses]) {
    const target = path.join(dest, file);
    fs.mkdirSync(path.dirname(target), { recursive: true });
    fs.copyFileSync(path.join(sdk, file), target);
  }
  fs.writeFileSync(path.join(dest, 'SOURCES.txt'), `${sources.join('\n')}\n`);
  fs.writeFileSync(path.join(path.dirname(dest), 'NOTICES.md'), notices);
  console.log(`Vendored ${sources.length} sources, ${headers.length} headers`);
}

main();
