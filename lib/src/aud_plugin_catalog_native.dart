// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:io';

import 'aud_plugin_catalog.dart';
import 'aud_plugin_catalog_ffi.dart';
import 'aud_plugin_catalog_stub.dart' show AudPluginCatalogNone;

/// The catalog of a platform with `dart:ffi`.
final AudPluginCatalog catalog = catalogFor(
  apple: Platform.isMacOS || Platform.isIOS,
);

/// The catalog of a platform that is an [apple] one or not.
AudPluginCatalog catalogFor({required bool apple}) =>
    apple ? AudPluginCatalogFfi() : const AudPluginCatalogNone();
