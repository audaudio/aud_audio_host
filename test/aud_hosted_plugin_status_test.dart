// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_host/aud_audio_host.dart';
import 'package:aud_audio_host/src/aud_audio_host_bindings_generated.dart';
import 'package:test/test.dart';

void main() {
  group('AudHostedPluginStatus', () {
    test('has the order of the native side', () {
      expect(AudHostedPluginStatus.values.map((s) => s.index), [
        AUD_HOST_STATUS_LOADING,
        AUD_HOST_STATUS_READY,
        AUD_HOST_STATUS_REFUSED,
        AUD_HOST_STATUS_FAILED,
        AUD_HOST_STATUS_CLOSED,
      ]);
      expect(AudHostedPluginStatus.values.map((s) => s.name), [
        'loading',
        'ready',
        'refused',
        'failed',
        'closed',
      ]);
    });
  });
}
