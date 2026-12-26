// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_host/src/aud_plugin_catalog_ffi.dart';
import 'package:aud_audio_host/src/aud_plugin_catalog_native.dart';
import 'package:aud_audio_host/src/aud_plugin_catalog_stub.dart'
    show AudPluginCatalogNone;
import 'package:test/test.dart';

void main() {
  group('catalogFor()', () {
    test('gives the registry on Apple platforms and nothing elsewhere', () {
      expect(catalogFor(apple: true), isA<AudPluginCatalogFfi>());
      expect(catalogFor(apple: false), isA<AudPluginCatalogNone>());
    });
  });
}
