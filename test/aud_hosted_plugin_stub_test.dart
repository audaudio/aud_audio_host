// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_graph/aud_audio_graph.dart';
import 'package:aud_audio_host/aud_audio_host.dart';
import 'package:aud_audio_host/src/aud_hosted_plugin_stub.dart';
import 'package:test/test.dart';

void main() {
  test('createPlugin() refuses where no plugin can be hosted', () {
    final graph = AudGraph(listen: false);
    addTearDown(graph.dispose);
    expect(
      () => createPlugin(graph, AudPluginInfo.example()),
      throwsA(
        isA<AudPluginException>()
            .having((e) => e.error, 'error', AudPluginError.missing)
            .having(
              (e) => e.message,
              'message',
              'This platform hosts no plugins.',
            ),
      ),
    );
  });
}
