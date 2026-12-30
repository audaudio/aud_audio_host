# aud_audio_host

[English](README.md) | Deutsch

[![CI](https://github.com/audaudio/aud_audio_host/actions/workflows/quick_check.yaml/badge.svg)](https://github.com/audaudio/aud_audio_host/actions/workflows/quick_check.yaml)

Lädt AUv3-Instrumente, auf dem Mac auch Audio Units der Version 2 und unter Windows
VST3-Instrumente, als Knoten in einen Audio-Graphen.

Stand: umgesetzt. Plattformen: iOS ab 16.0, macOS ab 12.0, Windows ab 10. Anderswo
lässt sich das Paket übersetzen, und `AudPluginCatalog.instance.isSupported` ist
false.

## Motivation

Ein Graph spielt die Knoten seiner eigenen Familie. Die Instrumente, die Leute
schon besitzen, sind Plugins anderer Hersteller, und die stellen Ansprüche, die
ein Knoten nicht erfüllen kann:

- Sie laden eine Sekunde lang, brauchen Sekunden für ihren Zustand und bringen
  eine eigene Oberfläche mit. Nichts davon darf den Ton aufhalten
- Sie stürzen ab und sie hängen. Der Rest des Graphen muss weiterspielen
- Apples Systeme lassen jede Art in einem eigenen Prozess laufen, und der Weg dorthin
  und zurück muss in einen Block passen

Deshalb ist ein Plugin ein Objekt neben seinem Knoten, und der Knoten fügt keine
Latenz hinzu.

## Installation

Das Paket ist nicht auf pub.dev veröffentlicht; trage es als Git-Abhängigkeit in
die `pubspec.yaml` einer Flutter-App ein:

```yaml
dependencies:
  aud_audio_host:
    git:
      url: git@github.com:audaudio/aud_audio_host.git
      tag_pattern: "{{version}}"
    version: ^0.1.0
```

### iPhone und iPad

Eine App braucht das Entitlement `inter-app-audio`. **Ohne es listet ein Gerät
kein einziges AUv3, und der Simulator verrät es nicht**: Er zeigt sie trotzdem.
Trage es in `Runner.entitlements` und in der App ID ein; ein Wildcard-Profil hat
es nicht:

```xml
<key>inter-app-audio</key>
<true/>
```

Die Threads der Plugins laufen gemeinsam mit dem Audio-Thread, sobald sie die
Workgroup des Geräts kennen; ein Block mit vier Plugins dauert dann ein Drittel
kürzer. Ein anderes Gerät hat eine andere, auch wenn das Format bleibt; nenne sie
deshalb nach jedem `started` und `routeChanged`:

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

Um im Hintergrund weiterzuspielen, nennt die `Info.plist` den Modus `audio`:

```xml
<key>UIBackgroundModes</key>
<array>
	<string>audio</string>
</array>
```

### Mac

Kein Entitlement außer der App Sandbox. Bevor eine App in der Sandbox ihre erste
Audio Unit der Version 2 lädt, die nicht als sicher markiert ist, fragt macOS die
Person, einmal je App. `AudPluginInfo.warns` markiert diese Units, damit eine App
es ankündigen kann.

Der Workgroup der Standardausgabe treten sie ohne Aufruf bei; eine App, die auf
einem anderen Gerät spielt, nennt sie wie oben.

### Windows

Zum Bauen braucht eine App nur die C++-Workload von Visual Studio. Neben der App liegt
ein kleines Programm, `aud_host_scan.exe`; Flutter legt es dorthin, ein
Installationsprogramm nimmt es mit.

- Windows führt keine Liste der VST3-Plugins, deshalb sieht das Paket in ihren Ordnern
  nach, `C:\Program Files\Common Files\VST3` und
  `%LOCALAPPDATA%\Programs\Common\VST3`. Das kleine Programm öffnet jedes Modul einmal
  und liest, was darin steckt; stürzt eines dabei ab, reißt es die App nicht mit. Die
  nächsten Listen kommen aus `%LOCALAPPDATA%\aud_audio_host\vst3.txt`
- Die erste Liste dauert eine Weile, denn Windows selbst prüft jedes Programm etwa zehn
  Sekunden lang, das es noch nie gesehen hat. Was bis dahin nicht gelesen ist, folgt
  nach, und `AudPluginCatalog.changes` sagt es
- Ein Modul, das sich nicht lesen lässt, fehlt in der Liste, bis sich seine Datei
  ändert. Lösche diese Textdatei, damit es neu versucht wird
- **Ein Plugin läuft in der App, und stürzt es ab, endet die App.** Notiere, welches
  Plugin die App gleich lädt, und biete an, es wegzulassen, wenn der nächste Start diese
  Notiz findet

## Verwendung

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

Die App in `example/` macht das mit einer Liste, ein paar Tasten und Knöpfen für
den Zustand.

Ein ausgefallenes Plugin kommt nicht von selbst zurück. Sein Knoten kann bleiben,
wo er ist:

```dart
final again = AudHostedPlugin.create(
  graph,
  plugin.info,
  node: plugin.node, // stays connected
  state: plugin.lastState,
);
await plugin.dispose();
```

- `statusChanges` sagt innerhalb einer Sekunde, dass ein Plugin beendet ist oder
  hängt
- `refused` ist ein eigener Status: Die Person hat die Warnung von macOS
  abgelehnt. Neu angelegt, lässt das Plugin macOS wieder fragen
- `saveState` und `restoreState` tragen den Namen des Plugins; die Bytes eines
  anderen werden abgelehnt
- `page`, `setParam` und `paramChanges` lesen, setzen und verfolgen die
  Parameter. Ein Plugin darf die ganze Liste austauschen, etwa mit einem Klang:
  `paramListChanges` sagt, wann die Seiten neu zu lesen sind
- Jede Anfrage hat nach spätestens 8 Sekunden eine Antwort, `restoreState` und
  `showSurface` nach 30. Ein Plugin, das länger braucht, wirft
  `AudPluginError.hangs` und bleibt `ready`, denn es spielt vielleicht noch. macOS
  beendet ein Plugin, das 10 Sekunden lang nicht aus einem Aufruf zurückkommt; es
  ist dann ausgefallen; Windows tut das nicht. `lastState` lässt sich die ganze Zeit
  lesen
- `showSurface(title: 'Bass – FM8')` gibt dem Fenster oder dem Sheet einen Titel,
  damit sich zwei desselben Plugins unterscheiden lassen. Ohne Titel steht dort der
  Name des Plugins
- `latencyFrames` ist, was das Plugin meldet. Eine App kann es anzeigen

## Grenzen

- **Nur Instrumente.** Effekte sind ein späterer Schritt
- **Ein VST3, das abstürzt, beendet die App**, siehe [Windows](#windows). Eines, das nur
  hängt, tut das nicht, und der Rest des Graphen spielt weiter
- Alle VST3-Plugins teilen sich für alles außer ihrem Klang einen Thread, denn das
  Format verlangt es. Hängt eines dort oder wartet es in einem eigenen Dialog, hält es
  die Anfragen an die anderen auf
- Ein VST3 auf dem Mac und eines für 32 Bit stehen nicht in der Liste
- **Ein Plugin darf höchstens die Hälfte eines Blocks brauchen, und alle Plugins
  eines Graphen zusammen nicht mehr.** Eines, das zu spät kommt, ist in diesem
  Block still, gezählt in `lateBlocks`. Die Zeit zählt ab dem ersten geladenen
  Plugin des Blocks; was andere Knoten rechnen, kommt hinzu
- **Audio Units fallen gemeinsam aus**, wenn sie sich einen Prozess teilen: alle einer
  Art, und alle der Version 2
- Der Graph gleicht die Latenz eines Plugins nicht aus
- Ein Plugin hört das Tempo des Transports noch nicht
- Ereignisse erreichen ein Plugin als MIDI 1.0. Die Controller je Note aus MIDI 2.0
  haben dort kein Gegenstück und entfallen. Ein VST3 bekommt Controller, Pitch Bend und
  Druck über die Parameter, die es dafür nennt, und Programme nur, wenn es dafür einen
  nennt
- Nicht in einem eigenen AUv3: Eine Erweiterung findet kein anderes AUv3
- Der Knoten ist so zuverlässig wie sein Plugin. Wie sich das eines anderen
  Herstellers verhält, zeigt nur das Ausprobieren

## Dokumentation

- [Der Blog](doc/de/blog/2026) erzählt, was sich geändert hat und warum
- [Die Guides](doc/guides) beschreiben, wie das Repo entwickelt wird
- Der Plan und die Messungen liegen in
  [aud_audio_pm](https://github.com/audaudio/aud_audio_pm)

## So funktioniert es

```mermaid
sequenceDiagram
  participant A as Audio thread
  participant T as Thread of the plugin
  participant P as Plugin
  A->>T: notes of this block, wake
  T->>P: render
  P-->>T: audio
  T-->>A: done
  Note over A: waits, at most until the limit of the block
```

- Jedes Plugin hat einen Echtzeit-Thread, der es als Einziger rendert. Der
  Audio-Thread weckt ihn für denselben Block und wartet; so kommt kein Block
  Latenz hinzu
- Eine Audio Unit lebt in einem Prozess des Systems, ein VST3 in dem der App
- Die Grenze gilt für alle Plugins eines Graphen zusammen. Ein Knoten lässt denen
  hinter ihm doppelt so viel Zeit, wie sie zuletzt brauchten; so bringt ein
  hängendes Plugin kein gesundes zum Schweigen
- Ein Plugin, das noch beschäftigt ist, wird nicht wieder gefragt. Was es
  inzwischen verpasst, wird in seiner Reihenfolge nachgeholt: die Note-Offs, der
  letzte Wert jedes Controllers, ein registrierter mit seiner Auswahl, und das
  Programm mit seiner Bank
- Eine Audio Unit, die niemand rendert, wird ein paar Mal je Sekunde gefragt, ob sie
  noch da ist
- Ein totes Plugin gibt keinen Zustand her; deshalb wird der letzte aufbewahrt und
  nach jeder Änderung erneuert

## Status

Vor 1.0: Die API kann sich zwischen Minor-Versionen ändern. Die Tests laden ein
eigens gebautes Instrument, das sich auf Wunsch beendet, hängt und seine Parameter
bewegt (`test/unit` auf dem Mac, `test/vst3` unter Windows), und die Instrumente von
macOS:

```bash
node scripts/test-native.js          # without a plugin
node scripts/test-unit.js --register # on a Mac
node scripts/test-native.js --unit   # with real plugins
flutter test
node scripts/test-unit.js --unregister # on a Mac
```

Ein Mac kennt das Instrument nur, solange die Tests es brauchen. Unter Windows sehen die
Tests in eigenen Ordnern nach und öffnen nichts, was installiert ist.

## Mitwirken

Folge dem [Develop Guide](doc/guides/develop-guide.md).

## Lizenz

MIT — siehe [LICENSE](LICENSE). Unter iOS und macOS nutzt das Paket nur die Frameworks
von Apple. Für Windows enthält es den Teil des VST3 SDK von Steinberg, der Plugins lädt,
ebenfalls unter MIT, siehe [die Hinweise](src/third_party/NOTICES.md). VST ist eine
eingetragene Marke der Steinberg Media Technologies GmbH.
