<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->


# VST3-Instrumente unter Windows

## Motivation

- Unter Windows sind die Instrumente, die Leute besitzen, VST3-Plugins. Das Paket
  ließ sich dort übersetzen und listete nichts.
- Eine App soll nicht wissen müssen, auf welchem System sie läuft: derselbe
  Katalog, derselbe Knoten, dieselben Anfragen.

## Strategie

- Der Kern bleibt. Ein Echtzeit-Thread je Plugin rendert denselben Block, alle
  Plugins eines Graphen teilen sich eine Grenze, und was ein Plugin verpasst, wird
  nachgeholt. Windows bringt eine eigene Uhr, einen Semaphor und einen Lader mit.
- Vom VST3 SDK liegt nur der Teil im Paket, der Plugins lädt: 9 Quelldateien und
  die Header, die sie brauchen. iOS und macOS übersetzen nichts davon.
- Getestet wird mit einem eigens gebauten Modul, das auf Wunsch hängt, schläft und
  seine Parameter austauscht. Kein Test öffnet, was auf dem PC installiert ist.

## Eine Liste, die niemand führt

- Windows hat kein Verzeichnis der Plugins. Der Katalog sieht in den beiden
  Ordnern für VST3 nach und beobachtet sie; so erfährt er, wenn ein Plugin kommt
  oder geht.
- Um zu wissen, was in einem Modul steckt, muss es jemand laden, und dann läuft
  sein Code. Das macht ein kleines Programm, ein Prozess je Modul, vier zugleich.
  Eines, das abstürzt oder hängt, fehlt in der Liste, bis sich seine Datei ändert.
- Was gelesen wurde, wird nach Pfad, Größe und Datum aufbewahrt.
- Windows hält jedes Programm zehn Sekunden lang fest, das es noch nie gesehen hat.
  Die Liste wartet höchstens zehn Sekunden und meldet den Rest später.

## Im Prozess der App

- Ein VST3 läuft in der App. Nichts schützt die App vor einem, das abstürzt; die
  README sagt es und auch, was eine App dagegen tun kann.
- Ein Plugin, das beim Rendern hängt, ist still wie eine Audio Unit. Der längste
  Callback brauchte weniger als einen halben Block, und das Plugin daneben hatte
  keine Lücke.
- Das Format verlangt einen Thread für alles außer dem Klang. Alle Plugins teilen
  ihn sich, und weder die App noch der Ton wartet auf ihn.
- Ein Plugin besteht aus zwei Hälften: Eine spielt, eine hat die Parameter. Der
  Host trägt jede Änderung von der einen zur anderen, mit dem nächsten Block oder,
  solange niemand spielt, mit einem Render ohne Frames.

## Die Oberfläche

- Sie bekommt ein eigenes Fenster mit dem Titel, den die App ihr gibt, auf dem
  Thread der Plugins. Das Fenster folgt der Größe, die das Plugin möchte, und der
  Skalierung des Bildschirms.
- Ein Menü, das ein Plugin öffnet, hat eine eigene Schleife. Anfragen, die ihm das
  Fenster wegzögen, warten, bis es geschlossen ist.

## Was die Tests gefunden haben

- Eine Wartezeit endet unter Windows bis zu eine halbe Millisekunde zu spät. Das
  kostete ein gesundes Plugin einen Block, wenn zwei andere hingen. Die letzten
  0,7 ms wartet der Host jetzt mit Blick auf die Uhr ab.
- Ein Plugin aus einem Objekt kennt einen Wert manchmal erst, wenn seine andere
  Hälfte ihn bekommen hat. Die Liste der Parameter wartet darauf.

## Offene Punkte

- Plugins anderer Hersteller werden von Hand ausprobiert; was sie in ihrer
  Oberfläche tun, sieht nur ein Mensch.
- Effekte und das Tempo des Transports für die Plugins: Sie bekommen 120 Schläge
  pro Minute.
- Ein Hilfsprozess, der ein VST3 außerhalb der App spielt, ist nicht gebaut.
