// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

/// Hosts the instrument plugins of others as nodes of an audio graph: the
/// list of what is installed, a plugin that plays, its state, its parameters
/// and its surface. AUv3 on iPhone, iPad and Mac, audio units of version 2 on a
/// Mac, and VST3 on Windows. Imports no `dart:ffi`, so it compiles for every
/// platform; where no plugin can be hosted,
/// `AudPluginCatalog.instance.isSupported` is false.
library;

export 'src/aud_audio_host_version.dart';
export 'src/aud_hosted_plugin.dart';
export 'src/aud_hosted_plugin_status.dart';
export 'src/aud_plugin_catalog.dart';
export 'src/aud_plugin_exception.dart';
export 'src/aud_plugin_format.dart';
export 'src/aud_plugin_info.dart';
export 'src/aud_plugin_node.dart';
export 'src/aud_plugin_param.dart';
export 'src/aud_plugin_state.dart';
