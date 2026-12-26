// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:typed_data';

import 'package:aud_audio_host/aud_audio_host.dart';
import 'package:test/test.dart';

void main() {
  group('AudPluginState', () {
    test('goes through bytes', () {
      final state = AudPluginState.example(version: '1.2.0 β');
      final back = AudPluginState.fromBytes(state.toBytes());
      expect(back.format, state.format);
      expect(back.id, state.id);
      expect(back.version, '1.2.0 β');
      expect(back.body, state.body);
      expect('$back', 'AudPluginState(auv3, aumu:abcd:Exmp, 1.2.0 β, 3 bytes)');
    });

    test('belongsTo() asks for the format and the id, not the version', () {
      final state = AudPluginState.example();
      expect(state.belongsTo(AudPluginInfo.example(version: '9')), isTrue);
      expect(state.belongsTo(AudPluginInfo.example(id: 'x')), isFalse);
      expect(
        state.belongsTo(AudPluginInfo.example(format: AudPluginFormat.auv2)),
        isFalse,
      );
    });

    group('fromBytes() refuses', () {
      final bytes = AudPluginState.example().toBytes();
      Uint8List changed(int at, int value) =>
          Uint8List.fromList(bytes)..[at] = value;

      for (final (name, wrong, message) in [
        ('nothing', Uint8List(0), 'The bytes are no state of a plugin.'),
        (
          'other letters',
          changed(0, 0x42),
          'The bytes are no state of a plugin.',
        ),
        ('another layout', changed(4, 2), 'The layout 2 is unknown.'),
        ('another format', changed(12, 0x62), 'The format "buv3" is unknown.'),
        (
          'a cut end',
          Uint8List.sublistView(bytes, 0, bytes.length - 1),
          'The state is cut off.',
        ),
        ('a length beyond the end', changed(11, 0x7f), 'The state is cut off.'),
      ]) {
        test(name, () {
          expect(
            () => AudPluginState.fromBytes(wrong),
            throwsA(
              isA<AudPluginException>()
                  .having((e) => e.error, 'error', AudPluginError.state)
                  .having((e) => e.message, 'message', message),
            ),
          );
        });
      }
    });
  });
}
