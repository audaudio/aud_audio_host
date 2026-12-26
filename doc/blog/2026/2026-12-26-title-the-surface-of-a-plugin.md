<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Title the surface of a plugin

## Motivation

- An app may show the surfaces of several plugins at once. Each window named only
  its plugin, so two windows of one plugin looked the same.
- Only the app knows what a plugin stands for, so the app has to say it.

## Strategy

- `showSurface` takes an optional `title`. Without it the name of the plugin
  stands there as before, so no caller has to change.
- The title goes as it is into the window on a Mac and into the bar of the sheet
  on iPhone and iPad. The host adds nothing to it.

## A surface that is there already

- Asking for a surface that is shown brings it to the front. It takes the title of
  that request, too, since what a plugin stands for may have been renamed.
- A request without a title gives it the name of the plugin again.
- The window stays the same one, with the size and the place a person gave it.

## Result

- The native tests open a window under a title and under none, rename it in both
  directions and read what the window says.
- Letters beyond ASCII arrive as they were written.

## Open Points

- The sheet on iPhone and iPad gets its title on the same path. It is compiled and
  was not looked at on a device.
