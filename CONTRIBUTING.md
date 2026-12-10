# Contributing to Sector Workstation

Thank you for your interest in contributing to **Sector Workstation**!

## Getting Started

1. Read [AGENTS.md](AGENTS.md) and [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) to understand the threading model, real-time audio constraints, and subsystem boundaries.
2. Build and verify locally on macOS (13.0+, Apple Silicon or Intel with Xcode Command Line Tools, CMake 3.22+, and Ninja):

```bash
cmake -B build -G Ninja
cmake --build build --target SectorSmokeTest SectorIntegrationTest SectorWorkstation -j $(sysctl -n hw.ncpu)
./build/SectorSmokeTest
./build/SectorIntegrationTest
```

## Engineering Guidelines

- **Real-Time Audio Safety:** Zero heap allocations, locks, or I/O on the real-time audio thread (`AudioEngine::audioDeviceIOCallbackWithContext`, `StripAudioProcessor::processBlock`, `LooperEngine::processBlock`) or inside CoreMIDI `MidiControllerProfile::decodeMidiMessage`.
- **Single-Producer Single-Consumer Queues:** Keep every `LockFreeFifo` strictly SPSC.
- **UI Assets:** `ui/index.html`, `ui/styles.css`, and `ui/app.js` are embedded via `SectorWorkstationUiAssets` (`BinaryData`). Always rebuild `SectorWorkstation` after modifying UI files.
- **Documentation:** Update the relevant markdown files in `docs/` when adding or changing subsystems.
- **Testing:** Keep `SectorSmokeTest` fast and deterministic, and add headless controller/config coverage to `tests/integration_test.cpp`.

## Pull Requests

1. Fork the repository and create a descriptive branch from `main`.
2. Ensure `SectorSmokeTest`, `SectorIntegrationTest`, and `SectorWorkstation` build cleanly with zero warnings/errors.
3. Open a Pull Request summarizing your changes, hardware tested (if applicable), and test results.

## License

By contributing, you agree that your contributions will be licensed under the **GNU General Public License v3.0** ([LICENSE](LICENSE)), matching the project's license and JUCE 8 open-source licensing.
