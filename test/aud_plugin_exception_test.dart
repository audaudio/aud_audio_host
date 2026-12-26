// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_host/aud_audio_host.dart';
import 'package:aud_audio_host/src/aud_audio_host_bindings_generated.dart';
import 'package:test/test.dart';

void main() {
  group('AudPluginError', () {
    test('has the codes of the native side', () {
      expect(
        {for (final error in AudPluginError.values) error: error.code},
        {
          AudPluginError.missing: AUD_HOST_ERROR_MISSING,
          AudPluginError.refused: AUD_HOST_ERROR_REFUSED,
          AudPluginError.load: AUD_HOST_ERROR_LOAD,
          AudPluginError.format: AUD_HOST_ERROR_FORMAT,
          AudPluginError.ended: AUD_HOST_ERROR_ENDED,
          AudPluginError.hangs: AUD_HOST_ERROR_HANGS,
          AudPluginError.closed: AUD_HOST_ERROR_CLOSED,
          AudPluginError.state: AUD_HOST_ERROR_STATE,
          AudPluginError.surface: AUD_HOST_ERROR_SURFACE,
          AudPluginError.param: AUD_HOST_ERROR_PARAM,
        },
      );
    });

    test('fromCode() finds each of them', () {
      for (final error in AudPluginError.values) {
        expect(AudPluginError.fromCode(error.code), error);
      }
    });
  });

  group('AudPluginException', () {
    test('toString() names the error and the message', () {
      expect(
        AudPluginException.example().toString(),
        'AudPluginException(ended): The plugin ended.',
      );
      expect(
        const AudPluginException(AudPluginError.hangs).toString(),
        'AudPluginException(hangs)',
      );
    });
  });
}
