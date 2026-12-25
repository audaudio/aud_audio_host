// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:ffi';

import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';
import 'package:aud_audio_host/aud_audio_host_ffi.dart';
import 'package:test/test.dart';

void main() {
  group('AudAudioHostPackage', () {
    test('registers the node with an engine, once', () {
      final graph = AudGraphFfi(listen: false);
      addTearDown(graph.dispose);
      expect(AudAudioHostPackage.name, 'aud_audio_host');
      expect(AudAudioHostPackage.register, isNot(nullptr));
      expect(graph.nodeType(AudPluginNode.typeId), isNull);

      AudAudioHostPackage.registerWith(graph.hostApi);
      final type = graph.nodeType(AudPluginNode.typeId)!;
      expect(type.paramIndex(AudPluginNode.bypass), 0);
      expect(type.stringKey(AudPluginNode.plugin)!.key, 0);

      expect(
        () => AudAudioHostPackage.registerWith(graph.hostApi),
        throwsA(
          isA<StateError>().having(
            (e) => e.message,
            'message',
            contains('DUPLICATE_TYPE'),
          ),
        ),
      );
    });

    test('setWorkgroup() goes back to the one of the system', () {
      AudAudioHostPackage.setWorkgroup(nullptr);
    });
  });
}
