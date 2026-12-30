// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:ffi';

import 'package:aud_audio_host/aud_audio_host.dart';
import 'package:aud_audio_host/src/aud_audio_host_bindings_generated.dart';
import 'package:aud_audio_host/src/aud_host_bytes.dart';
import 'package:test/test.dart';

import 'helpers/test_plugins.dart';

void main() {
  setUpAll(useVst3Folders);

  group('takeHostBytes()', () {
    test('copies what the native side answers', () {
      final answer = takeHostBytes(aud_host_catalog);
      expect(answer.code, AUD_HOST_OK);
      expect(String.fromCharCode(answer.data!.first), '[');
      expect(answer.message, '');
      expect(answer.exception, isNull);
    });

    test('gives null for no bytes', () {
      expect(takeHostBytes((out) => out.ref.code = 0).data, isNull);
    });
  });

  group('AudHostAnswer.exception', () {
    test('names the error and the message', () {
      final exception = (
        code: AUD_HOST_ERROR_HANGS,
        data: null,
        message: 'It hangs.',
      ).exception!;
      expect(exception.error, AudPluginError.hangs);
      expect(exception.message, 'It hangs.');
    });
  });
}
