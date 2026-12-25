// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// #############################################################################
/// The names of the node that plays a plugin: it takes MIDI at its event input
/// and gives stereo audio.
abstract final class AudPluginNode {
  /// The type id.
  static const String typeId = 'aud.host.plugin';

  /// The parameter that mutes the plugin while it plays on: 0 or 1.
  static const String bypass = 'bypass';

  /// The string setting with the number of the plugin. The numbers hold until
  /// the app ends; an old one from a document leaves the node silent.
  static const String plugin = 'plugin';
}
