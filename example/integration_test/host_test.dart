// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// What only an app proves: plugins beside a sampler on the audio device, and
// the surface over the app. It hosts the instrument of ../test/unit, which has
// to be known to the system:
//
//   node ../scripts/test-unit.js --register
//   flutter test integration_test -d macos
//   node ../scripts/test-unit.js --unregister
//
// or in a simulator: --simulator=<id>, -d <id>, --erase=<id>. On Windows it
// hosts the module of ../test/vst3 and opens no other:
//
//   node ../scripts/test-vst3.js
//   flutter test integration_test -d windows --dart-define=AUD_TEST_VST3=<the
//     folder it prints>
//
// The output is faded out, so nothing is heard; the graph renders on.

import 'dart:ffi';
import 'dart:io';

import 'package:aud_audio/aud_audio_ffi.dart';
import 'package:aud_audio_host/aud_audio_host_ffi.dart';
import 'package:aud_audio_host_example/main.dart';
import 'package:aud_dsp_sampler/aud_dsp_sampler_ffi.dart';
import 'package:aud_dsp_sampler/testing.dart';
import 'package:flutter/foundation.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:integration_test/integration_test.dart';

import '../../test/helpers/test_plugins.dart';

void main() {
  IntegrationTestWidgetsFlutterBinding.ensureInitialized();
  const modules = String.fromEnvironment('AUD_TEST_VST3');
  final windows = Platform.isWindows;
  // The clock of a simulator is no measure for a block.
  final measures = !Platform.environment.containsKey('SIMULATOR_UDID');

  late AudPluginInfo info;
  late AudEngine engine;
  late AudNode sampler;
  late AudNode samplerTap;

  AudEvent note(int number, {bool on = true}) => AudEvent.fromWords(
    type: AUD_EVENT_UMP,
    words: [(on ? 0x20900064 : 0x20800000) | number << 8, 0, 0, 0],
  );

  Future<void> pause(int milliseconds) =>
      Future<void>.delayed(Duration(milliseconds: milliseconds));

  setUpAll(() async {
    if (windows) useVst3Folders([Directory('$modules/good')]);
    // Windows holds a program for ten seconds that it has never seen, so the
    // list may be complete only after a change of it.
    final catalog = AudPluginCatalog.instance;
    final watch = Stopwatch()..start();
    var all = await catalog.instruments();
    while (windows && all.isEmpty && watch.elapsed.inSeconds < 60) {
      await pause(200);
      all = await catalog.instruments();
    }
    info = all.firstWhere(
      (i) => i.id == TestUnit.id,
      orElse: () => fail('Register or build the test unit first; $all'),
    );
  });

  setUp(() async {
    final directory = Directory.systemTemp.createTempSync('aud_host');
    addTearDown(() => directory.deleteSync(recursive: true));
    engine = AudEngine(
      packages: [
        AudNativeNodePackage(AudDspSampler.name, AudDspSampler.register),
      ],
    );
    addTearDown(engine.dispose);
    // Registers the packages.
    engine.prepare();
    final graph = engine.graph..fadeOutput(audible: false);
    sampler = graph.createNode(
      AudSfzSampler.typeId,
      preset: AudSfzTestInstrument.write(directory.path).preset(),
    );
    samplerTap = graph.createNode('aud.graph.tap');
    graph.transaction(
      (tx) => tx
        ..connect(sampler, samplerTap)
        ..connect(samplerTap, graph.io),
    );
    engine.start();
    final joined = (engine.stream as AudIoStreamFfi).withWorkgroup((group) {
      AudAudioHostPackage.setWorkgroup(group);
      return group != nullptr;
    });
    addTearDown(() => AudAudioHostPackage.setWorkgroup(nullptr));
    // Windows has no workgroups.
    expect(joined, !windows);
    // The sampler reads its samples on a worker.
    await pause(500);
    graph.sendEvent(sampler, note(60));
    await pause(500);
  });

  AudHostedPlugin add() {
    final plugin = AudHostedPlugin.create(engine.graph, info);
    engine.graph.transaction((tx) => tx.connect(plugin.node, engine.graph.io));
    addTearDown(plugin.dispose);
    return plugin;
  }

  // Runs [action] while the sampler plays, and proves that it plays on: it is
  // heard in every look at it, and no block came late.
  Future<void> beside(Future<void> Function() action) async {
    final graph = engine.graph..resetStats();
    final xruns = engine.counters.xruns;
    var done = false;
    final watching = () async {
      while (!done) {
        expect(graph.tapMeter(samplerTap).peak, greaterThan(0.001));
        await pause(10);
      }
    }();
    try {
      await action();
      await pause(300);
    } finally {
      done = true;
      await watching;
    }
    final load = graph.renderLoad(window: const Duration(seconds: 5));
    debugPrint(
      'longest block ${(load.max * 100).round()} %, '
      '${graph.stats.overloads} late, ${engine.counters.xruns - xruns} xruns',
    );
    if (!measures) return;
    expect(graph.stats.overloads, 0);
    expect(engine.counters.xruns, xruns);
  }

  Future<Duration> failureOf(AudHostedPlugin plugin, Stopwatch watch) async {
    if (plugin.status != AudHostedPluginStatus.failed) {
      await plugin.statusChanges
          .firstWhere((s) => s == AudHostedPluginStatus.failed)
          .timeout(const Duration(seconds: 5));
    }
    return watch.elapsed;
  }

  testWidgets('plugins come and go beside a sampler', (_) async {
    final late = <int>[];
    await beside(() async {
      for (var i = 0; i < 5; i++) {
        final plugin = add();
        await plugin.ready;
        engine.graph.sendEvent(plugin.node, note(64));
        await pause(200);
        late.add(plugin.lateBlocks);
        engine.graph.transaction((tx) => tx.remove(plugin.node));
        await plugin.dispose();
      }
    });
    debugPrint('late blocks of the plugins: $late');
    if (measures) expect(late, everyElement(0));
  });

  for (final (name, fault, count, error) in [
    ('a plugin that ends', 1, 1, AudPluginError.ended),
    ('a plugin that hangs', 2, 1, AudPluginError.hangs),
    ('two plugins that hang at once', 2, 2, AudPluginError.hangs),
  ]) {
    testWidgets('a sampler plays on beside $name', (_) async {
      final plugins = [add(), add()];
      await Future.wait([for (final plugin in plugins) plugin.ready]);
      await beside(() async {
        final watch = Stopwatch()..start();
        final failing = plugins.take(count).toList();
        for (final plugin in failing) {
          engine.graph.sendEvent(plugin.node, note(fault));
        }
        for (final plugin in failing) {
          final after = await failureOf(plugin, watch);
          debugPrint('$name: news after ${after.inMilliseconds} ms');
          expect(after, lessThan(const Duration(seconds: 1)));
          expect(plugin.error!.error, error);
        }
      });
      // A unit that sleeps is not to meet the next test.
      await pause(fault == 2 ? 2000 : 0);
      // On Windows a plugin that ends takes the app along.
    }, skip: windows && error == AudPluginError.ended);
  }

  testWidgets('a device that opens anew tells it by its start', (_) async {
    final plugin = add();
    await plugin.ready;
    final told = <AudIoNotificationType>[];
    final listening = engine.notifications.listen((n) => told.add(n.type));
    addTearDown(listening.cancel);
    // The device it plays on already: the format stays.
    await engine.chooseOutput(engine.format.outputDeviceId);
    await pause(300);
    debugPrint('told: ${told.map((t) => t.name).join(', ')}');
    expect(told, contains(AudIoNotificationType.started));
    expect(told, isNot(contains(AudIoNotificationType.formatChanged)));
    (engine.stream as AudIoStreamFfi).withWorkgroup((group) {
      expect(group, isNot(nullptr));
      AudAudioHostPackage.setWorkgroup(group);
    });
    engine.graph.sendEvent(plugin.node, note(64));
    await pause(300);
    if (measures) expect(plugin.lateBlocks, 0);
  }, skip: !Platform.isMacOS);

  testWidgets('the surface opens and closes beside a sampler', (_) async {
    final plugin = add();
    await plugin.ready;
    expect(plugin.hasSurface, isTrue);
    final seen = plugin.surfaceChanges.take(2).toList();
    await beside(() async {
      await plugin.showSurface();
      await pause(1000);
      await plugin.closeSurface();
      expect(await seen, [true, false]);
    });
  });

  testWidgets('the app lists, plays and shows what goes wrong', (tester) async {
    await tester.pumpWidget(const HostApp());
    final app = tester.state<HostAppState>(find.byType(HostApp));
    app.engine.graph.fadeOutput(audible: false);
    await pause(200);
    await tester.pumpAndSettle();
    expect(app.instruments, contains(info));
    await app.choose(info);
    await app.plugin!.ready;
    await tester.pumpAndSettle();
    expect(find.text('Test Unit: ready, latency 64 frames'), findsOneWidget);
    await tester.press(find.byKey(const Key('key-64')));
    // On Windows it only hangs, see above.
    app.key(windows ? 2 : 1, down: true);
    await failureOf(app.plugin!, Stopwatch());
    await tester.pumpAndSettle();
    expect(
      find.text(windows ? 'The plugin does not answer.' : 'The plugin ended.'),
      findsOneWidget,
    );
    await tester.tap(find.text('Try again'));
    await app.plugin!.ready;
    await tester.pumpAndSettle();
    expect(find.text('Test Unit: ready, latency 64 frames'), findsOneWidget);
  });
}
