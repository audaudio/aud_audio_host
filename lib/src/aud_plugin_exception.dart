// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// #############################################################################
/// Why a plugin does not do what it was asked for.
enum AudPluginError {
  /// The plugin is not installed on this device, or no plugin can be hosted
  /// here.
  missing(1),

  /// The person refused the warning of macOS.
  refused(2),

  /// The plugin did not load.
  load(3),

  /// The plugin gives neither stereo nor mono at the sample rate of the graph.
  format(4),

  /// The process of the plugin ended.
  ended(5),

  /// The plugin does not come back from a call. Thrown for a request while the
  /// plugin is still ready, only that request took too long.
  hangs(6),

  /// The plugin is not ready, or it was disposed.
  closed(7),

  /// The state belongs to another plugin, or it cannot be read.
  state(8),

  /// The plugin has no surface, or there is no window to show it in.
  surface(9),

  /// The plugin has no such parameter.
  param(10);

  const AudPluginError(this.code);

  /// The error with [code].
  factory AudPluginError.fromCode(int code) =>
      values.firstWhere((error) => error.code == code);

  /// The code of the native side.
  final int code;
}

// #############################################################################
/// Thrown when a plugin does not do what it was asked for.
class AudPluginException implements Exception {
  /// Creates the exception.
  ///
  /// - [error] what went wrong
  /// - [message] the words of the system or of the package
  const AudPluginException(this.error, [this.message = '']);

  /// An exception for tests and docs.
  factory AudPluginException.example({
    AudPluginError? error,
    String? message,
  }) => AudPluginException(
    error ?? AudPluginError.ended,
    message ?? 'The plugin ended.',
  );

  // ...........................................................................
  /// What went wrong.
  final AudPluginError error;

  /// The words of the system or of the package; may be empty.
  final String message;

  @override
  String toString() =>
      'AudPluginException(${error.name})${message.isEmpty ? '' : ': $message'}';
}
