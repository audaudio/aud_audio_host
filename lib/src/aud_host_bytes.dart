// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:ffi';
import 'dart:typed_data';

import 'package:ffi/ffi.dart';

import 'aud_audio_host_bindings_generated.dart' as bindings;
import 'aud_plugin_exception.dart';

/// What the native side answered: a code, bytes or null, and a message.
typedef AudHostAnswer = ({int code, Uint8List? data, String message});

/// Lets [fill] write an answer, copies it and frees the native one.
AudHostAnswer takeHostBytes(
  void Function(Pointer<bindings.AudHostBytes> out) fill,
) => using((arena) {
  final out = arena<bindings.AudHostBytes>();
  fill(out);
  final ref = out.ref;
  final answer = (
    code: ref.code,
    data: ref.data == nullptr
        ? null
        : Uint8List.fromList(ref.data.asTypedList(ref.size)),
    message: ref.message == nullptr
        ? ''
        : ref.message.cast<Utf8>().toDartString(),
  );
  bindings.aud_host_free_bytes(out);
  return answer;
});

/// Conversions of an [AudHostAnswer].
extension AudHostAnswerError on AudHostAnswer {
  /// The error of the answer, or null when all went well.
  AudPluginException? get exception => code == bindings.AUD_HOST_OK
      ? null
      : AudPluginException(AudPluginError.fromCode(code), message);
}
