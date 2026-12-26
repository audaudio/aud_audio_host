// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:ffi';

import 'package:aud_audio_host/src/aud_audio_host_bindings_generated.dart';
import 'package:test/test.dart';

void main() {
  group('AudAudioHostBindings', () {
    test('AudHostBytes has the layout of the header', () {
      expect(sizeOf<AudHostBytes>(), 32);
    });

    test('the symbols are in the library', () {
      expect(
        Native.addressOf<NativeFunction<Void Function(Pointer<Void>)>>(
          aud_host_set_workgroup,
        ),
        isNot(nullptr),
      );
    });
  });
}
