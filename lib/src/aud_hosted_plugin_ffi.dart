// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:async';
import 'dart:convert';
import 'dart:ffi';
import 'dart:typed_data';

import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';
import 'package:ffi/ffi.dart';

import 'aud_audio_host_bindings_generated.dart' as bindings;
import 'aud_audio_host_package.dart';
import 'aud_host_bytes.dart';
import 'aud_hosted_plugin.dart';
import 'aud_hosted_plugin_status.dart';
import 'aud_plugin_exception.dart';
import 'aud_plugin_info.dart';
import 'aud_plugin_node.dart';
import 'aud_plugin_param.dart';
import 'aud_plugin_state.dart';

typedef _Request = void Function(Pointer<bindings.AudHostPlugin>, int);

// #############################################################################
/// A plugin behind the C API of the package.
class AudHostedPluginFfi implements AudHostedPlugin {
  /// Starts to load [info]; see [AudHostedPlugin.create].
  AudHostedPluginFfi(
    AudGraph graph,
    this.info, {
    String? name,
    Uint8List? state,
    AudNode? node,
  }) {
    final body = state == null ? null : _bodyOf(state);
    if (graph.nodeType(AudPluginNode.typeId) == null) {
      AudAudioHostPackage.registerWith((graph as AudGraphFfi).hostApi);
    }
    // An app that does not wait for ready hears of a failure through the
    // status.
    _ready.future.ignore();
    _listener = NativeCallable.listener(_heard)..keepIsolateAlive = false;
    _pointer = using((arena) {
      final bytes = body == null ? nullptr : _copy(arena, body);
      return bindings.aud_host_plugin_create(
        info.id.toNativeUtf8(allocator: arena).cast(),
        bytes,
        body?.length ?? 0,
        _listener.nativeFunction,
        nullptr,
      );
    });
    try {
      this.node = node ?? graph.createNode(AudPluginNode.typeId, name: name);
      graph.setString(
        this.node,
        AudPluginNode.plugin,
        '${bindings.aud_host_plugin_number(_pointer)}',
      );
    } catch (_) {
      _release();
      rethrow;
    }
  }

  late final Pointer<bindings.AudHostPlugin> _pointer;
  late final NativeCallable<bindings.AudHostListenerFunction> _listener;
  final Completer<void> _ready = Completer();
  final StreamController<AudHostedPluginStatus> _statuses =
      StreamController.broadcast();
  final StreamController<void> _states = StreamController.broadcast();
  final StreamController<AudPluginParam> _params = StreamController.broadcast();
  final StreamController<void> _paramLists = StreamController.broadcast();
  final StreamController<bool> _surfaces = StreamController.broadcast();
  final Map<int, Completer<AudHostAnswer>> _requests = {};
  int _lastToken = 0;
  bool _closed = false;

  // What stays readable after dispose.
  AudPluginException? _lastError;
  Uint8List? _finalState;

  // ...........................................................................
  @override
  final AudPluginInfo info;

  @override
  late final AudNode node;

  @override
  AudHostedPluginStatus get status => _closed
      ? AudHostedPluginStatus.closed
      : AudHostedPluginStatus.values[bindings.aud_host_plugin_status(_pointer)];

  @override
  Stream<AudHostedPluginStatus> get statusChanges => _statuses.stream;

  @override
  Future<void> get ready => _ready.future;

  @override
  AudPluginException? get error => _closed
      ? _lastError
      : takeHostBytes((out) => bindings.aud_host_plugin_error(_pointer, out))
            .exception;

  @override
  int get latencyFrames =>
      _closed ? 0 : bindings.aud_host_plugin_latency(_pointer);

  @override
  int get lateBlocks =>
      _closed ? 0 : bindings.aud_host_plugin_late_blocks(_pointer);

  // ...........................................................................
  @override
  Future<Uint8List> saveState() async =>
      _wrap((await _ask(bindings.aud_host_plugin_save)).data!);

  @override
  Future<void> restoreState(Uint8List state) async {
    final body = _bodyOf(state);
    await _ask(
      (plugin, token) => using(
        (arena) => bindings.aud_host_plugin_restore(
          plugin,
          token,
          _copy(arena, body),
          body.length,
        ),
      ),
    );
  }

  @override
  Stream<void> get stateChanges => _states.stream;

  @override
  Uint8List? get lastState {
    if (_closed) return _finalState;
    final body = takeHostBytes(
      (out) => bindings.aud_host_plugin_last_state(_pointer, out),
    ).data;
    return body == null ? null : _wrap(body);
  }

  // ...........................................................................
  @override
  Future<int> get pageCount async =>
      ((await _paramsFrom(0, 0)).total / AudHostedPlugin.pageSize).ceil();

  @override
  Future<List<AudPluginParam>> page(int index) async => (await _paramsFrom(
    index * AudHostedPlugin.pageSize,
    AudHostedPlugin.pageSize,
  )).params;

  @override
  Future<void> setParam(String id, double position) => _ask(
    (plugin, token) => using(
      (arena) => bindings.aud_host_plugin_set_param(
        plugin,
        token,
        id.toNativeUtf8(allocator: arena).cast(),
        position,
      ),
    ),
  );

  @override
  Stream<AudPluginParam> get paramChanges => _params.stream;

  @override
  Stream<void> get paramListChanges => _paramLists.stream;

  // ...........................................................................
  @override
  bool get hasSurface =>
      !_closed && bindings.aud_host_plugin_has_surface(_pointer) == 1;

  @override
  Future<void> showSurface({String? title}) => _ask(
    (plugin, token) => using(
      (arena) => bindings.aud_host_plugin_show_surface(
        plugin,
        token,
        title == null ? nullptr : title.toNativeUtf8(allocator: arena).cast(),
      ),
    ),
  );

  @override
  Future<void> closeSurface() => _ask(bindings.aud_host_plugin_close_surface);

  @override
  Stream<bool> get surfaceChanges => _surfaces.stream;

  // ...........................................................................
  @override
  Future<void> dispose() async {
    if (_closed) return;
    _lastError = error;
    _finalState = lastState;
    _release();
    const closed = AudPluginException(
      AudPluginError.closed,
      'The plugin was disposed.',
    );
    if (!_ready.isCompleted) _ready.completeError(closed);
    for (final request in _requests.values) {
      request.completeError(closed);
    }
    _requests.clear();
    _statuses.add(AudHostedPluginStatus.closed);
    await Future.wait([
      _statuses.close(),
      _states.close(),
      _params.close(),
      _paramLists.close(),
      _surfaces.close(),
    ]);
  }

  void _release() {
    _closed = true;
    // The native side calls nobody any more when this returns.
    bindings.aud_host_plugin_destroy(_pointer);
    _listener.close();
  }

  // ...........................................................................
  // Runs on the event loop, maybe after the plugin was disposed.
  void _heard(Pointer<Void> _, int event, int value) {
    if (_closed) return;
    switch (event) {
      case bindings.AUD_HOST_EVENT_STATUS:
        _statusChanged(AudHostedPluginStatus.values[value]);
      case bindings.AUD_HOST_EVENT_ANSWER:
        final answer = takeHostBytes(
          (out) => bindings.aud_host_plugin_take_answer(_pointer, value, out),
        );
        _requests.remove(value)?.complete(answer);
      case bindings.AUD_HOST_EVENT_STATE:
        _states.add(null);
      case bindings.AUD_HOST_EVENT_PARAMS:
        final changes = takeHostBytes(
          (out) => bindings.aud_host_plugin_take_changes(_pointer, out),
        );
        _paramsOf(changes).params.forEach(_params.add);
      case bindings.AUD_HOST_EVENT_PARAM_LIST:
        _paramLists.add(null);
      case bindings.AUD_HOST_EVENT_SURFACE:
        _surfaces.add(value == 1);
    }
  }

  void _statusChanged(AudHostedPluginStatus status) {
    if (!_ready.isCompleted) {
      final error = this.error;
      error == null ? _ready.complete() : _ready.completeError(error);
    }
    _statuses.add(status);
  }

  Future<AudHostAnswer> _ask(_Request request) async {
    if (_closed) {
      throw const AudPluginException(
        AudPluginError.closed,
        'The plugin was disposed.',
      );
    }
    final token = ++_lastToken;
    final completer = _requests[token] = Completer();
    request(_pointer, token);
    final answer = await completer.future;
    final exception = answer.exception;
    if (exception != null) throw exception;
    return answer;
  }

  Future<({int total, List<AudPluginParam> params})> _paramsFrom(
    int first,
    int count,
  ) async => _paramsOf(
    await _ask(
      (plugin, token) =>
          bindings.aud_host_plugin_params(plugin, token, first, count),
    ),
  );

  static ({int total, List<AudPluginParam> params}) _paramsOf(
    AudHostAnswer answer,
  ) {
    final json = jsonDecode(utf8.decode(answer.data!)) as Map<String, Object?>;
    return (
      total: json['total'] as int? ?? 0,
      params: [
        for (final param in json['params']! as List<Object?>)
          AudPluginParam.fromJson(param! as Map<String, Object?>),
      ],
    );
  }

  Uint8List _bodyOf(Uint8List bytes) {
    final state = AudPluginState.fromBytes(bytes);
    if (state.belongsTo(info)) return state.body;
    throw AudPluginException(
      AudPluginError.state,
      'The state belongs to ${state.id}, not to ${info.id}.',
    );
  }

  Uint8List _wrap(Uint8List body) => AudPluginState(
    format: info.format,
    id: info.id,
    version: info.version,
    body: body,
  ).toBytes();

  static Pointer<Uint8> _copy(Allocator allocator, Uint8List bytes) {
    final pointer = allocator<Uint8>(bytes.isEmpty ? 1 : bytes.length);
    pointer.asTypedList(bytes.length).setAll(0, bytes);
    return pointer;
  }
}
