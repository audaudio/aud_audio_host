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

// Builds the host for iOS and macOS. On other platforms there is nothing to
// build: the package hosts no plugin there and calls no native function. The
// sources mix C++ and Objective-C++, so no language flag is passed - clang
// picks it by the extension - and the C++ runtime is linked explicitly. The
// ABI header comes from aud_audio_core, resolved through the package config.
void main(List<String> args) async {
  await build(args, (input, output) async {
    if (!input.config.buildCodeAssets) return;
    final packageName = input.packageName;
    final targetOS = input.config.code.targetOS;
    final macOS = targetOS == OS.macOS;
    if (!macOS && targetOS != OS.iOS) return;
    final cbuilder = CBuilder.library(
      name: packageName,
      assetName: 'src/${packageName}_bindings_generated.dart',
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
      flags: [
        '-fvisibility=hidden',
        '-fvisibility-inlines-hidden',
        '-fobjc-arc',
      ],
      libraries: ['c++'],
      frameworks: [
        'AudioToolbox',
        'AVFoundation',
        'CoreAudioKit',
        'Foundation',
        if (macOS) ...['AppKit', 'CoreAudio'] else 'UIKit',
      ],
    );
    await cbuilder.run(
      input: input,
      output: output,
      logger: Logger('')
        ..level = Level.ALL
        ..onRecord.listen((record) => stdout.writeln(record.message)),
    );
  });
}

/// The `src` directory of [package], resolved through the package config.
Future<String> packageSrcDirectory(String package) async {
  final lib = await Isolate.resolvePackageUri(Uri.parse('package:$package/'));
  if (lib == null) throw StateError('Package $package is not resolvable');
  return lib.resolve('../src/').toFilePath();
}
