// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:async';
import 'dart:typed_data';

import 'package:aud_audio/aud_audio_ffi.dart';
import 'package:aud_audio_host/aud_audio_host_ffi.dart';
import 'package:material_ui/material_ui.dart';

void main() => runApp(const HostApp());

// #############################################################################
/// The example of aud_audio_host: the instruments of the device, and the one
/// that was chosen with a few keys, its surface and its state.
class HostApp extends StatefulWidget {
  /// Creates the app; [config] replaces the configuration of the engine.
  const HostApp({super.key, this.config = const AudEngineConfig()});

  /// The configuration of the engine.
  final AudEngineConfig config;

  @override
  State<HostApp> createState() => HostAppState();
}

// #############################################################################
/// The state of [HostApp]; public for the integration tests.
class HostAppState extends State<HostApp> {
  /// The engine.
  late final AudEngine engine = AudEngine(config: widget.config)..start();

  /// The installed instruments.
  List<AudPluginInfo> instruments = const [];

  /// The plugin that plays, or null.
  AudHostedPlugin? plugin;

  Uint8List? _saved;
  String _news = '';
  late final StreamSubscription<void> _installed;
  late final StreamSubscription<void> _devices;

  @override
  void initState() {
    super.initState();
    _devices = engine.notifications
        .where((n) => _mayMove.contains(n.type))
        .listen((_) => _joinDevice());
    _installed = AudPluginCatalog.instance.changes.listen((_) => _list());
    unawaited(_list());
  }

  @override
  void dispose() {
    unawaited(_installed.cancel());
    unawaited(_devices.cancel());
    unawaited(plugin?.dispose());
    engine.dispose();
    super.dispose();
  }

  // What follows a device that was opened, whether or not the format is another,
  // and another way out of it.
  static const Set<AudIoNotificationType> _mayMove = {
    AudIoNotificationType.started,
    AudIoNotificationType.routeChanged,
  };

  // The threads of the plugins run by the deadline of the device. Another
  // device has another workgroup.
  void _joinDevice() {
    final stream = engine.stream;
    if (stream is AudIoStreamFfi) {
      stream.withWorkgroup(AudAudioHostPackage.setWorkgroup);
    }
  }

  Future<void> _list() async {
    final list = await AudPluginCatalog.instance.instruments();
    if (mounted) setState(() => instruments = list);
  }

  // ...........................................................................
  /// Plays [info] instead of the plugin before it.
  Future<void> choose(AudPluginInfo info, {Uint8List? state}) async {
    final graph = engine.graph;
    final before = plugin;
    final next = AudHostedPlugin.create(graph, info, state: state);
    graph.transaction((tx) {
      if (before != null) tx.remove(before.node);
      tx.connect(next.node, graph.io);
    });
    unawaited(before?.dispose());
    next.statusChanges.listen((_) => _tell(next));
    next.stateChanges.listen((_) => _say('The sound was changed.'));
    setState(() {
      plugin = next;
      _news = info.warns ? 'macOS may ask whether the app may load it.' : '';
    });
  }

  void _tell(AudHostedPlugin of) {
    if (of == plugin) _say(of.error?.message ?? '');
  }

  void _say(String news) {
    if (mounted) setState(() => _news = news);
  }

  /// Plays the MIDI note [number] for as long as the key is held.
  void key(int number, {required bool down}) => engine.graph.sendEvent(
    plugin!.node,
    AudEvent.fromWords(
      type: AUD_EVENT_UMP,
      words: [(down ? 0x20900064 : 0x20800000) | number << 8, 0, 0, 0],
      flags: AUD_EVENT_FLAG_LIVE,
    ),
  );

  Future<void> _run(Future<void> Function() action) async {
    try {
      await action();
    } on AudPluginException catch (error) {
      _say(error.message);
    }
  }

  // ...........................................................................
  @override
  Widget build(BuildContext context) => MaterialApp(
    title: 'aud_audio_host',
    theme: ThemeData(colorSchemeSeed: Colors.indigo),
    home: Scaffold(
      appBar: AppBar(title: const Text('Instrument plugins')),
      body: Column(
        children: [
          Expanded(child: _instrumentList()),
          if (plugin case final plugin?) _player(plugin),
        ],
      ),
    ),
  );

  Widget _instrumentList() => instruments.isEmpty
      ? const Center(child: Text('No instrument plugin is installed.'))
      : ListView(
          children: [
            for (final info in instruments)
              ListTile(
                title: Text(info.name),
                subtitle: Text(
                  '${info.maker} ${info.version} (${info.format.name})',
                ),
                selected: info == plugin?.info,
                onTap: () => choose(info),
              ),
          ],
        );

  Widget _player(AudHostedPlugin plugin) {
    final ready = plugin.status == AudHostedPluginStatus.ready;
    final saved = _saved;
    return SafeArea(
      child: Padding(
        padding: const EdgeInsets.all(16),
        child: Column(
          spacing: 12,
          children: [
            Text(
              '${plugin.info.name}: ${plugin.status.name}, '
              'latency ${plugin.latencyFrames} frames',
            ),
            if (_news.isNotEmpty) Text(_news),
            Row(
              mainAxisAlignment: MainAxisAlignment.center,
              spacing: 8,
              children: [
                for (final note in [60, 62, 64, 65, 67])
                  Listener(
                    onPointerDown: (_) => key(note, down: true),
                    onPointerUp: (_) => key(note, down: false),
                    child: Container(
                      key: Key('key-$note'),
                      width: 48,
                      height: 96,
                      color: ready ? Colors.indigo : Colors.grey,
                    ),
                  ),
              ],
            ),
            FilledButton(
              onPressed: ready && plugin.hasSurface
                  ? () => _run(plugin.showSurface)
                  : null,
              child: const Text('Show the surface'),
            ),
            OutlinedButton(
              onPressed: ready
                  ? () => _run(() async => _saved = await plugin.saveState())
                  : null,
              child: const Text('Save the sound'),
            ),
            OutlinedButton(
              onPressed: ready && saved != null
                  ? () => _run(() => plugin.restoreState(saved))
                  : null,
              child: const Text('Restore the sound'),
            ),
            if (plugin.status == AudHostedPluginStatus.failed ||
                plugin.status == AudHostedPluginStatus.refused)
              FilledButton(
                onPressed: () => choose(plugin.info, state: plugin.lastState),
                child: const Text('Try again'),
              ),
          ],
        ),
      ),
    );
  }
}
