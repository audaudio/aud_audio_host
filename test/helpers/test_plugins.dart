// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:ffi';
import 'dart:io';

import 'package:aud_audio_host/src/aud_audio_host_bindings_generated.dart';
import 'package:ffi/ffi.dart';

/// Lets the host look for VST3 modules in [folders] only, none by default, and
/// keep nothing of what it finds. Every test that may ask for the list on
/// Windows calls it first: no test may open what is installed there. Does
/// nothing on a Mac.
void useVst3Folders([List<Directory> folders = const []]) => using((arena) {
  aud_host_set_catalog_places(
    folders
        .map((folder) => folder.absolute.path)
        .join('\n')
        .toNativeUtf8(allocator: arena)
        .cast(),
    nullptr,
  );
});

// #############################################################################
/// The instrument that is made for the tests and does what they ask for, faults
/// included: the one of `test/unit` on a Mac, of `test/vst3` on Windows.
abstract final class TestUnit {
  /// Its id.
  static final String id = Platform.isWindows
      ? '41554454455354310000000000000001'
      : 'aumu:test:AudT';

  /// The id of the parameter [index] of the 130 it has at first.
  static String param(int index) =>
      Platform.isWindows ? '$index' : 'g${index ~/ 10}.p${index % 10}';

  /// The id of the parameter [index] of the three it has after a swap.
  static String other(int index) =>
      Platform.isWindows ? '$index' : 'other$index';

  /// Lets the host find it: a Mac registers it, on Windows the host gets the
  /// folder it lies in.
  static Future<void> install() async {
    if (Platform.isWindows) return useVst3Folders([await _modules()]);
    await runNode(['scripts/test-unit.js', '--register']);
  }

  /// Takes it away again.
  static Future<void> remove() async {
    if (Platform.isWindows) return useVst3Folders();
    await runNode(['scripts/test-unit.js', '--unregister']);
  }

  /// Copies its module into [folder], as an installer does.
  static Future<void> copyTo(Directory folder) async {
    final modules = await _modules();
    for (final entry in modules.listSync(recursive: true)) {
      final to = '${folder.path}${entry.path.substring(modules.path.length)}';
      if (entry is File) {
        File(to).parent.createSync(recursive: true);
        entry.copySync(to);
      }
    }
  }

  static Future<Directory> _modules() async {
    final output = await runNode(['scripts/test-vst3.js']);
    return Directory('${output.trim().split('\n').last.trim()}\\good');
  }
}

/// Runs a script of this package and returns what it prints; throws a
/// [StateError] when it fails.
Future<String> runNode(List<String> args) async {
  final result = await Process.run(
    'node',
    args,
    // Every native test runs, whatever filter the shell set.
    environment: {'AUD_TEST_FILTER': ''},
  );
  final output = '${result.stderr}\n${result.stdout}';
  if (result.exitCode != 0) throw StateError(output);
  return output;
}
