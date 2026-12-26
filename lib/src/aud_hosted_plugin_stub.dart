// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:typed_data';

import 'package:aud_audio_graph/aud_audio_graph.dart';

import 'aud_hosted_plugin.dart';
import 'aud_plugin_exception.dart';
import 'aud_plugin_info.dart';

/// Refuses: no plugin can be hosted here.
AudHostedPlugin createPlugin(
  AudGraph graph,
  AudPluginInfo info, {
  String? name,
  Uint8List? state,
  AudNode? node,
}) => throw const AudPluginException(
  AudPluginError.missing,
  'This platform hosts no plugins.',
);
