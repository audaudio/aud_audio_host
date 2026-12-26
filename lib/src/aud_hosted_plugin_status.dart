// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// #############################################################################
/// What a hosted plugin is doing. Refused, failed and closed are final; the
/// way on is to create the plugin anew.
enum AudHostedPluginStatus {
  /// It loads. Its node is silent.
  loading,

  /// It plays.
  ready,

  /// The person refused the warning that macOS shows before it loads a plugin
  /// it does not know to be safe. Created anew, the plugin makes macOS ask
  /// again.
  refused,

  /// It did not load, its process ended, or it hangs.
  failed,

  /// The app disposed it.
  closed,
}
