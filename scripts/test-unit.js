// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// Builds the instrument that the tests host (test/unit) and makes it known to
// a system. It stays known only while tests need it:
//
//   node scripts/test-unit.js --register      build it, tell this Mac of it
//   node scripts/test-unit.js --unregister    take it out of the registry
//   node scripts/test-unit.js --simulator=ID  build it, install it in a
//                                             booted iOS simulator
//   node scripts/test-unit.js --erase=ID      uninstall it there
//
// macOS registers no extension that lies under /private/tmp, so the build is
// kept in .dart_tool, by the hash of its sources.

'use strict';

const { createHash } = require('node:crypto');
const { execFileSync, spawnSync } = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');

const root = path.resolve(__dirname, '..');
const unit = path.join(root, 'test', 'unit');
const out = path.join(root, '.dart_tool', 'aud_test_unit');
const id = 'com.example.audTestUnit';
const lsregister =
  '/System/Library/Frameworks/CoreServices.framework/Frameworks/' +
  'LaunchServices.framework/Support/lsregister';

function run(command, args) {
  return execFileSync(command, args, { encoding: 'utf8' });
}

// The bundles of the container app and of the extension on `platform`.
function layout(platform) {
  const app = path.join(out, platform, 'AudTestUnit.app');
  const mac = platform === 'macos';
  const contents = (bundle) => (mac ? path.join(bundle, 'Contents') : bundle);
  const binaries = (bundle) =>
    mac ? path.join(bundle, 'Contents', 'MacOS') : bundle;
  const appex = path.join(contents(app), 'PlugIns', 'TestUnit.appex');
  return { app, appex, contents, binaries };
}

function appPlist(platform) {
  const minimum =
    platform === 'macos'
      ? '<key>LSMinimumSystemVersion</key><string>12.0</string>' +
        '<key>LSUIElement</key><true/>'
      : '<key>MinimumOSVersion</key><string>16.0</string>' +
        '<key>UILaunchScreen</key><dict/>' +
        '<key>CFBundleSupportedPlatforms</key>' +
        '<array><string>iPhoneSimulator</string></array>' +
        '<key>UIDeviceFamily</key>' +
        '<array><integer>1</integer><integer>2</integer></array>';
  return `<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>AudTestUnit</string>
<key>CFBundleIdentifier</key><string>${id}</string>
<key>CFBundleName</key><string>AudTestUnit</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>1.0</string>
<key>CFBundleVersion</key><string>1</string>
${minimum}
</dict></plist>
`;
}

function unitPlist(platform) {
  const minimum =
    platform === 'macos'
      ? '<key>LSMinimumSystemVersion</key>\n\t<string>12.0</string>'
      : '<key>MinimumOSVersion</key>\n\t<string>16.0</string>\n\t' +
        '<key>CFBundleSupportedPlatforms</key>\n\t' +
        '<array><string>iPhoneSimulator</string></array>';
  return fs
    .readFileSync(path.join(unit, 'Info.plist'), 'utf8')
    .replace('$(EXECUTABLE_NAME)', 'TestUnit')
    .replace('$(PRODUCT_NAME)', 'TestUnit')
    .replace('$(PRODUCT_BUNDLE_IDENTIFIER)', `${id}.unit`)
    .replace('<key>NSExtension</key>', `${minimum}\n\t<key>NSExtension</key>`);
}

// Builds the container app with the extension; an unchanged one is kept.
function build(platform) {
  const mac = platform === 'macos';
  const { app, appex, contents, binaries } = layout(platform);
  const hash = createHash('sha256');
  for (const file of [
    ...fs.readdirSync(unit).map((name) => path.join(unit, name)),
    __filename,
  ]) {
    hash.update(fs.readFileSync(file));
  }
  const stamp = path.join(out, platform, 'hash');
  const digest = hash.digest('hex');
  if (fs.existsSync(stamp) && fs.readFileSync(stamp, 'utf8') === digest) {
    return;
  }
  fs.rmSync(app, { recursive: true, force: true });
  fs.mkdirSync(binaries(app), { recursive: true });
  fs.mkdirSync(binaries(appex), { recursive: true });
  fs.writeFileSync(
    path.join(contents(app), 'Info.plist'),
    appPlist(platform),
  );
  fs.writeFileSync(
    path.join(contents(appex), 'Info.plist'),
    unitPlist(platform),
  );
  const sdk = mac ? 'macosx' : 'iphonesimulator';
  const target = mac ? 'arm64-apple-macos12.0' : 'arm64-apple-ios16.0-simulator';
  const swiftc = (args) =>
    run('xcrun', ['--sdk', sdk, 'swiftc', '-O', '-swift-version', '5', '-target', target, ...args]);
  swiftc([
    '-application-extension',
    '-parse-as-library',
    '-module-name',
    'TestUnit',
    path.join(unit, 'TestUnit.swift'),
    path.join(unit, 'TestUnitViewController.swift'),
    '-Xlinker',
    '-e',
    '-Xlinker',
    '_NSExtensionMain',
    '-o',
    path.join(binaries(appex), 'TestUnit'),
  ]);
  // The container does nothing; the system wants an app around an extension.
  const main = path.join(out, platform, 'main.swift');
  fs.writeFileSync(main, 'import Foundation\nRunLoop.main.run()\n');
  swiftc([main, '-o', path.join(binaries(app), 'AudTestUnit')]);
  for (const bundle of [appex, app]) {
    run('codesign', [
      '--force',
      '--timestamp=none',
      '--sign',
      '-',
      ...(mac
        ? ['--options', 'runtime', '--entitlements', path.join(unit, 'sandbox.entitlements')]
        : []),
      bundle,
    ]);
  }
  fs.writeFileSync(stamp, digest);
}

// Waits until the registry says what it was told; it takes the news some time
// after the call, and a removal that comes late takes back what follows it.
function settle(listed) {
  const pause = new Int32Array(new SharedArrayBuffer(4));
  for (let i = 0; i < 100; i++) {
    const { stdout } = spawnSync('pluginkit', ['-m', '-A', '-D', '-v'], {
      encoding: 'utf8',
    });
    if (stdout.includes(id) === listed) return;
    Atomics.wait(pause, 0, 0, 50);
  }
  throw new Error(`The test unit is ${listed ? 'not' : 'still'} registered`);
}

function register() {
  build('macos');
  const { app, appex } = layout('macos');
  run(lsregister, ['-f', app]);
  run('pluginkit', ['-a', appex]);
  settle(true);
}

function unregister() {
  const { app, appex } = layout('macos');
  if (!fs.existsSync(app)) return;
  // Both report an error for what is not registered.
  spawnSync('pluginkit', ['-r', appex]);
  spawnSync(lsregister, ['-u', app]);
  settle(false);
}

function main() {
  const [option, device] = (process.argv[2] ?? '').split('=');
  switch (option) {
    case '--register':
      return register();
    case '--unregister':
      return unregister();
    case '--simulator':
      build('simulator');
      run('xcrun', ['simctl', 'install', device, layout('simulator').app]);
      return;
    case '--erase':
      run('xcrun', ['simctl', 'uninstall', device, id]);
      return;
    default:
      process.stderr.write(
        'Usage: node scripts/test-unit.js --register | --unregister | ' +
          '--simulator=<id> | --erase=<id>\n',
      );
      process.exitCode = 64;
  }
}

main();
