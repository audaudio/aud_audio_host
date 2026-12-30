// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:io';
import 'dart:isolate';

import 'package:code_assets/code_assets.dart';
import 'package:hooks/hooks.dart';
import 'package:logging/logging.dart';
import 'package:native_toolchain_c/native_toolchain_c.dart';

// Builds the host for iOS, macOS and Windows. On other platforms there is
// nothing to build: the package hosts no plugin there and calls no native
// function. The ABI header comes from aud_audio_core, resolved through the
// package config.
void main(List<String> args) async {
  await build(args, (input, output) async {
    if (!input.config.buildCodeAssets) return;
    final targetOS = input.config.code.targetOS;
    if (targetOS == OS.windows) return buildWindows(input, output);
    if (targetOS == OS.macOS || targetOS == OS.iOS) {
      return buildApple(input, output);
    }
  });
}

const _name = 'aud_audio_host';
const _assetName = 'src/${_name}_bindings_generated.dart';

final _logger = Logger('')
  ..level = Level.ALL
  ..onRecord.listen((record) => stdout.writeln(record.message));

// The sources mix C++ and Objective-C++, so no language flag is passed - clang
// picks it by the extension - and the C++ runtime is linked explicitly.
Future<void> buildApple(BuildInput input, BuildOutputBuilder output) async {
  final macOS = input.config.code.targetOS == OS.macOS;
  await CBuilder.library(
    name: _name,
    assetName: _assetName,
    sources: [
      'src/aud_audio_host.mm',
      'src/aud_host_catalog.mm',
      'src/aud_host_core.cpp',
      'src/aud_host_node.cpp',
      'src/aud_host_params.mm',
      'src/aud_host_plugin.mm',
      'src/aud_host_surface.mm',
      'src/aud_host_workgroup.cpp',
    ],
    includes: ['src', await packageSrcDirectory('aud_audio_core')],
    language: Language.c,
    std: 'c++20',
    flags: ['-fvisibility=hidden', '-fvisibility-inlines-hidden', '-fobjc-arc'],
    libraries: ['c++'],
    frameworks: [
      'AudioToolbox',
      'AVFoundation',
      'CoreAudioKit',
      'Foundation',
      if (macOS) ...['AppKit', 'CoreAudio'] else 'UIKit',
    ],
  ).run(input: input, output: output, logger: _logger);
}

// The host of VST3 plugins, and beside it the helper program that opens a
// module to see what is in it. The SDK is vendored, see
// src/third_party/NOTICES.md.
Future<void> buildWindows(BuildInput input, BuildOutputBuilder output) async {
  const sdk = 'src/third_party/vst3sdk';
  final list = input.packageRoot.resolve('$sdk/SOURCES.txt');
  output.dependencies.add(list);
  final sdkSources = [
    for (final line in File.fromUri(list).readAsLinesSync())
      if (line.isNotEmpty) '$sdk/$line',
  ];
  final includes = [
    ...['src', 'src/windows', sdk],
    await packageSrcDirectory('aud_audio_core'),
  ];
  const flags = ['/EHsc', '/utf-8'];
  const defines = {
    'RELEASE': '1',
    'UNICODE': null,
    '_UNICODE': null,
    'NOMINMAX': null,
    '_SILENCE_ALL_CXX17_DEPRECATION_WARNINGS': null,
  };
  const shared = [
    'src/windows/aud_host_module.cpp',
    'src/windows/aud_host_scan.cpp',
    'src/windows/aud_host_text.cpp',
  ];
  await CBuilder.library(
    name: _name,
    assetName: _assetName,
    sources: [
      'src/aud_host_core.cpp',
      'src/aud_host_node.cpp',
      'src/windows/aud_audio_host_win.cpp',
      'src/windows/aud_host_catalog_win.cpp',
      'src/windows/aud_host_core_win.cpp',
      'src/windows/aud_host_module_reader.cpp',
      'src/windows/aud_host_ui_thread.cpp',
      'src/windows/aud_host_vst3_plugin.cpp',
      'src/windows/aud_host_vst3_plugin_params.cpp',
      'src/windows/aud_host_vst3_state.cpp',
      'src/windows/aud_host_vst3_unit.cpp',
      'src/windows/aud_host_vst3_window.cpp',
      ...shared,
      ...sdkSources,
    ],
    includes: includes,
    language: Language.cpp,
    std: 'c++20',
    flags: flags,
    defines: defines,
    libraries: ['advapi32', 'avrt', 'gdi32', 'ole32', 'shell32', 'user32'],
  ).run(input: input, output: output, logger: _logger);

  const helper = 'aud_host_scan';
  await CBuilder.executable(
    name: helper,
    sources: [
      'src/windows/helper/aud_host_scan_main.cpp',
      ...shared,
      ...sdkSources,
    ],
    includes: includes,
    language: Language.cpp,
    std: 'c++20',
    flags: flags,
    defines: defines,
    libraries: ['advapi32', 'ole32', 'shell32', 'user32'],
  ).run(input: input, output: output, logger: _logger);
  // A program goes to the app the same way as a library: as a file beside it.
  output.assets.code.add(
    CodeAsset(
      package: input.packageName,
      name: 'src/windows/helper/$helper',
      linkMode: DynamicLoadingBundled(),
      file: input.outputDirectory.resolve('$helper.exe'),
    ),
  );
}

/// The `src` directory of [package], resolved through the package config.
Future<String> packageSrcDirectory(String package) async {
  final lib = await Isolate.resolvePackageUri(Uri.parse('package:$package/'));
  if (lib == null) throw StateError('Package $package is not resolvable');
  return lib.resolve('../src/').toFilePath();
}
