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
    test('gives the list of the device where plugins can be hosted', () {
      expect(catalogFor(hosts: true), isA<AudPluginCatalogFfi>());
      expect(catalogFor(hosts: false), isA<AudPluginCatalogNone>());
    });
  });
}
