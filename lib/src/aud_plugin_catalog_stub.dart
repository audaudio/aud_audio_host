// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'aud_plugin_catalog.dart';
import 'aud_plugin_info.dart';

/// The catalog of a platform without `dart:ffi`.
AudPluginCatalog get catalog => const AudPluginCatalogNone();

// #############################################################################
/// The catalog of a platform on which no plugin can be hosted.
class AudPluginCatalogNone implements AudPluginCatalog {
  /// Creates the catalog.
  const AudPluginCatalogNone();

  @override
  bool get isSupported => false;

  @override
  Future<List<AudPluginInfo>> instruments({bool rescan = false}) async =>
      const [];

  @override
  Stream<void> get changes => const Stream.empty();
}
