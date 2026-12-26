// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// An instrument made to be hosted by a test: a sine per note, 64 frames
// late as its latency says, and a fault per note number. Note 1 ends the
// process, note 2 sleeps two seconds inside the render, note 3 allocates
// 100 MB, note 4 swaps the parameter list for one of three parameters and
// back, note 5 stops everything but the render for 3 s, or 12 s at full
// velocity. 130 parameters in 13 groups: it moves the first by itself every
// second, the second is the level, the third the share of a block that every
// render takes, the last presses the button of the surface. A state of 3 MB
// with the presses of that button in front.

import AVFoundation
import AudioToolbox
import Foundation
import QuartzCore

let testLatencyFrames = 64
let testStateBytes = 3 * 1024 * 1024

// What the render block works on: plain memory, no Swift object.
struct TestVoice {
  var note: Int32 = -1
  var phase: Double = 0
  var step: Double = 0
  var gain: Float = 0  // follows target, so that a note does not click
  var target: Float = 0
}

struct TestKernel {
  var sampleRate: Double = 48000
  var level: Float = 0.5
  var delayAt: Int = 0
  var busy: Float = 0  // the share of a block that every render takes
}

let testVoices = 16

public final class TestUnit: AUAudioUnit {
  private let kernel = UnsafeMutablePointer<TestKernel>.allocate(capacity: 1)
  private let voices = UnsafeMutablePointer<TestVoice>.allocate(capacity: testVoices)
  private let delay = UnsafeMutablePointer<Float>.allocate(capacity: testLatencyFrames)
  private var outputs: AUAudioUnitBusArray!
  private var tree: AUParameterTree!
  private var values = [AUValue](repeating: 0, count: 130)
  private var otherTree: AUParameterTree!
  private var timer: DispatchSourceTimer?

  /// Counts the presses of the button in the surface; part of the state.
  @objc public private(set) dynamic var presses = 0

  public override init(
    componentDescription: AudioComponentDescription,
    options: AudioComponentInstantiationOptions = []
  ) throws {
    kernel.initialize(to: TestKernel())
    voices.initialize(repeating: TestVoice(), count: testVoices)
    delay.initialize(repeating: 0, count: testLatencyFrames)
    try super.init(componentDescription: componentDescription, options: options)
    let format = AVAudioFormat(standardFormatWithSampleRate: 48000, channels: 2)!
    outputs = AUAudioUnitBusArray(
      audioUnit: self, busType: .output, busses: [try AUAudioUnitBus(format: format)])
    makeTree()
    maximumFramesToRender = 4096
    // The parameter it moves by itself, as an LFO of a real one does.
    let timer = DispatchSource.makeTimerSource(queue: .main)
    timer.schedule(deadline: .now() + 1, repeating: 1)
    timer.setEventHandler { [weak self] in
      guard let first = self?.tree.parameter(withAddress: 0), first.maxValue == 1 else { return }
      first.value = first.value >= 1 ? 0 : min(1, first.value + 0.1)
    }
    timer.resume()
    self.timer = timer
  }

  deinit {
    timer?.cancel()
    kernel.deallocate()
    voices.deallocate()
    delay.deallocate()
  }

  private func makeTree() {
    var groups: [AUParameterNode] = []
    for g in 0..<13 {
      var children: [AUParameterNode] = []
      for i in 0..<10 {
        let address = AUParameterAddress(g * 10 + i)
        let p = AUParameterTree.createParameter(
          withIdentifier: "p\(i)", name: "Group \(g + 1) value \(i + 1)", address: address,
          min: 0, max: 1, unit: .generic, unitName: nil,
          flags: [.flag_IsReadable, .flag_IsWritable], valueStrings: nil,
          dependentParameters: nil)
        children.append(p)
      }
      groups.append(
        AUParameterTree.createGroup(
          withIdentifier: "g\(g)", name: "Group \(g + 1)", children: children))
    }
    tree = AUParameterTree.createTree(withChildren: groups)
    tree.implementorValueObserver = { [weak self] p, v in
      self?.values[Int(p.address)] = v
      if p.address == 1 { self?.kernel.pointee.level = v }
      if p.address == 2 { self?.kernel.pointee.busy = v }
      // The last one presses the button of the surface, so that a test can,
      // and comes up again.
      if p.address == 129 && v >= 1 {
        self?.values[129] = 0
        DispatchQueue.main.async { self?.press() }
      }
    }
    tree.implementorValueProvider = { [weak self] p in self?.values[Int(p.address)] ?? 0 }
    tree.implementorStringFromValueCallback = { _, v in
      testStick()
      return String(format: "%.0f %%", (v?.pointee ?? 0) * 100)
    }
    tree.parameter(withAddress: 1)?.value = 0.5
    testFootprint = { [weak self] in
      self?.tree.parameter(withAddress: 127)?.value = AUValue($0 / 10_000)
    }
    // Its addresses are those of others in the first list.
    otherTree = AUParameterTree.createTree(withChildren: (0..<3).map { i in
      AUParameterTree.createParameter(
        withIdentifier: "other\(i)", name: "Other \(i + 1)", address: AUParameterAddress(i),
        min: 0, max: 10, unit: .generic, unitName: nil,
        flags: [.flag_IsReadable, .flag_IsWritable], valueStrings: nil,
        dependentParameters: nil)
    })
    // The second follows the first, so that a host hears of a change.
    otherTree.implementorValueObserver = { [weak other = otherTree] p, v in
      if p.address == 0 {
        DispatchQueue.main.async { other?.parameter(withAddress: 1)?.value = v }
      }
    }
    testSwap = { [weak self] in
      guard let self else { return }
      self.willChangeValue(forKey: "parameterTree")
      swap(&self.tree, &self.otherTree)
      self.didChangeValue(forKey: "parameterTree")
    }
  }

  public override var outputBusses: AUAudioUnitBusArray { outputs }
  public override var parameterTree: AUParameterTree? {
    get { tree }
    set {}
  }
  public override var latency: TimeInterval {
    Double(testLatencyFrames) / outputs[0].format.sampleRate
  }
  public override var supportsUserPresets: Bool { false }

  // ...........................................................................
  // State

  public func press() {
    // A host watches fullState for a change the user made in the surface.
    willChangeValue(forKey: "fullState")
    willChangeValue(forKey: "fullStateForDocument")
    presses += 1
    didChangeValue(forKey: "fullStateForDocument")
    didChangeValue(forKey: "fullState")
  }

  public override var fullState: [String: Any]? {
    get {
      testStick()
      var state = super.fullState ?? [:]
      var data = Data(count: testStateBytes)
      data.withUnsafeMutableBytes { raw in
        raw.storeBytes(of: Int64(presses), as: Int64.self)
        for i in stride(from: 8, to: testStateBytes, by: 1) { raw[i] = UInt8(truncatingIfNeeded: i &* 31) }
      }
      state["test"] = data
      return state
    }
    set {
      testStick()
      super.fullState = newValue
      if let data = newValue?["test"] as? Data, data.count == testStateBytes {
        willChangeValue(forKey: "presses")
        presses = Int(data.withUnsafeBytes { $0.loadUnaligned(as: Int64.self) })
        didChangeValue(forKey: "presses")
      }
    }
  }

  // ...........................................................................
  // Render

  public override func allocateRenderResources() throws {
    try super.allocateRenderResources()
    kernel.pointee.sampleRate = outputs[0].format.sampleRate
    kernel.pointee.delayAt = 0
    voices.update(repeating: TestVoice(), count: testVoices)
    delay.update(repeating: 0, count: testLatencyFrames)
  }

  public override var internalRenderBlock: AUInternalRenderBlock {
    let kernel = self.kernel
    let voices = self.voices
    let delay = self.delay
    return { _, timestamp, frames, _, output, events, _ in
      if kernel.pointee.busy > 0 {
        let block = Double(frames) / kernel.pointee.sampleRate
        let end = CACurrentMediaTime() + block * Double(kernel.pointee.busy)
        while CACurrentMediaTime() < end {}
      }
      let list = UnsafeMutableAudioBufferListPointer(output)
      let start = AUEventSampleTime(timestamp.pointee.mSampleTime)
      var next = events
      var frame = 0
      while frame < Int(frames) {
        // Every event at its frame: render up to it, then take it.
        var end = Int(frames)
        while let event = next {
          let at = event.pointee.head.eventSampleTime
          let offset = max(0, Int(at - start))
          if offset > frame {
            end = min(end, offset)
            break
          }
          if event.pointee.head.eventType == .MIDI {
            let midi = event.pointee.MIDI
            testMidi(kernel, voices, midi.data.0, midi.data.1, midi.data.2)
          } else if event.pointee.head.eventType == .midiEventList {
            // One word per event at most.
            let word = event.pointee.MIDIEventsList.eventList.packet.words.0
            testMidi(
              kernel, voices, UInt8((word >> 16) & 0xff), UInt8((word >> 8) & 0xff),
              UInt8(word & 0xff))
          }
          next = UnsafePointer(event.pointee.head.next)
        }
        for i in frame..<end {
          var sum: Float = 0
          for v in 0..<testVoices where voices[v].note >= 0 {
            voices[v].gain += (voices[v].target - voices[v].gain) * 0.01
            sum += Float(sin(voices[v].phase)) * voices[v].gain
            voices[v].phase += voices[v].step
            if voices[v].target == 0 && voices[v].gain < 0.00001 { voices[v].note = -1 }
          }
          let late = delay[kernel.pointee.delayAt]
          delay[kernel.pointee.delayAt] = sum * kernel.pointee.level
          kernel.pointee.delayAt = (kernel.pointee.delayAt + 1) % testLatencyFrames
          for buffer in list {
            buffer.mData?.assumingMemoryBound(to: Float.self)[i] = late
          }
        }
        frame = end
      }
      return noErr
    }
  }
}

nonisolated(unsafe) private var testTaken: [UnsafeMutableRawPointer] = []
// Writes the memory of the process into parameter 127, as a part of 10,000 MB.
nonisolated(unsafe) private var testFootprint: ((Double) -> Void)?

// Until when whatever a host asks for hangs; the render goes on.
nonisolated(unsafe) private var testStuckUntil = 0.0
private func testStick() {
  let left = testStuckUntil - CACurrentMediaTime()
  if left > 0 { Thread.sleep(forTimeInterval: left) }
}

// Swaps the parameter list. [main]
nonisolated(unsafe) private var testSwap: (() -> Void)?

private func testMegabytes() -> Double {
  var info = task_vm_info_data_t()
  var count = mach_msg_type_number_t(MemoryLayout<task_vm_info_data_t>.size / MemoryLayout<integer_t>.size)
  _ = withUnsafeMutablePointer(to: &info) {
    $0.withMemoryRebound(to: integer_t.self, capacity: Int(count)) {
      task_info(mach_task_self_, task_flavor_t(TASK_VM_INFO), $0, &count)
    }
  }
  return Double(info.phys_footprint) / 1_048_576
}

private func testMidi(
  _ kernel: UnsafeMutablePointer<TestKernel>, _ voices: UnsafeMutablePointer<TestVoice>,
  _ status: UInt8, _ note: UInt8, _ velocity: UInt8
) {
  switch status & 0xf0 {
  case 0x90 where velocity > 0:
    switch note {
    case 1: _exit(1)
    case 2: usleep(2_000_000)
    case 3:
      // Off the render thread. Random bytes, kept for good: equal ones are
      // compressed, and unused ones the compiler leaves out.
      DispatchQueue.global().async {
        let size = 100 * 1024 * 1024
        let memory = UnsafeMutableRawPointer.allocate(byteCount: size, alignment: 16384)
        arc4random_buf(memory, size)
        testTaken.append(memory)
        testFootprint?(testMegabytes())
      }
    case 4: DispatchQueue.main.async { testSwap?() }
    case 5:
      testStuckUntil = CACurrentMediaTime() + (velocity < 127 ? 3 : 12)
      DispatchQueue.main.async { testStick() }
    default:
      for v in 0..<testVoices where voices[v].note < 0 {
        voices[v] = TestVoice(
          note: Int32(note), phase: 0,
          step: 2 * .pi * 440 * pow(2, (Double(note) - 69) / 12) / kernel.pointee.sampleRate,
          gain: 0, target: Float(velocity) / 127 * 0.25)
        break
      }
    }
  case 0x80, 0x90:
    for v in 0..<testVoices where voices[v].note == Int32(note) { voices[v].target = 0 }
  default: break
  }
}
