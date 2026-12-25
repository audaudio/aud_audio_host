// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_host/aud_audio_host.dart';
import 'package:test/test.dart';

void main() {
  group('AudPluginParam', () {
    test('goes through JSON', () {
      final param = AudPluginParam.example(steps: 3);
      final back = AudPluginParam.fromJson(param.toJson());
      expect(back, param);
      expect(back.hashCode, param.hashCode);
      expect(back, isNot(AudPluginParam.example()));
    });

    test('fromJson() needs the id only', () {
      expect(
        AudPluginParam.fromJson({'id': 'a'}),
        const AudPluginParam(id: 'a'),
      );
    });
  });
}
