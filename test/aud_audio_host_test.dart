// @license
// Copyright (c) audaudio
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_host/aud_audio_host.dart';
import 'package:flutter_test/flutter_test.dart' show expect, group, test;

void main() {
  group('AudAudioHost', () {
    test('greets with the greeting', () {
      expect(const AudAudioHost(greeting: 'Hi').greet('Ada'), 'Hi, Ada!');
    });

    test('example() greets with Hello', () {
      expect(AudAudioHost.example().greet('Ada'), 'Hello, Ada!');
      expect(AudAudioHost.example(greeting: 'Hey').greeting, 'Hey');
    });
  });
}
