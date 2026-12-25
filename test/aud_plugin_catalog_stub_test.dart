// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_host/src/aud_plugin_catalog_stub.dart';
import 'package:test/test.dart';

void main() {
  group('AudPluginCatalogNone', () {
    test('lists nothing', () async {
      expect(catalog, isA<AudPluginCatalogNone>());
      expect(catalog.isSupported, isFalse);
      expect(await catalog.instruments(rescan: true), isEmpty);
      expect(await catalog.changes.isEmpty, isTrue);
    });
  });
}
