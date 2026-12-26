// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_host/aud_audio_host.dart';
import 'package:test/test.dart';

void main() {
  group('AudPluginFormat', () {
    test('names the formats as documents keep them', () {
      expect(AudPluginFormat.values.map((f) => f.name), [
        'auv2',
        'auv3',
        'vst3',
      ]);
    });
  });
}
