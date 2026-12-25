// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The surface of the test unit: one button, which changes the state, and
// the number of its presses. Also the factory of the extension.

import AudioToolbox
import CoreAudioKit

#if os(macOS)
  import AppKit
  typealias TestButton = NSButton
#else
  import UIKit
#endif

@objc(TestUnitViewController)
public final class TestUnitViewController: AUViewController, AUAudioUnitFactory {
  private var unit: TestUnit?
  private var watch: NSKeyValueObservation?

  public func createAudioUnit(with description: AudioComponentDescription) throws -> AUAudioUnit {
    let unit = try TestUnit(componentDescription: description, options: [])
    DispatchQueue.main.async {
      self.unit = unit
      self.watch = unit.observe(\.presses, options: [.initial]) { [weak self] unit, _ in
        DispatchQueue.main.async { self?.show(unit.presses) }
      }
    }
    return unit
  }

  #if os(macOS)
    private let button = NSButton(title: "Presses: 0", target: nil, action: nil)

    public override func loadView() {
      view = NSView(frame: NSRect(x: 0, y: 0, width: 320, height: 160))
      preferredContentSize = NSSize(width: 320, height: 160)
      button.target = self
      button.action = #selector(pressed)
      button.frame = NSRect(x: 60, y: 60, width: 200, height: 40)
      view.addSubview(button)
    }

    private func show(_ presses: Int) {
      _ = view
      button.title = "Presses: \(presses)"
    }
  #else
    private let button = UIButton(type: .system)

    public override func viewDidLoad() {
      super.viewDidLoad()
      preferredContentSize = CGSize(width: 320, height: 160)
      view.backgroundColor = .systemBackground
      button.titleLabel?.font = .systemFont(ofSize: 24)
      button.addTarget(self, action: #selector(pressed), for: .touchUpInside)
      button.frame = view.bounds
      button.autoresizingMask = [.flexibleWidth, .flexibleHeight]
      view.addSubview(button)
    }

    private func show(_ presses: Int) {
      loadViewIfNeeded()
      button.setTitle("Presses: \(presses)", for: .normal)
    }
  #endif

  @objc private func pressed() { unit?.press() }
}
