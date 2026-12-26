// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:typed_data';

import 'package:aud_audio_graph/aud_audio_graph.dart';

import 'aud_hosted_plugin.dart';
import 'aud_hosted_plugin_ffi.dart';
import 'aud_hosted_plugin_stub.dart' as stub;
import 'aud_plugin_catalog.dart';
import 'aud_plugin_info.dart';

/// Creates the plugin where the platform hosts any, and refuses elsewhere.
AudHostedPlugin createPlugin(
  AudGraph graph,
  AudPluginInfo info, {
  String? name,
  Uint8List? state,
  AudNode? node,
  bool? supported,
}) => (supported ?? AudPluginCatalog.instance.isSupported)
    ? AudHostedPluginFfi(graph, info, name: name, state: state, node: node)
    : stub.createPlugin(graph, info);
