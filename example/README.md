# aud_audio_host_example

Lists the instrument plugins of the device and plays the one you choose: five
keys, its surface, a button to save its sound and one to restore it. When a
plugin fails, "Try again" loads it with its last sound.

- Run the app: `flutter run -d <device>`
- On an iPhone or iPad, give the app an App ID with Inter-App Audio first; the
  entitlement is in `ios/Runner/Runner.entitlements`
- Test it with the instrument of `test/unit` on a Mac:
  `node ../scripts/test-unit.js --register`,
  `flutter test integration_test -d macos`,
  `node ../scripts/test-unit.js --unregister`
- On Windows: `node ../scripts/test-vst3.js` prints a folder, then
  `flutter test integration_test -d windows --dart-define=AUD_TEST_VST3=<folder>`
- In a booted simulator: `node ../scripts/test-unit.js --simulator=<id>`,
  `flutter test integration_test -d <id>`,
  `node ../scripts/test-unit.js --erase=<id>`
