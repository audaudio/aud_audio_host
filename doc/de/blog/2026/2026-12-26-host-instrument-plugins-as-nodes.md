<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->


# Instrumenten-Plugins als Knoten

## Motivation

- Die Instrumente, die Leute besitzen, sind Plugins anderer Hersteller. Ein Graph
  konnte sie nicht spielen.
- Ein Plugin stürzt ab, hängt und braucht Sekunden für Dinge, die den Ton nicht
  aufhalten dürfen. Ein Host muss darum herum gebaut sein und nicht um den guten
  Fall.

## Strategie

- Das Plugin ist ein Objekt neben seinem Knoten. Laden, Speichern und Anzeigen
  berühren den Audio-Thread nie.
- Ein Echtzeit-Thread je Plugin rendert denselben Block, den der Graph verlangt;
  es kommt keine Latenz hinzu.
- Der Audio-Thread wartet mit einer Grenze. Was nicht rechtzeitig kommt, ist
  still.
- Ein für die Tests gebautes Instrument beendet sich, hängt und bewegt seine
  Parameter auf Wunsch, denn kein anderes Plugin lässt sich darum bitten.

## Eine Wartezeit für alle

Ein Graph ruft seine Knoten nacheinander auf. Wartete jeder ladende Knoten einen
halben Block für sich, nähmen zwei gleichzeitig hängende Plugins den ganzen.

- Die Grenze zählt ab dem ersten dieser Knoten im Block und gilt für alle.
- Das allein ließe das erste hängende Plugin die gesunden dahinter zum Schweigen
  bringen. Deshalb lässt ein Knoten ihnen doppelt so viel Zeit, wie sie zuletzt
  brauchten, und einen Spielraum.
- Die Knoten finden sich über die Engine, bei der sie registriert sind. Der Graph
  brauchte keine Änderung.
- Hängen zwei Plugins im selben Block, klingt ein drittes in genau diesem Block.
  Der längste Callback brauchte 1,2 ms der 2,7 ms.

## Was ein Plugin verpasst

- Ein Plugin, das zu spät ist, wird erst wieder gefragt, wenn es zurückkommt.
- Ein Note-Off aus dieser Zeit ließe eine Note hängen. Der Knoten merkt sich die
  Note-Offs und den letzten Wert jedes Controllers und übergibt sie zuerst.
- Die Reihenfolge zählt. Ein registrierter Controller ist ohne seine Auswahl
  nichts, ein Programm gehört zur Bank davor, und ein Zurücksetzen aller
  Controller nimmt nur zurück, was vorher kam. Deshalb werden die letzten Werte in
  der Reihenfolge übergeben, in der sie kamen.

## Ausfall

- Ein Absturz ist nach wenigen Millisekunden bekannt, ein Hänger nach einer halben
  Sekunde.
- Ein Plugin, das niemand rendert, wird ein paar Mal je Sekunde gefragt. Ein
  Render ohne Frames verrät es: Eine tote Unit verweigert ihn, eine lebende merkt
  nichts davon.
- Ein totes Plugin gibt keinen Zustand her. Der letzte wird aufbewahrt und nach
  jeder Änderung erneuert, mit Pausen, weil der Zustand mancher Plugins lange
  dauert.
- Ein neu angelegtes Plugin übernimmt den Knoten des ausgefallenen.
- Ein Plugin kann weiterspielen und trotzdem nichts beantworten. Jede Anfrage hat
  eine Grenze, 8 Sekunden, oder 30 für einen Zustand und die Oberfläche, und sagt
  dann, dass das Plugin hängt. Das Plugin bleibt bereit, denn eines zum Schweigen
  zu bringen, das spielt, wäre der schlimmere Fehler. Was hinter der Anfrage
  wartete, wird nicht nachgeholt.
- macOS hat eine eigene Grenze: Es beendet ein Plugin, das 10 Sekunden lang nicht
  aus einem Aufruf zurückkommt, und liefert einen leeren Zustand. Der Host darf den
  vorher aufbewahrten nicht für die Antwort halten.
- Ein Plugin kann einen Wert melden, der keine Zahl ist, oder seine ganze
  Parameterliste austauschen. Das Erste darf die App nicht beenden, das Zweite
  erfährt sie.

## Was die Tests gefunden haben

- macOS hält alle Audio Units der Version 2 in einem Prozess, der mit der letzten
  von ihnen endet. Ein Laden gleich danach traf den endenden Prozess und schlug
  fehl. Der Host versucht es noch einmal.
- Laden braucht einen Haupt-Thread, dessen Schleife läuft. Ein Offline-Render auf
  dem Haupt-Thread erfährt deshalb spät von einem Absturz; er gehört daneben.

## Offene Punkte

- VST3 unter Windows, Effekte und das Tempo des Transports für die Plugins.
- Plugins anderer Hersteller und echte Geräte werden von Hand geprüft.
