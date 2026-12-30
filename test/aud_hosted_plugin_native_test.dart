// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_graph/aud_audio_graph.dart';
import 'package:aud_audio_host/aud_audio_host.dart';
import 'package:aud_audio_host/src/aud_hosted_plugin_ffi.dart';
import 'package:aud_audio_host/src/aud_hosted_plugin_native.dart';
import 'package:test/test.dart';

import 'helpers/test_plugins.dart';

void main() {
  setUpAll(useVst3Folders);

  group('createPlugin()', () {
    late AudGraph graph;
    setUp(() => graph = AudGraph(listen: false));
    tearDown(() => graph.dispose());

    test('hosts where the platform can', () async {
      final plugin = createPlugin(
        graph,
        AudPluginInfo.example(),
        supported: true,
      );
      expect(plugin, isA<AudHostedPluginFfi>());
      await plugin.dispose();
    });

    test('refuses elsewhere', () {
      expect(
        () => createPlugin(graph, AudPluginInfo.example(), supported: false),
        throwsA(isA<AudPluginException>()),
      );
    });
  });
}
