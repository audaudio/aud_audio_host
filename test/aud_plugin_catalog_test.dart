// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:io';

import 'package:aud_audio_host/aud_audio_host.dart';
import 'package:test/test.dart';

void main() {
  group('AudPluginCatalog', () {
    test('instance knows whether plugins can be hosted', () {
      expect(
        AudPluginCatalog.instance.isSupported,
        Platform.isMacOS || Platform.isIOS || Platform.isWindows,
      );
      expect(AudPluginCatalog.instance, same(AudPluginCatalog.instance));
    });
  });
}
