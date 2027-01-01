// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:async';
import 'dart:convert';
import 'dart:ffi';

import 'aud_audio_host_bindings_generated.dart' as bindings;
import 'aud_host_bytes.dart';
import 'aud_plugin_catalog.dart';
import 'aud_plugin_info.dart';

// #############################################################################
/// The catalog over the registry of iOS and macOS, and over the folders of VST3
/// on Windows. The native side has one listener, so all instances share it and
/// what it keeps up to date.
class AudPluginCatalogFfi implements AudPluginCatalog {
  static List<AudPluginInfo>? _known;
  static final StreamController<void> _changes = StreamController.broadcast(
    onListen: _watch,
  );
  static NativeCallable<bindings.AudHostListenerFunction>? _listener;
  static Completer<void>? _complete;

  @override
  bool get isSupported => true;

  @override
  Future<List<AudPluginInfo>> instruments({bool rescan = false}) async {
    _watch();
    if (rescan) {
      _known = null;
      bindings.aud_host_catalog_scan();
    }
    // Asked again after every wait: another scan may have begun.
    while (_known == null && bindings.aud_host_catalog_ready() == 0) {
      // Windows only, as below, and run by the tests there.
      await _becomeComplete(); // coverage:ignore-line
    }
    return _known ??= _read();
  }

  @override
  Stream<void> get changes => _changes.stream;

  // ...........................................................................
  // Listens for as long as the app runs; the listener keeps no isolate alive.
  static void _watch() {
    if (_listener != null) return;
    final listener = NativeCallable<bindings.AudHostListenerFunction>.listener(
      _changed,
    )..keepIsolateAlive = false;
    _listener = listener;
    bindings.aud_host_catalog_listen(listener.nativeFunction, nullptr);
  }

  static void _changed(Pointer<Void> _, int event, int _) {
    _known = null;
    if (event == bindings.AUD_HOST_EVENT_CATALOG) return _changes.add(null);
    // A list may be incomplete on Windows only; Apple's systems keep one.
    // coverage:ignore-start
    _listener!.keepIsolateAlive = false;
    _complete?.complete();
    _complete = null;
  }

  // Whoever waits for the list keeps the isolate alive.
  static Future<void> _becomeComplete() {
    _listener!.keepIsolateAlive = true;
    return (_complete ??= Completer()).future;
  }
  // coverage:ignore-end

  static List<AudPluginInfo> _read() => [
    for (final entry in jsonDecode(
      utf8.decode(takeHostBytes(bindings.aud_host_catalog).data!),
    ) as List<Object?>)
      AudPluginInfo.fromJson(entry! as Map<String, Object?>),
  ];
}
