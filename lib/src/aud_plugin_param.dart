// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// #############################################################################
/// A parameter of a plugin with its value of the moment.
class AudPluginParam {
  /// Creates the parameter.
  const AudPluginParam({
    required this.id,
    this.name = '',
    this.unit = '',
    this.text = '',
    this.position = 0,
    this.steps = 0,
  });

  /// A parameter for tests and docs.
  factory AudPluginParam.example({
    String? id,
    String? name,
    String? unit,
    String? text,
    double? position,
    int? steps,
  }) => AudPluginParam(
    id: id ?? 'filter.cutoff',
    name: name ?? 'Cutoff',
    unit: unit ?? 'Hz',
    text: text ?? '1200',
    position: position ?? 0.6,
    steps: steps ?? 0,
  );

  /// The parameter from [toJson].
  factory AudPluginParam.fromJson(Map<String, Object?> json) => AudPluginParam(
    id: json['id']! as String,
    name: json['name'] as String? ?? '',
    unit: json['unit'] as String? ?? '',
    text: json['text'] as String? ?? '',
    position: (json['position'] as num? ?? 0).toDouble(),
    steps: (json['steps'] as num? ?? 0).toInt(),
  );

  // ...........................................................................
  /// The id, stable for documents.
  final String id;

  /// The name.
  final String name;

  /// The unit of [text], e.g. `Hz`; empty for none.
  final String unit;

  /// The value as the plugin words it, without the [unit].
  final String text;

  /// The place of the value between the ends of its range, 0 to 1; on a
  /// logarithmic scale if the plugin wants one.
  final double position;

  /// The number of values it takes; 0 for a continuous one.
  final int steps;

  // ...........................................................................
  /// The parameter as JSON.
  Map<String, Object?> toJson() => {
    'id': id,
    'name': name,
    'unit': unit,
    'text': text,
    'position': position,
    'steps': steps,
  };

  @override
  bool operator ==(Object other) =>
      other is AudPluginParam && other.toString() == toString();

  @override
  int get hashCode => toString().hashCode;

  @override
  String toString() => 'AudPluginParam(${toJson()})';
}
