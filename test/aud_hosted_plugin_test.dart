// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_graph/aud_audio_graph.dart';
import 'package:aud_audio_host/aud_audio_host.dart';
import 'package:test/test.dart';

import 'helpers/test_plugins.dart';

void main() {
  setUpAll(useVst3Folders);

  // What a plugin does once it is there: aud_hosted_plugin_ffi_test.dart.
  group('AudHostedPlugin.create()', () {
    test('gives a node with the name at once', () async {
      final graph = AudGraph(listen: false);
      addTearDown(graph.dispose);
      final plugin = AudHostedPlugin.create(
        graph,
        AudPluginInfo.example(),
        name: 'pad',
      );
      expect(plugin.node.name, 'pad');
      expect(plugin.node.typeId, AudPluginNode.typeId);
      await expectLater(plugin.ready, throwsA(isA<AudPluginException>()));
      await plugin.dispose();
    });

    test('refuses a foreign state before it loads anything', () {
      final graph = AudGraph(listen: false);
      addTearDown(graph.dispose);
      expect(
        () => AudHostedPlugin.create(
          graph,
          AudPluginInfo.example(id: 'aumu:efgh:Exmp'),
          state: AudPluginState.example().toBytes(),
        ),
        throwsA(
          isA<AudPluginException>().having(
            (e) => e.message,
            'message',
            'The state belongs to aumu:abcd:Exmp, not to aumu:efgh:Exmp.',
          ),
        ),
      );
      expect(graph.nodes, isEmpty);
    });
  });
}
