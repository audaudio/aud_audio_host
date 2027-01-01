<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Ein Test, der eine Frage zu wenig zählte

## Motivation

- Die Tests von 0.2.0 liefen erst nach der Veröffentlichung zum ersten Mal auf
  einem Mac. Der Host bestand, aber ein nativer Test war in etwa jedem siebten
  Lauf rot
- Ein Test, der zufällig scheitert, verdeckt den Tag, an dem er aus gutem Grund
  scheitert

## Strategie

- Herausfinden, was der Test sieht, wenn er rot ist, statt ihn zu wiederholen
- Nur den Test ändern: Der Host tut, was er soll

## Was schiefging

- `a_ping_wakes_a_unit_that_nobody_renders` fragt eine Unit zweimal, ob sie noch da
  ist, beim zweiten Mal hinter einem Block von 400 ms, und wollte genau zwei zählen
- Bevor er zählt, ruft er `check()` mit einer um 450 ms vorgestellten Uhr auf. So
  lange hat niemand gerendert, also fragt der Host ein drittes Mal
- Eine Probe fand beide Fragen in 160 von 160 Läufen schon vor diesem Aufruf
  beantwortet. Grün war der Test also nur, wenn er vor der dritten nachsah

## Die Änderung

- Der Test verlangt mindestens zwei Fragen. Er bestand mit jedem der beiden
  Sanitizer-Builds 120 von 120 Mal; vorher waren 18 von 120 Läufen rot
- Das Paket tut dasselbe wie in 0.2.0

## Zeilen, die nur Windows erreicht

- Unter Windows kann die Liste der Plugins noch unvollständig sein, und der Katalog
  wartet auf sie. Die Systeme von Apple führen eine Liste, ein Mac durchläuft diese
  sechs Zeilen also nie. Die Prüfung vor einem Commit verlangt volle Abdeckung und
  konnte dort deshalb nicht bestehen
- Sie sind jetzt von der Abdeckung ausgenommen, mit dem Grund daneben. Die Tests
  unter Windows durchlaufen sie weiter, aber nichts meldet mehr, wenn sie es nicht
  mehr tun

## Offene Punkte

- Der Test sagt, dass eine Frage hinter einem langen Block kein Hänger ist. Die
  nachgemachte Unit antwortet so schnell, dass `check()` nie eine noch wartende
  Frage antrifft. Ohne die Zeile des Kerns, die sich darum kümmert, besteht der
  Test auch. Eine Unit, die sich mit der Antwort Zeit lässt, würde es zeigen
