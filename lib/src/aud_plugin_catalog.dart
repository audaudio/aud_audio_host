// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'aud_plugin_catalog_stub.dart'
    if (dart.library.ffi) 'aud_plugin_catalog_native.dart'
    as platform;
import 'aud_plugin_info.dart';

// #############################################################################
/// The instrument plugins installed on the device.
abstract interface class AudPluginCatalog {
  /// The catalog of the device.
  static AudPluginCatalog get instance => platform.catalog;

  /// Whether plugins can be hosted here: on iPhone, iPad and Mac. Elsewhere
  /// the list is empty.
  bool get isSupported;

  /// The installed instruments. None of them is opened.
  ///
  /// An iPhone and an iPad list an AUv3 only to an app with the entitlement
  /// `inter-app-audio`; the simulator does not ask for it.
  ///
  /// - [rescan] asks the system again; without it an earlier answer counts
  ///   until a plugin is installed or removed
  Future<List<AudPluginInfo>> instruments({bool rescan = false});

  /// Tells that a plugin was installed or removed.
  Stream<void> get changes;
}
