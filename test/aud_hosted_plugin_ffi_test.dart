// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The host with a real plugin, the instrument of test/unit. It is registered
// with this Mac for as long as this file runs. All plugins of one kind share a
// process, so everything that loads it lies in this file, where one test runs
// after the other.
@TestOn('mac-os')
@Timeout(Duration(minutes: 2))
library;

import 'dart:ffi';
import 'dart:io';
import 'dart:math';
import 'dart:typed_data';

import 'package:aud_audio_core/aud_audio_core.dart';
import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';
import 'package:aud_audio_host/aud_audio_host_ffi.dart';
import 'package:aud_audio_host/src/aud_plugin_catalog_ffi.dart';
import 'package:aud_audio_io/aud_audio_io_ffi.dart';
import 'package:test/test.dart';

void main() {
  const testId = 'aumu:test:AudT';
  const surfaceButton = 'g12.p9';
  final catalog = AudPluginCatalog.instance;
  late AudPluginInfo info;

  Future<String> node(List<String> args) async {
    // Every native test runs, whatever filter the shell set.
    final result = await Process.run(
      'node',
      args,
      environment: {'AUD_TEST_FILTER': ''},
    );
    final output = '${result.stdout}\n${result.stderr}';
    if (result.exitCode != 0) fail(output);
    return output;
  }

  Future<void> register(bool on) =>
      node(['scripts/test-unit.js', on ? '--register' : '--unregister']);

  Future<AudPluginInfo?> find(String id) async =>
      (await catalog.instruments()).where((i) => i.id == id).firstOrNull;

  // The system tells of a change some time after it.
  Future<AudPluginInfo?> become(String id, {required bool listed}) async {
    for (var i = 0; i < 100; i++) {
      final found = await find(id);
      if ((found != null) == listed) return found;
      await Future<void>.delayed(const Duration(milliseconds: 100));
    }
    fail('The list did not change.');
  }

  setUpAll(() async {
    await register(true);
    info = (await become(testId, listed: true))!;
  });
  tearDownAll(() => register(false));

  // A running graph; rendered by hand unless a test starts a clock.
  AudGraphFfi createGraph() {
    final graph = AudGraphFfi(maxFrames: 256, listen: false)..start();
    addTearDown(graph.dispose);
    return graph;
  }

  AudHostedPlugin create(
    AudGraph graph, {
    AudPluginInfo? plugin,
    Uint8List? state,
    AudNode? node,
  }) {
    final hosted = AudHostedPlugin.create(
      graph,
      plugin ?? info,
      state: state,
      node: node,
    );
    if (node == null) {
      graph.transaction((t) {
        t.connect(hosted.node, graph.io);
      });
    }
    addTearDown(hosted.dispose);
    return hosted;
  }

  Float32List render(AudGraphFfi graph, int frames) =>
      AudOfflineRenderer(graph).render(frames: frames, blockFrames: 128)[0][0];

  AudEvent note(int number) => AudEvent.fromWords(
    type: AUD_EVENT_UMP,
    words: [0x20900064 | number << 8, 0, 0, 0],
  );

  void play(
    AudGraphFfi graph,
    AudHostedPlugin plugin,
    int number, {
    int frame = 0,
  }) => graph.sendEvent(
    plugin.node,
    note(number),
    at: AudTimestamp.sample(graph.samplePosition + frame),
  );

  // Lets the audio thread of a device without a sound render the graph.
  void playLive(AudGraphFfi graph) {
    final session = AudIoSessionFfi(backend: AudIoBackend.nullDevice);
    final stream = session.open(
      AudIoStreamConfig(maxFrames: graph.maxFrames),
      render: Native.addressOf(aud_graph_render),
      user: graph.pointer.cast(),
    )..start();
    addTearDown(() {
      stream.stop();
      session.dispose();
    });
  }

  Matcher throwsError(AudPluginError error) =>
      throwsA(isA<AudPluginException>().having((e) => e.error, 'error', error));

  // ...........................................................................
  group('AudPluginCatalogFfi', () {
    test('lists the installed instruments without opening one', () async {
      expect(info.format, AudPluginFormat.auv3);
      expect(info.name, 'Test Unit');
      expect(info.maker, 'audaudio');
      expect(info.version, isNotEmpty);
      expect(info.warns, isFalse);

      final all = await catalog.instruments();
      final sampler = all.singleWhere((i) => i.id == 'aumu:samp:appl');
      expect(sampler.format, AudPluginFormat.auv2);
      expect(sampler.warns, isFalse);
      // Only units of version 2 are ones that macOS warns about.
      expect(
        all.where((i) => i.warns).map((i) => i.format),
        everyElement(AudPluginFormat.auv2),
      );
      expect({for (final i in all) i.id}, hasLength(all.length));
    });

    test('gives the same ids to another catalog', () async {
      final other = await AudPluginCatalogFfi().instruments();
      expect(other, await catalog.instruments(rescan: true));
    });

    test('hears when a plugin is removed and installed', () async {
      final changes = <void>[];
      final listening = catalog.changes.listen(changes.add);
      addTearDown(listening.cancel);
      await register(false);
      await become(testId, listed: false);
      expect(changes, isNotEmpty);
      changes.clear();
      await register(true);
      expect(await become(testId, listed: true), info);
      expect(changes, isNotEmpty);
    });
  });

  // ...........................................................................
  group('AudHostedPlugin', () {
    test('plays a note at its frame, as late as the plugin says', () async {
      final graph = createGraph();
      final plugin = create(graph);
      expect(plugin.status, AudHostedPluginStatus.loading);
      expect(plugin.latencyFrames, 0);
      expect(plugin.error, isNull);
      // Silent, but there.
      expect(render(graph, 256), everyElement(0));

      final statuses = plugin.statusChanges.toList();
      await plugin.ready;
      expect(plugin.status, AudHostedPluginStatus.ready);
      expect(plugin.latencyFrames, 64);
      expect(plugin.info, info);

      play(graph, plugin, 69, frame: 37);
      final sound = render(graph, 4800);
      // The sine begins at zero, so it is heard one frame later.
      expect(sound.indexWhere((x) => x != 0), 37 + 64 + 1);
      expect(sound.reduce(max), greaterThan(0.05));
      expect(plugin.lateBlocks, 0);

      await plugin.dispose();
      expect(render(graph, 256), everyElement(0));
      expect(await statuses, [
        AudHostedPluginStatus.ready,
        AudHostedPluginStatus.closed,
      ]);
    });

    test('follows the graph to another rate', () async {
      final graph = createGraph();
      final plugin = create(graph);
      await plugin.ready;
      graph
        ..stop()
        ..prepare(sampleRate: 96000, maxFrames: 128)
        ..start();
      var peak = 0.0;
      for (var i = 0; i < 100 && peak == 0; i++) {
        await Future<void>.delayed(const Duration(milliseconds: 20));
        play(graph, plugin, 69);
        peak = render(graph, 1024).reduce(max);
      }
      expect(peak, greaterThan(0));
      expect(plugin.latencyFrames, 64);
      expect(plugin.status, AudHostedPluginStatus.ready);
    });

    test('saves and restores 3 MB of state', () async {
      final graph = createGraph();
      final plugin = create(graph);
      await plugin.ready;
      final before = await plugin.saveState();
      expect(before.length, greaterThan(3 * 1024 * 1024));
      expect(plugin.lastState, isNotNull);

      // A press of the button in the surface.
      final pressed = plugin.stateChanges.first;
      await plugin.setParam(surfaceButton, 1);
      await pressed.timeout(const Duration(seconds: 2));
      final after = await plugin.saveState();

      Uint8List presses(Uint8List bytes) {
        final body = AudPluginState.fromBytes(bytes).body;
        // The presses, eight bytes, stand before the pattern 8 * 31, 9 * 31.
        const pattern = [248, 23, 54, 85, 116, 147, 178, 209, 240];
        for (var at = 8; at < body.length - pattern.length; at++) {
          var k = 0;
          while (k < pattern.length && body[at + k] == pattern[k]) {
            k++;
          }
          if (k == pattern.length) {
            return Uint8List.sublistView(body, at - 8, at);
          }
        }
        fail('No state of the test unit.');
      }

      expect(presses(before), [0, 0, 0, 0, 0, 0, 0, 0]);
      expect(presses(after), [1, 0, 0, 0, 0, 0, 0, 0]);
      await plugin.restoreState(before);
      expect(presses(await plugin.saveState()), [0, 0, 0, 0, 0, 0, 0, 0]);

      // A new one takes the state along.
      final other = create(graph, state: after);
      await other.ready;
      expect(presses(await other.saveState()), [1, 0, 0, 0, 0, 0, 0, 0]);
    });

    test('refuses the state of another plugin and broken ones', () async {
      final graph = createGraph();
      final foreign = AudPluginState.example().toBytes();
      final broken = AudPluginState(
        format: info.format,
        id: info.id,
        version: info.version,
        body: Uint8List.fromList([1, 2, 3]),
      ).toBytes();
      expect(
        () => create(graph, state: foreign),
        throwsError(AudPluginError.state),
      );
      final plugin = create(graph);
      await plugin.ready;
      final wrong = [foreign, broken, Uint8List(0)];
      for (final state in wrong) {
        await expectLater(
          plugin.restoreState(state),
          throwsError(AudPluginError.state),
        );
      }
      final unlucky = create(graph, state: broken);
      await expectLater(unlucky.ready, throwsError(AudPluginError.state));
      // What the app handed over is still there.
      expect(unlucky.lastState, broken);
    });

    test('lists, sets and hears of 130 parameters', () async {
      final graph = createGraph();
      final plugin = create(graph);
      await plugin.ready;
      expect(await plugin.pageCount, 3);
      final pages = [for (var i = 0; i < 3; i++) await plugin.page(i)];
      expect(pages.map((p) => p.length), [64, 64, 2]);
      final all = pages.expand((p) => p).toList();
      expect({for (final p in all) p.id}, hasLength(130));
      expect(await plugin.page(3), isEmpty);
      expect(all[1].id, 'g0.p1');
      expect(all[1].name, 'Group 1 value 2');
      expect(all[1].text, '50 %');
      expect(all[1].position, 0.5);

      await plugin.setParam('g0.p5', 0.25);
      final set = (await plugin.page(0))[5];
      expect(set.position, 0.25);
      expect(set.text, '25 %');
      for (final id in ['g0.p77', 'nothing', '']) {
        await expectLater(
          plugin.setParam(id, 0),
          throwsError(AudPluginError.param),
        );
      }
      // The one that the plugin moves by itself, every second.
      final moved = await plugin.paramChanges
          .firstWhere((p) => p.id == 'g0.p0')
          .timeout(const Duration(seconds: 3));
      expect(moved.name, 'Group 1 value 1');
    });

    test('hears that the plugin swapped its parameters', () async {
      final graph = createGraph();
      final plugin = create(graph);
      await plugin.ready;
      final swapped = plugin.paramListChanges.first;
      play(graph, plugin, 4);
      render(graph, 256);
      await swapped.timeout(const Duration(seconds: 2));
      expect(await plugin.pageCount, 1);
      final page = await plugin.page(0);
      expect(page.map((p) => p.id), ['other0', 'other1', 'other2']);
      final moved = plugin.paramChanges.firstWhere((p) => p.id == 'other1');
      await plugin.setParam('other0', 0.5);
      expect((await moved.timeout(const Duration(seconds: 2))).position, 0.5);
    });

    test('answers for a plugin that does not', () async {
      final graph = createGraph();
      final plugin = create(graph);
      await plugin.ready;
      final last = plugin.lastState!;
      playLive(graph);
      // Everything but its sound stops for 12 seconds.
      graph
        ..sendEvent(plugin.node, note(69))
        ..sendEvent(
          plugin.node,
          AudEvent.fromWords(type: AUD_EVENT_UMP, words: [0x2090057F, 0, 0, 0]),
        );
      await Future<void>.delayed(const Duration(milliseconds: 100));
      final watch = Stopwatch()..start();
      final requests = [
        plugin.saveState(),
        plugin.page(0),
        plugin.setParam('g0.p5', 1),
      ];
      await Future.wait([
        for (final request in requests)
          expectLater(request, throwsError(AudPluginError.hangs)),
      ]);
      expect(watch.elapsed, lessThan(const Duration(seconds: 9)));
      // It still plays.
      expect(plugin.status, AudHostedPluginStatus.ready);
      expect(plugin.error, isNull);
      expect(plugin.lateBlocks, 0);
      // After 10 seconds in one call macOS ends it.
      await plugin.statusChanges
          .firstWhere((s) => s == AudHostedPluginStatus.failed)
          .timeout(const Duration(seconds: 3));
      expect(watch.elapsed, greaterThan(const Duration(seconds: 9)));
      expect(plugin.error!.error, AudPluginError.ended);
      expect(plugin.lastState, last);
      // The next test gets a plugin that answers.
      await Future<void>.delayed(const Duration(seconds: 2));
    });

    test('hears of a crash and starts anew with the last state', () async {
      final graph = createGraph();
      final plugin = create(graph);
      // One of the same kind that nobody renders goes along.
      final idle = create(createGraph());
      await Future.wait([plugin.ready, idle.ready]);
      final announced = plugin.stateChanges.first;
      await plugin.setParam(surfaceButton, 1);
      await announced;
      await Future<void>.delayed(const Duration(milliseconds: 1500));

      final failures = Future.wait([
        for (final p in [plugin, idle])
          p.statusChanges.firstWhere((s) => s == AudHostedPluginStatus.failed),
      ]);
      playLive(graph);
      graph.sendEvent(plugin.node, note(1));
      await failures.timeout(const Duration(seconds: 1));
      expect(plugin.error!.error, AudPluginError.ended);
      await expectLater(plugin.saveState(), throwsError(AudPluginError.ended));

      final last = plugin.lastState!;
      await plugin.dispose();
      expect(plugin.lastState, last);
      expect(plugin.error!.error, AudPluginError.ended);

      // The node stays where it is in the graph.
      final again = create(graph, state: last, node: plugin.node);
      expect(again.node, plugin.node);
      await again.ready;
      expect((await again.saveState()).length, last.length);
      graph.sendEvent(again.node, note(69));
      await Future<void>.delayed(const Duration(milliseconds: 300));
      expect(graph.stats.overloads, 0);
    });

    test('answers what waits when the plugin is disposed', () async {
      final graph = createGraph();
      final plugin = create(graph);
      final ready = expectLater(
        plugin.ready,
        throwsError(AudPluginError.closed),
      );
      await plugin.dispose();
      await ready;
      await plugin.dispose();
      expect(plugin.status, AudHostedPluginStatus.closed);
      expect(plugin.latencyFrames, 0);
      expect(plugin.lateBlocks, 0);
      expect(plugin.hasSurface, isFalse);
      expect(plugin.error, isNull);
      await expectLater(plugin.saveState(), throwsError(AudPluginError.closed));

      final other = create(graph);
      await other.ready;
      final saving = expectLater(
        other.saveState(),
        throwsError(AudPluginError.closed),
      );
      await other.dispose();
      await saving;
    });

    test('is silent and says why when it is not installed', () async {
      final graph = createGraph();
      final state = AudPluginState.example().toBytes();
      final plugin = create(
        graph,
        plugin: AudPluginInfo.example(),
        state: state,
      );
      await expectLater(plugin.ready, throwsError(AudPluginError.missing));
      expect(plugin.status, AudHostedPluginStatus.failed);
      expect(render(graph, 256), everyElement(0));
      // What the app holds is untouched.
      expect(plugin.lastState, state);
      await expectLater(
        plugin.saveState(),
        throwsError(AudPluginError.missing),
      );
    });

    test('shows its surface and hears that it is closed', () async {
      final graph = createGraph();
      final plugin = create(graph);
      expect(plugin.hasSurface, isFalse);
      await plugin.ready;
      expect(plugin.hasSurface, isTrue);
      final seen = plugin.surfaceChanges.take(2).toList();
      await plugin.showSurface();
      // It is there, so it only takes the title.
      await plugin.showSurface(title: 'Pad – Größe');
      await plugin.closeSurface();
      expect(await seen, [true, false]);
    });

    test('leaves no plugin behind when its node cannot be made', () {
      final graph = createGraph();
      final other = graph.createNode('aud.graph.oscillator');
      expect(() => create(graph, node: other), throwsArgumentError);
    });

    test('takes over the node of a document', () async {
      final graph = createGraph();
      AudAudioHostPackage.registerWith(graph.hostApi);
      // A number from an earlier run names nothing and hurts nobody.
      final node = graph.createNode(AudPluginNode.typeId);
      graph.setString(node, AudPluginNode.plugin, '12345');
      graph.transaction((t) {
        t.connect(node, graph.io);
      });
      expect(render(graph, 256), everyElement(0));
      final plugin = create(graph, node: node);
      await plugin.ready;
      play(graph, plugin, 69);
      expect(render(graph, 2400).reduce(max), greaterThan(0.01));
    });
  });

  // ...........................................................................
  // They measure times, so they run here, one after the other, and not beside
  // the tests above.
  group('scripts/test-native.js', () {
    for (final (name, args, runs) in [
      ('with both sanitizers', <String>[], 2),
      ('with real plugins', ['--unit'], 1),
    ]) {
      test('runs the native tests $name', () async {
        final output = await node(['scripts/test-native.js', ...args]);
        expect(
          RegExp(r'[1-9]\d* of \d+ native tests passed, 0 checks failed')
              .allMatches(output),
          hasLength(runs),
          reason: output,
        );
      });
    }
  });
}
