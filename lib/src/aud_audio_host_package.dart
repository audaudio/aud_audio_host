// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:ffi';

import 'package:aud_audio_core/aud_audio_core.dart';
import 'package:aud_audio_core/aud_audio_core_bindings.dart' as core;

import 'aud_audio_host_bindings_generated.dart' as bindings;

// #############################################################################
/// The native side of the package. An `AudHostedPlugin` registers the node by
/// itself; an app that loads a document with such a node does it before.
///
/// Only on iOS, macOS and Windows: other platforms have no native library of
/// this package.
abstract final class AudAudioHostPackage {
  /// The name of the package, e.g. for an engine's package list.
  static const String name = 'aud_audio_host';

  /// The register function of the package,
  /// `aud_audio_host_register(const AudHostApi*)`, which an engine calls with
  /// its host api.
  static core.AudRegisterFunction get register =>
      Native.addressOf<NativeFunction<core.AudRegisterFunctionFunction>>(
        bindings.aud_audio_host_register,
      );

  /// Registers the node with the engine behind [host], e.g.
  /// `AudGraphFfi.hostApi`; throws a [StateError] when the engine refuses it.
  static void registerWith(Pointer<core.AudHostApi> host) {
    final result = bindings.aud_audio_host_register(host);
    if (result != AUD_OK) {
      throw StateError('$name: ${AudAbi.resultName(result)}');
    }
  }

  /// Names the workgroup of the audio device that plays, an `os_workgroup_t`.
  /// The threads of the plugins join it, so that the system runs them by the
  /// deadline of the device; without it a block with several plugins takes up
  /// to twice as long.
  ///
  /// On a Mac the workgroup of the default output is joined without a call.
  /// An app that plays on another device names that one's, on iPhone and iPad
  /// the one of its output unit (`kAudioOutputUnitProperty_OSWorkgroup`);
  /// [nullptr] goes back. Every device has its own: name it again whenever the
  /// app plays on another one, also when the format stays.
  ///
  /// Windows has no workgroups, and nothing happens there.
  static void setWorkgroup(Pointer<Void> workgroup) =>
      bindings.aud_host_set_workgroup(workgroup);
}
