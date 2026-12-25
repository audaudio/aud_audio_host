// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_host/aud_audio_host.dart';
import 'package:aud_audio_host/src/aud_audio_host_bindings_generated.dart';
import 'package:test/test.dart';

void main() {
  group('AudPluginNode', () {
    test('names the node as the native side does', () {
      expect(AudPluginNode.typeId, AUD_HOST_PLUGIN_TYPE_ID);
      expect(AudPluginNode.bypass, 'bypass');
      expect(AudPluginNode.plugin, 'plugin');
    });
  });
}
