// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'aud_plugin_format.dart';

// #############################################################################
/// An installed instrument plugin, as the system describes it without opening
/// it. A document keeps it as [toJson] beside the state of the plugin.
class AudPluginInfo {
  /// Creates the description.
  const AudPluginInfo({
    required this.format,
    required this.id,
    this.name = '',
    this.maker = '',
    this.version = '',
    this.warns = false,
  });

  /// A description for tests and docs.
  factory AudPluginInfo.example({
    AudPluginFormat? format,
    String? id,
    String? name,
    String? maker,
    String? version,
    bool? warns,
  }) => AudPluginInfo(
    format: format ?? AudPluginFormat.auv3,
    id: id ?? 'aumu:abcd:Exmp',
    name: name ?? 'Glass Pad',
    maker: maker ?? 'Example',
    version: version ?? '1.2.0',
    warns: warns ?? false,
  );

  /// The description from [toJson].
  factory AudPluginInfo.fromJson(Map<String, Object?> json) => AudPluginInfo(
    format: AudPluginFormat.values.byName(json['format']! as String),
    id: json['id']! as String,
    name: json['name'] as String? ?? '',
    maker: json['maker'] as String? ?? '',
    version: json['version'] as String? ?? '',
    warns: json['warns'] == true,
  );

  // ...........................................................................
  /// The format.
  final AudPluginFormat format;

  /// The id, the same on every device and after every update of the plugin:
  /// type, subtype and maker of an audio unit, e.g. `aumu:abcd:Exmp`, or the
  /// 32 hexadecimal digits of the class of a VST3.
  final String id;

  /// The name of the plugin.
  final String name;

  /// The name of its maker.
  final String maker;

  /// The version that is installed.
  final String version;

  /// Whether the plugin is not marked as safe for the sandbox: before the
  /// first of them macOS asks the person, once per app, if the app runs in
  /// the sandbox. An app may announce that. Always false for a VST3.
  final bool warns;

  // ...........................................................................
  /// The description as JSON.
  Map<String, Object?> toJson() => {
    'format': format.name,
    'id': id,
    'name': name,
    'maker': maker,
    'version': version,
    'warns': warns,
  };

  @override
  bool operator ==(Object other) =>
      other is AudPluginInfo && other.toString() == toString();

  @override
  int get hashCode => toString().hashCode;

  @override
  String toString() => 'AudPluginInfo(${toJson()})';
}
