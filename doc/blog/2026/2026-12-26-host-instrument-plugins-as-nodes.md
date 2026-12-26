<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->


# Host instrument plugins as nodes

## Motivation

- The instruments people own are plugins of other makers. A graph could not play
  them.
- A plugin crashes, hangs and takes seconds for things that must not hold up the
  audio. A host has to be built around that and not around the good case.

## Strategy

- The plugin is an object beside its node. Loading, saving and showing it never
  touch the audio thread.
- One real-time thread per plugin renders the same block the graph asks for, so
  no latency is added.
- The audio thread waits with a limit. What does not come in time is silent.
- An instrument made for the tests ends, hangs and moves its parameters on
  demand, because no other plugin can be asked to.

## One wait for all

A graph calls its nodes one after the other. If each hosting node waited half a
block for itself, two plugins that hang at once would take all of it.

- The limit counts from the first hosting node of a block and holds for all of
  them.
- That alone would let the first plugin that hangs silence the healthy ones
  behind it. So a node leaves them twice the time they needed lately and a
  margin.
- The nodes find each other through the engine they were registered with. The
  graph needed no change.
- With two plugins that hang in the same block, a third one sounds in that very
  block. The longest callback took 1.2 ms of the 2.7 ms.

## What a plugin misses

- A plugin that is late is not asked again until it comes back.
- A note off that fell into that time would leave a note hanging. The node keeps
  the note offs and the last value of every controller and hands them over first.
- The order counts. A registered controller is nothing without its selection, a
  program belongs to the bank before it, and a reset of all controllers takes back
  only what came before it. So the last values are handed over in the order in
  which they came.

## Failure

- A crash is news after a few milliseconds, a hang after half a second.
- A plugin that nobody renders is asked a few times a second. A render of no
  frames tells: a dead unit refuses it, a living one does not notice.
- A dead plugin gives no state. The last one is kept and renewed after every
  change, with pauses, since the state of some plugins takes long.
- A plugin created anew takes over the node of the one that failed.
- A plugin may play on and still answer nothing. Every request has a limit, 8
  seconds, or 30 for a state and the surface, and says then that the plugin hangs.
  The plugin stays ready, because silencing one that plays would be the worse
  fault. What waited behind the request is not done later.
- macOS has a limit of its own: it ends a plugin that does not come back from a
  call for 10 seconds, and gives an empty state. The host must not take the state
  it kept before for the answer.
- A plugin may report a value that is no number, or swap its whole list of
  parameters. The first must not end the app, the second is news for it.

## What the tests found

- macOS holds all audio units of version 2 in one process, which ends with the
  last of them. A load right after that met the ending process and failed. The
  host tries again.
- Loading needs a main thread that runs its loop. An offline render on the main
  thread therefore learns of a crash late; it belongs beside it.

## Open Points

- VST3 on Windows, effects, and the tempo of the transport for the plugins.
- Plugins of other makers and real devices are checked by hand.
