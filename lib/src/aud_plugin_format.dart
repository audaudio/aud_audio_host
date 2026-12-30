// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// #############################################################################
/// The formats of plugins.
enum AudPluginFormat {
  /// An audio unit of version 2; on a Mac only. All of them share one
  /// process, so one that crashes takes the others along.
  auv2,

  /// An audio unit of version 3, an extension of an app. Each kind has a
  /// process of its own.
  auv3,

  /// A VST3; on Windows only. It runs in the process of the app, so one that
  /// crashes ends the app.
  vst3,
}
