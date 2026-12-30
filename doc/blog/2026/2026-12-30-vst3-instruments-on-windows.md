<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# VST3 instruments on Windows

## Motivation

- On Windows the instruments people own are VST3 plugins. The package compiled
  there and listed nothing.
- An app should not have to know which system it runs on: the same catalog, the
  same node, the same requests.

## Strategy

- Keep the core. A real-time thread per plugin renders the same block, all
  plugins of a graph share one limit, and what a plugin missed is made up for.
  Windows brings a clock, a semaphore and a loader of its own.
- Vendor only the hosting part of the VST3 SDK: 9 sources and the headers they
  need. iOS and macOS compile none of it.
- Test with a module made for it, which hangs, sleeps and swaps its parameters
  on demand. No test opens what is installed on the PC.

## A list that nobody keeps

- Windows has no registry of plugins. The catalog looks through the two folders
  of VST3 and watches them, so it hears when a plugin comes or goes.
- To know what is in a module, somebody has to load it, and its code runs then.
  A small program does that, one process per module, four at a time. One that
  crashes or hangs is left out until its file changes.
- What was read is kept by path, size and date.
- Windows holds every program for ten seconds that it has never seen. The list
  waits ten seconds at most and tells of the rest later.

## In the process of the app

- A VST3 runs inside the app. Nothing guards the app against one that crashes;
  the README says so, and what an app can do about it.
- A plugin that hangs in its render is silent, like an audio unit. The longest
  callback was less than half a block, and the plugin beside it had no gap.
- The format asks for one thread for everything but the sound. All plugins share
  it, and neither the app nor the audio waits for it.
- A plugin is two halves, one that plays and one with the parameters. The host
  carries every change from one to the other: with the next block, or with a
  render of no frames while nobody plays.

## The surface

- It gets a window of its own with the title the app gives it, on the thread of
  the plugins. The window follows the size the plugin wants and the scale of the
  screen.
- A menu that a plugin opens runs a loop of its own. Requests that would pull the
  window away beneath it wait until it is closed.

## What the tests found

- A wait of Windows ends up to half a millisecond late. That cost a healthy
  plugin a block when two others hung. The last 0.7 ms are now waited for by
  looking at the clock.
- A plugin in one object may know a value only after its other half got it. The
  list of parameters waits for that.

## Open Points

- Plugins of other makers are tried by hand; what they do in their surface only
  a person sees.
- Effects, and the tempo of the transport for the plugins: they get 120 beats a
  minute.
- A helper process that plays a VST3 outside the app is not built.
