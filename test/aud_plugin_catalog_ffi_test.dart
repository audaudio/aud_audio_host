// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:io';

import 'package:aud_audio_host/src/aud_plugin_catalog_ffi.dart';
import 'package:test/test.dart';

import 'helpers/test_plugins.dart';

void main() {
  setUpAll(useVst3Folders);

  // With a plugin that comes and goes: aud_hosted_plugin_ffi_test.dart.
  group('AudPluginCatalogFfi', () {
    test('lists the instruments of the system', () async {
      final catalog = AudPluginCatalogFfi();
      expect(catalog.isSupported, isTrue);
      final list = await catalog.instruments();
      expect(
        list.map((i) => i.id),
        // Windows brings none along, and the tests see no other.
        Platform.isWindows
            ? isEmpty
            : containsAll(['aumu:dls :appl', 'aumu:samp:appl']),
      );
    });
  });
}
