// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:typed_data';

import 'package:aud_audio_graph/aud_audio_graph.dart';

import 'aud_hosted_plugin_status.dart';
import 'aud_hosted_plugin_stub.dart'
    if (dart.library.ffi) 'aud_hosted_plugin_native.dart'
    as platform;
import 'aud_plugin_exception.dart';
import 'aud_plugin_info.dart';
import 'aud_plugin_param.dart';

// #############################################################################
/// A plugin that is loaded, with the node that plays it.
///
/// The plugin lives outside its node: loading, saving and showing it never
/// hold up the graph. An audio unit runs in a process of its own, a VST3 in the
/// one of the app, so **a VST3 that crashes ends the app**. Else, when a plugin
/// fails, its node is silent, everything else plays on, and [statusChanges]
/// says so within a second. It does not come back by itself; an app creates it
/// anew with [lastState] and may keep the [node]:
///
/// ```dart
/// if (plugin.status == AudHostedPluginStatus.failed) {
///   final again = AudHostedPlugin.create(
///     graph,
///     plugin.info,
///     node: plugin.node,
///     state: plugin.lastState,
///   );
///   await plugin.dispose();
/// }
/// ```
///
/// All audio units of one kind share a process, and so do all of version 2:
/// they fail together. All VST3 plugins share a thread for everything but their
/// sound: one that hangs there holds up the requests to the others.
///
/// What an app asks a plugin for has an answer after 8 seconds at the latest,
/// after 30 for [restoreState] and [showSurface]. A plugin that takes longer
/// throws an [AudPluginException] with [AudPluginError.hangs] and stays
/// [AudHostedPluginStatus.ready]: it may still play, and it may answer the next
/// time. macOS ends a plugin that does not come back from a single call for 10
/// seconds; it has failed then. Windows does not. [lastState] can be read all
/// the while.
///
/// An offline render waits for a plugin up to five seconds a block instead of
/// a part of one. Run it beside the main thread: the system tells there that
/// a plugin ended.
abstract interface class AudHostedPlugin {
  /// Starts to load [info] for [graph] and returns at once: the [node] exists
  /// and is silent until the plugin is [ready]. Connect it in a transaction
  /// like any other node.
  ///
  /// - [name] the name of the node, see [AudGraph.createNode]
  /// - [state] what [saveState] or [lastState] gave; throws an
  ///   [AudPluginException] with [AudPluginError.state] when another plugin
  ///   wrote it
  /// - [node] an existing `aud.host.plugin` node to play the plugin, e.g. of a
  ///   plugin that failed or of a document; without it a new one is created
  static AudHostedPlugin create(
    AudGraph graph,
    AudPluginInfo info, {
    String? name,
    Uint8List? state,
    AudNode? node,
  }) =>
      platform.createPlugin(graph, info, name: name, state: state, node: node);

  /// What the plugin was created from.
  AudPluginInfo get info;

  /// The node that plays the plugin.
  AudNode get node;

  // ...........................................................................
  /// What the plugin is doing.
  AudHostedPluginStatus get status;

  /// The changes of [status].
  Stream<AudHostedPluginStatus> get statusChanges;

  /// Completes when the plugin plays, or with an [AudPluginException] when it
  /// does not load. There is no limit on the time: macOS may be asking the
  /// person for a permission.
  Future<void> get ready;

  /// Why the plugin was refused or failed, or null.
  AudPluginException? get error;

  /// The latency the plugin reports, in frames; the host adds none, and the
  /// graph does not make up for it. An app may show it. 0 until the plugin is
  /// ready.
  int get latencyFrames;

  /// The blocks in which the plugin was not done in time and its node silent.
  /// All plugins of a graph together may take half of a block.
  int get lateBlocks;

  // ...........................................................................
  // State

  /// The state of the plugin, with the name of the plugin in front.
  Future<Uint8List> saveState();

  /// Sets the state that [saveState] gave; throws an [AudPluginException] with
  /// [AudPluginError.state] when another plugin wrote it, or none.
  Future<void> restoreState(Uint8List state);

  /// Tells that the plugin announced a change of its state, e.g. after the
  /// person used its surface. A parameter that moves is told by
  /// [paramChanges] only.
  Stream<void> get stateChanges;

  /// The last state known, also after the plugin failed; null before the
  /// first one. It follows a change after a second or a little more.
  Uint8List? get lastState;

  // ...........................................................................
  // Parameters

  /// The number of parameters on a [page] at most.
  static const int pageSize = 64;

  /// The number of pages the parameters fill; 0 for a plugin without any.
  Future<int> get pageCount;

  /// The parameters of the page [index], counted from 0.
  Future<List<AudPluginParam>> page(int index);

  /// Sets the parameter [id] to a place from 0 to 1. Throws an
  /// [AudPluginException] with [AudPluginError.param] for an unknown one.
  Future<void> setParam(String id, double position);

  /// The parameters that changed otherwise than by [setParam]: in the surface
  /// or by the plugin itself, at most ten times a second each.
  Stream<AudPluginParam> get paramChanges;

  /// Tells that the plugin has another list of parameters, e.g. after a change
  /// of its sound. The pages read before are void: read them again.
  Stream<void> get paramListChanges;

  // ...........................................................................
  // Surface

  /// Whether the plugin has a surface; false until it is ready.
  bool get hasSurface;

  /// Shows the surface, as a sheet on iPhone and iPad and in a window on a Mac
  /// and on Windows; brings it to the front when it is there already. One that
  /// comes too late is not shown.
  ///
  /// - [title] stands above it, e.g. what the plugin plays, to tell two
  ///   windows of one plugin apart; the name of the plugin without it. A
  ///   surface that is there takes the new one
  Future<void> showSurface({String? title});

  /// Closes the surface.
  Future<void> closeSurface();

  /// Whether the surface is there, also when the person closes it.
  Stream<bool> get surfaceChanges;

  // ...........................................................................
  /// Closes the plugin and its surface. Remove the node from the graph first,
  /// or give it to another plugin; otherwise it stays and is silent.
  Future<void> dispose();
}
