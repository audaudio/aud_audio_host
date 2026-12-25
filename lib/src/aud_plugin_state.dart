// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:convert';
import 'dart:typed_data';

import 'aud_plugin_exception.dart';
import 'aud_plugin_format.dart';
import 'aud_plugin_info.dart';

// #############################################################################
/// The state of a plugin with the name of the plugin in front, so that the
/// bytes of one plugin never reach another. As bytes: the letters `AUDP`, the
/// version of the layout, the format, the id and the version of the plugin,
/// each text with its length, then the length and the bytes of the plugin.
/// The numbers are little endian.
class AudPluginState {
  /// Creates the state.
  const AudPluginState({
    required this.format,
    required this.id,
    required this.version,
    required this.body,
  });

  /// A state for tests and docs.
  factory AudPluginState.example({
    AudPluginFormat? format,
    String? id,
    String? version,
    Uint8List? body,
  }) => AudPluginState(
    format: format ?? AudPluginFormat.auv3,
    id: id ?? 'aumu:abcd:Exmp',
    version: version ?? '1.2.0',
    body: body ?? Uint8List.fromList([1, 2, 3]),
  );

  /// The state in [bytes]; throws an [AudPluginException] with
  /// [AudPluginError.state] for bytes that are none.
  factory AudPluginState.fromBytes(Uint8List bytes) {
    Never refuse(String why) =>
        throw AudPluginException(AudPluginError.state, why);
    var at = 0;
    Uint8List take(int length) {
      if (length > bytes.length - at) refuse('The state is cut off.');
      return Uint8List.sublistView(bytes, at, at += length);
    }

    int number() => ByteData.sublistView(take(4)).getUint32(0, Endian.little);
    String text() => utf8.decode(take(number()), allowMalformed: true);

    if (bytes.length < 4 ||
        ascii.decode(take(4), allowInvalid: true) != magic) {
      refuse('The bytes are no state of a plugin.');
    }
    final layout = number();
    if (layout != layoutVersion) refuse('The layout $layout is unknown.');
    final format = text();
    if (!AudPluginFormat.values.any((f) => f.name == format)) {
      refuse('The format "$format" is unknown.');
    }
    return AudPluginState(
      format: AudPluginFormat.values.byName(format),
      id: text(),
      version: text(),
      body: take(number()),
    );
  }

  /// The letters a state begins with.
  static const String magic = 'AUDP';

  /// The version of the layout.
  static const int layoutVersion = 1;

  // ...........................................................................
  /// The format of the plugin.
  final AudPluginFormat format;

  /// The id of the plugin.
  final String id;

  /// The version of the plugin that wrote the state. A plugin reads the
  /// states of its earlier versions, so another one is no reason to refuse.
  final String version;

  /// What the plugin wrote.
  final Uint8List body;

  // ...........................................................................
  /// Whether the plugin [info] wrote the state.
  bool belongsTo(AudPluginInfo info) => info.format == format && info.id == id;

  /// The state as bytes.
  Uint8List toBytes() {
    final out = BytesBuilder(copy: false);
    void number(int value) => out.add(
      Uint8List(4)..buffer.asByteData().setUint32(0, value, Endian.little),
    );
    void text(String value) {
      final bytes = utf8.encode(value);
      number(bytes.length);
      out.add(bytes);
    }

    out.add(ascii.encode(magic));
    number(layoutVersion);
    text(format.name);
    text(id);
    text(version);
    number(body.length);
    out.add(body);
    return out.toBytes();
  }

  @override
  String toString() =>
      'AudPluginState(${format.name}, $id, $version, ${body.length} bytes)';
}
