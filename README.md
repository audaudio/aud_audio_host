# aud_audio_host

English | [Deutsch](README.de.md)

[![CI](https://github.com/audaudio/aud_audio_host/actions/workflows/quick_check.yaml/badge.svg)](https://github.com/audaudio/aud_audio_host/actions/workflows/quick_check.yaml)

Hosts AUv3 instruments, and audio units of version 2 on a Mac, as nodes of an audio graph.

State: implemented. Platforms: iOS from 16.0, macOS from 12.0. Elsewhere the
package compiles, and `AudPluginCatalog.instance.isSupported` is false.

## Motivation

A graph plays the nodes of its own family. The instruments people already own
are plugins of other makers, and those come with demands a node cannot meet:

- They load for a second, need seconds for their state and bring a surface of
  their own. None of that may hold up the audio
- They crash and they hang. The rest of the graph has to play on
- The system runs each kind in a process of its own, and the way there and back
  has to fit into a block

So a plugin is an object beside its node, and the node adds no latency.

## Installation

The package is not published to pub.dev; add it as a git dependency to the
`pubspec.yaml` of a Flutter app:

```yaml
dependencies:
  aud_audio_host:
    git:
      url: git@github.com:audaudio/aud_audio_host.git
      tag_pattern: "{{version}}"
    version: ^0.1.0
```

### iPhone and iPad

An app needs the entitlement `inter-app-audio`. **Without it a device lists no
AUv3 at all, and the simulator does not tell**: it shows them anyway. Add it to
`Runner.entitlements` and to the App ID; a wildcard profile does not have it:

```xml
<key>inter-app-audio</key>
<true/>
```

The threads of the plugins run together with the audio thread once they know the
workgroup of the device; a block with four plugins then takes a third less.
Another device has another one, also when the format stays, so name it after every
`started` and `routeChanged`:

```dart
engine.notifications
    .where(
      (n) =>
          n.type == AudIoNotificationType.started ||
          n.type == AudIoNotificationType.routeChanged,
    )
    .listen((_) {
      final stream = engine.stream as AudIoStreamFfi; // aud_audio_ffi.dart
      stream.withWorkgroup(AudAudioHostPackage.setWorkgroup);
    });
```

To play on in the background, the `Info.plist` names the mode `audio`:

```xml
<key>UIBackgroundModes</key>
<array>
	<string>audio</string>
</array>
```

### Mac

No entitlement beyond the App Sandbox. Before a sandboxed app loads its first
audio unit of version 2 that is not marked as safe, macOS asks the person, once
per app. `AudPluginInfo.warns` marks these units, so an app may announce it.

The workgroup of the default output is joined without a call; an app that plays on
another device names it as above.

## Usage

```dart
import 'package:aud_audio/aud_audio_ffi.dart';
import 'package:aud_audio_host/aud_audio_host.dart';

Future<AudHostedPlugin?> playFirst(AudEngine engine) async {
  final catalog = AudPluginCatalog.instance;
  final instruments = await catalog.instruments();
  if (instruments.isEmpty) return null;

  // The node is there at once and silent until the plugin is ready.
  final graph = engine.graph;
  final plugin = AudHostedPlugin.create(graph, instruments.first);
  graph.transaction((tx) => tx.connect(plugin.node, graph.io));
  await plugin.ready;

  if (plugin.hasSurface) await plugin.showSurface();
  return plugin;
}
```

The app in `example/` does this with a list, a few keys and buttons for the
state.

A plugin that failed does not come back by itself. Its node may stay where it is:

```dart
final again = AudHostedPlugin.create(
  graph,
  plugin.info,
  node: plugin.node, // stays connected
  state: plugin.lastState,
);
await plugin.dispose();
```

- `statusChanges` says within a second that a plugin ended or hangs
- `refused` is a status of its own: the person said no to the warning of macOS.
  Created anew, the plugin makes macOS ask again
- `saveState` and `restoreState` carry the name of the plugin; the bytes of
  another one are refused
- `page`, `setParam` and `paramChanges` read, set and follow the parameters. A
  plugin may swap the whole list, e.g. with a sound: `paramListChanges` says when
  to read the pages again
- Every request has an answer after 8 seconds at the latest, after 30 for
  `restoreState` and `showSurface`. A plugin that takes longer throws
  `AudPluginError.hangs` and stays `ready`, as it may still play. macOS ends a
  plugin that does not come back from a call for 10 seconds, and it has failed
  then; `lastState` can be read all the while
- `showSurface(title: 'Bass – FM8')` titles the window or the sheet, so two of one
  plugin can be told apart. Without a title the name of the plugin stands there
- `latencyFrames` is what the plugin reports. An app may show it

## Limitations

- **Instruments only.** Effects are a later step, VST3 on Windows is another
- **A plugin may use half of a block at most, and all plugins of a graph
  together no more than that.** One that is late is silent for that block,
  counted in `lateBlocks`. The time counts from the first hosted plugin of the
  block, so what other nodes compute comes on top
- **Plugins fail together** when they share a process: all of one kind, and all
  audio units of version 2
- The graph does not make up for the latency of a plugin
- A plugin does not hear the tempo of the transport yet
- Events reach a plugin as MIDI 1.0. The per-note controllers of MIDI 2.0 have no
  counterpart there and are left out
- Not inside an AUv3 of your own: an extension finds no other AUv3
- The node is as reliable as its plugin. How a plugin of another maker behaves,
  only trying it tells

## Documentation

- [The blog](doc/blog/2026) tells what changed and why
- [The guides](doc/guides) describe how the repo is developed
- The plan and the measurements are in
  [aud_audio_pm](https://github.com/audaudio/aud_audio_pm)

## How it works

```mermaid
sequenceDiagram
  participant A as Audio thread
  participant T as Thread of the plugin
  participant P as Process of the plugin
  A->>T: notes of this block, wake
  T->>P: render
  P-->>T: audio
  T-->>A: done
  Note over A: waits, at most until the limit of the block
```

- Every plugin has a real-time thread, which alone calls it. The audio thread
  wakes it for the same block and waits, so no block of latency is added
- The limit is one for all plugins of a graph. A node leaves the ones behind it
  twice the time they needed lately, so a plugin that hangs silences no healthy
  one
- A plugin that is still busy is not asked again. What it misses meanwhile is
  made up for in its order: the note offs, the last value of every controller, a
  registered one with its selection, and the program with its bank
- A plugin that nobody renders is asked a few times a second whether it is still
  there
- A dead plugin gives no state, so the last one is kept and renewed after every
  change

## Status

Before 1.0: the API may change between minor versions. The tests host an
instrument made for them, which ends, hangs, stops answering and swaps its
parameters on demand (`test/unit`), and the instruments of macOS:

```bash
node scripts/test-native.js          # without a plugin, two sanitizers
node scripts/test-unit.js --register
node scripts/test-native.js --unit   # with real plugins
flutter test
node scripts/test-unit.js --unregister
```

The instrument is known to the system only while the tests need it.

## Contributing

Follow the [develop guide](doc/guides/develop-guide.md).

## License

MIT — see [LICENSE](LICENSE). The package contains no code of others and uses
the frameworks of Apple only.
