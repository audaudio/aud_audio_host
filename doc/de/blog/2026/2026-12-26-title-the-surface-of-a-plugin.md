<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Der Oberfläche eines Plugins einen Titel geben

## Motivation

- Eine App kann die Oberflächen mehrerer Plugins zugleich zeigen. Jedes Fenster
  nannte nur sein Plugin, zwei Fenster desselben Plugins sahen also gleich aus.
- Wofür ein Plugin steht, weiß nur die App. Also muss die App es sagen.

## Strategie

- `showSurface` nimmt einen optionalen `title`. Ohne ihn steht dort wie bisher der
  Name des Plugins, kein Aufrufer muss sich ändern.
- Der Titel kommt unverändert in das Fenster auf einem Mac und in die Leiste des
  Sheets auf iPhone und iPad. Der Host fügt nichts hinzu.

## Eine Oberfläche, die schon da ist

- Wer eine gezeigte Oberfläche anfordert, holt sie nach vorn. Sie nimmt dabei auch
  den Titel dieser Anfrage an, denn wofür ein Plugin steht, kann inzwischen
  umbenannt sein.
- Eine Anfrage ohne Titel gibt ihr wieder den Namen des Plugins.
- Es bleibt dasselbe Fenster, mit der Größe und dem Platz, die eine Person ihm
  gegeben hat.

## Ergebnis

- Die nativen Tests öffnen ein Fenster mit und ohne Titel, benennen es in beide
  Richtungen um und lesen, was das Fenster sagt.
- Buchstaben jenseits von ASCII kommen so an, wie sie geschrieben wurden.

## Offene Punkte

- Das Sheet auf iPhone und iPad bekommt seinen Titel auf demselben Weg. Es ist
  übersetzt und wurde nicht auf einem Gerät angesehen.
