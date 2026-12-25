#!/usr/bin/env dart

// @license
// Copyright (c) audaudio
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_host/aud_audio_host.dart';

Future<void> main() async {
  // ignore: avoid_print
  print(const AudAudioHost().greet('World'));
}
