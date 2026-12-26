// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_host/aud_audio_host.dart';
import 'package:test/test.dart';

void main() {
  group('AudPluginInfo', () {
    test('goes through JSON', () {
      final info = AudPluginInfo.example(
        format: AudPluginFormat.auv2,
        warns: true,
      );
      final back = AudPluginInfo.fromJson(info.toJson());
      expect(back, info);
      expect(back.hashCode, info.hashCode);
      expect(back.format, AudPluginFormat.auv2);
      expect(back.warns, isTrue);
      expect(back, isNot(AudPluginInfo.example()));
    });

    test('fromJson() needs the format and the id only', () {
      final info = AudPluginInfo.fromJson({'format': 'auv3', 'id': 'a:b:c'});
      expect(
        info,
        const AudPluginInfo(format: AudPluginFormat.auv3, id: 'a:b:c'),
      );
    });
  });
}
