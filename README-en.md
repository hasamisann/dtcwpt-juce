# DT-CWPT

Dual-Tree Complex Wavelet Packet Transform library for JUCE 8

English | [日本語](README.md)

## Overview

This library is a C++20 JUCE module implementing the Dual-Tree Complex Wavelet Packet Transform (DT-CWPT) of Bayram & Selesnick (2008). It decomposes an audio signal into complex subbands along any valid binary tree topology, processes those subbands through a user callback, and reconstructs the output signal with perfect reconstruction.

The Short-Time Fourier Transform (STFT), widely used in real-time audio effects, uses a fixed window length across all frequencies, so high frequency resolution at low frequencies and high time resolution at high frequencies cannot be achieved simultaneously; frame buffering also introduces window-length-dependent latency. The Constant-Q Transform (CQT) achieves finer low-frequency resolution and finer high-frequency time resolution via a logarithmic (constant-Q) frequency grid, but its band layout is fixed to a logarithmic scale. Moreover, the classical CQT is not invertible, and invertible real-time formulations (such as nonstationary Gabor frames with slicing) add design complexity and require managing delay-vs-resolution trade-offs and blocking artifacts under coefficient modification.

In contrast, DT-CWPT simultaneously provides real-time execution, multiresolution analysis over any valid binary tree topology, direct manipulation of separated magnitude and phase, and perfect reconstruction. Two parallel filter banks (real and imaginary trees) form an approximate Hilbert pair, yielding nearly shift-invariant magnitude and separated phase, while perfect-reconstruction filter banks at every stage guarantee perfect reconstruction for any valid binary tree topology.

| Method | Time-Frequency Tiling | Band Layout Flexibility | Real-Time Perfect Reconstruction and Properties |
|---|---|---|---|
| STFT | Uniform across all frequencies (fixed window) | Fixed linear spacing | Perfect reconstruction via overlap-add (COLA condition), with window-length latency and time-frequency trade-off |
| CQT | High frequency resolution at low frequencies, high time resolution at high frequencies | Fixed logarithmic scale (constant-Q) | Classical CQT is non-invertible; invertible real-time designs require nonstationary Gabor frames or slicing |
| DT-CWPT | Multiresolution according to node depth | Arbitrary valid binary tree topology | Perfect reconstruction via filter banks; approximate Hilbert pair separates magnitude and phase |

With this multiresolution tiling and magnitude/phase separation, DT-CWPT is well suited to real-time cross-synthesis (such as vocoders and spectral morphing) and spectral gating. You can combine the magnitude of one signal with the phase of another, or shape low frequencies finely while preserving high-frequency transients.

## Features and Requirements

#### Key Features

- Arbitrary valid binary tree topologies up to depth 12 (up to 4096 bands for a full packet), including full packet, wavelet tree, and mixed-depth trees
- Perfect reconstruction for any valid topology with automatic inter-band delay compensation before band processing
- Streaming execution independent of host buffer size (work per call scales proportionally with block length; blocks exceeding `maxBlockSize` are split internally into chunks of at most `maxBlockSize`)
- Per-band and cross-band processing via `BandProcessor` and `makeLambdaProcessor()`
- In-place Re/Im to Magnitude/Phase conversion utilities that avoid temporary allocations on the audio thread
- Parallel sidechain analysis synchronized with the main input
- Up-front validation and strong exception safety in `prepareToPlay()` (validation, allocation, or registered `BandProcessor::prepare()` failures preserve the previous prepared state)

#### Requirements

- JUCE: tested against 8.0.18-security (module dependencies: `juce_core` and `juce_audio_basics`)
- C++ standard: C++20 or later (`minimumCppStandard: 20` in `dtcwpt.h`)
- CMake: 3.22 or later (for building unit tests and sample plugins)
- Supported channel counts: any positive channel count (`channelNum >= 1`)
- Audio buffer type: `juce::AudioBuffer<double>`

#### Project Structure

```text
cmake/
└── FindOrFetchJUCE.cmake            <- Shared JUCE discovery / FetchContent helper
dtcwpt/                              <- JUCE module root
├── dtcwpt.h                         <- Master header and JUCE module declaration
├── dtcwpt.cpp                       <- Unity-build compilation unit
├── dtcwpt_processor.h/.ipp          <- Main engine (DTCWPTProcessor)
├── dtcwpt_topology.h/.ipp           <- Immutable Topology value object & BandDescriptor
├── dtcwpt_dual_tree_banks.h/.ipp    <- Dense-indexed analysis and synthesis filter banks
├── dtcwpt_analysis_node.h/.ipp      <- Analysis filter-bank node
├── dtcwpt_synthesis_node.h/.ipp     <- Synthesis filter-bank node
├── dtcwpt_stateful_filter.h/.ipp    <- Stateful FIR filter
├── dtcwpt_delay_buffer.h/.ipp       <- In-place inter-band delay compensation buffer
├── dtcwpt_frequency_mapping.h/.ipp  <- Gray-code frequency mapping API
├── dtcwpt_band_processor.h/.ipp     <- BandProcessor interface and lambda adapter
├── dtcwpt_complex_utils.h/.ipp      <- Re/Im and Magnitude/Phase conversions
├── dtcwpt_filter_structs.h          <- Filter coefficient view structure
└── dtcwpt_filter_coeffs.h           <- constexpr CDF 9/7 and Kingsbury Q-shift coefficients
sample_plugins/                      <- Sample JUCE plugins (Morph, Gate, common)
tests/                               <- Core spec tests, plugin spec tests, and benchmarks (optional)
```

## Integration

#### CMake

Enable C++20 in `CMakeLists.txt`, register `dtcwpt/` as a JUCE module, and link it to your target.

```cmake
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

juce_add_module("path/to/dtcwpt")
target_link_libraries(MyTarget PRIVATE dtcwpt)
```

#### Projucer

Drag the `dtcwpt/` folder into the Modules section of your Projucer project and set the project's C++ Language Standard to C++20 or later.

#### Including the Header

Include the master header in your source files. `dtcwpt.h` pulls in all public API headers.

```cpp
#include <dtcwpt/dtcwpt.h>
```

## Quick Start

#### Minimal Pass-Through

Without a registered `BandProcessor`, `DTCWPTProcessor` operates as a perfect-reconstruction pass-through from analysis to synthesis.

```cpp
#include <dtcwpt/dtcwpt.h>

dtcwpt::DTCWPTProcessor processor;

const dtcwpt::Topology topology = dtcwpt::Topology::fullPacket(3);
// Or construct explicitly from leaf paths:
// const auto topology = dtcwpt::Topology::fromPaths({"LLL", "LLH", "LHL", "LHH", "HLL", "HLH", "HHL", "HHH"});

processor.prepareToPlay(sampleRate, maxBlockSize, topology, numChannels);

// Latency in samples to report to the host for delay compensation
int latency = processor.getLatency();

// Process audio block in place
processor.processBlock(doubleBuffer);
```

#### Subband Processing with a Lambda and Polar Conversion

For simple per-band processing, use `makeLambdaProcessor()`. Both `complexToMagPhase()` and `magPhaseToComplex()` support in-place operation (passing the same pointers for input and output), avoiding temporary allocations on the audio thread.

```cpp
processor.setBandProcessor(dtcwpt::makeLambdaProcessor(
    [](int /*bandIndex*/, double* re, double* im, size_t n) {
        // In-place conversion: re becomes magnitude, im becomes phase
        dtcwpt::complexToMagPhase(re, im, re, im, n);

        for (size_t i = 0; i < n; ++i) {
            if (re[i] < 0.01) {
                re[i] = 0.0;
            }
        }

        // In-place inverse conversion: magnitude -> re, phase -> im
        dtcwpt::magPhaseToComplex(re, im, re, im, n);
    }
));
```

#### Converting Between float and double in a JUCE Plugin

This library processes `juce::AudioBuffer<double>`. When calling it from the standard `float` overload of `juce::AudioProcessor::processBlock()`, pre-allocate a `juce::AudioBuffer<double>` in `prepareToPlay()` for `preparedChannels` and `maxBlockSize`, and chunk the conversion in slices of at most `maxBlockSize` so oversized host blocks stay within bounds (note that JUCE's external-pointer `AudioBuffer` view allocates on the heap for 32 or more channels; for 32 or more channels, pass a pre-allocated multi-channel `juce::AudioBuffer<double>` directly).

```cpp
// Pre-allocate in prepareToPlay():
// doubleBuffer.setSize(preparedChannels, maxBlockSize);

const int numChannels = std::min(floatBuffer.getNumChannels(), preparedChannels);
const int totalSamples = floatBuffer.getNumSamples();

for (int offset = 0; offset < totalSamples; offset += maxBlockSize) {
    const int chunk = std::min(maxBlockSize, totalSamples - offset);

    for (int ch = 0; ch < numChannels; ++ch) {
        const float* src = floatBuffer.getReadPointer(ch) + offset;
        double* dst = doubleBuffer.getWritePointer(ch);
        for (int i = 0; i < chunk; ++i) {
            dst[i] = static_cast<double>(src[i]);
        }
    }

    juce::AudioBuffer<double> blockView(doubleBuffer.getArrayOfWritePointers(),
                                        numChannels, chunk);
    processor.processBlock(blockView);

    for (int ch = 0; ch < numChannels; ++ch) {
        const double* src = doubleBuffer.getReadPointer(ch);
        float* dst = floatBuffer.getWritePointer(ch) + offset;
        for (int i = 0; i < chunk; ++i) {
            dst[i] = static_cast<float>(src[i]);
        }
    }
}
```

## Topology and Frequency Mapping

#### Valid Topology Rules and Validation

A tree topology is represented by the immutable value object `dtcwpt::Topology`. Construct one from leaf path strings of `'L'` (low-pass) and `'H'` (high-pass) using `Topology::fromPaths()`, `Topology::tryFromPaths()`, `Topology::fullPacket()`, or `Topology::waveletTree()`. Each string's length is the node's depth; the maximum allowed depth is controlled by `maxDepth` (default `Topology::kMaxDepth = 12`, valid range `1` to `12`, up to 4096 bands for a full packet).

A valid topology must be the complete leaf set of a full binary tree where every internal node has both an `L` child and an `H` child and leaf nodes have no children. If any of the following hold, `Topology::fromPaths()` throws `std::invalid_argument` and `Topology::tryFromPaths()` returns `std::nullopt`:

1. The path list is empty
2. Any path is empty or contains characters other than `'L'` and `'H'`
3. Duplicate paths exist
4. One path is an ancestor (prefix) of another path
5. Any internal node is missing either its `L` or `H` child
6. `maxDepth` is outside `1` to `12`, or the deepest path exceeds `maxDepth`

Valid topology examples:

```text
Depth-2 full packet:  {"LL", "LH", "HL", "HH"}
Mixed-depth tree:     {"L", "HL", "HH"}
Depth-3 wavelet tree: {"LLL", "LLH", "LH", "H"}
```

Invalid topology examples:

```text
Missing sibling:   {"L", "HL"}               // H is missing HH
Ancestor overlap:  {"L", "LL", "LH", "H"}    // L is both a leaf and an internal node
Incomplete leaves: {"LL", "H"}               // L is missing LH
```

#### Band Descriptors

A validated `Topology` stores per-band metadata as dense `BandDescriptor` entries in caller-specified order (`0..numBands()-1`). Inside `BandProcessor::processAllBands()`, `BandData::descriptors` (`std::span<const BandDescriptor>`) exposes each band's depth, decimation stride, normalized frequency range, frequency-order index, and lowest/highest edge flags directly with zero string parsing.

#### Path Strings and Frequency Order (Gray-Code Order)

Lexicographical order of path strings does not match frequency order. Because 2:1 decimation after a high-pass filter inverts the subband spectrum, passing through `H` swaps the lower and upper halves of all descendant branches. Walking from the root with an inversion flag starting off, `L` selects the lower half and `H` the upper half when not inverted, whereas `L` selects the upper half and `H` the lower half when inverted; each `H` toggles the flag.

For a depth-3 full packet at 48 kHz (3 kHz per band), the bands ordered from lowest to highest frequency are:

| Frequency Band | 0-3 kHz | 3-6 kHz | 6-9 kHz | 9-12 kHz | 12-15 kHz | 15-18 kHz | 18-21 kHz | 21-24 kHz |
|---|---|---|---|---|---|---|---|---|
| Path | `LLL` | `LLH` | `LHH` | `LHL` | `HHL` | `HHH` | `HLH` | `HLL` |

The highest band is `HLL`, not `HHH`. Instead of computing frequencies manually from path strings, use the frequency mapping API or `BandDescriptor`:

```cpp
// Normalized frequency range (0.0 = DC, 1.0 = Nyquist)
dtcwpt::NormalizedFrequencyRange r = dtcwpt::getNormalizedFrequencyRange("HLL"); // {0.875, 1.0}

// Frequency-order index within the same depth (0 = lowest band)
std::uint64_t idx = dtcwpt::getFrequencyOrderIndex("HLL"); // 7

// Sort paths by frequency (pass true as second argument for descending order)
std::vector<std::string> paths = {"HLL", "LLL", "LLH"};
dtcwpt::sortPathsByFrequency(paths, /*descending=*/false);

// After prepareToPlay(): normalized frequency range per destination in band-index order
auto ranges = processor.getDestinationFrequencyRanges();
```

## Subband Processing and Sidechain

#### Processing Pipeline

`DTCWPTProcessor` processes audio through four fixed stages. Delay compensation equalizes the total analysis-plus-synthesis path delay across leaves of different depths so perfect reconstruction holds (this differs from analysis-only group delay; per-coefficient causal timestamps follow `BandData::inputStartSample` and `BandDescriptor::stride`).

```text
Input -> [Analysis] -> [Delay Compensation] -> [Band Processing] -> [Synthesis] -> Output
```

1. Analysis: Decomposes the input into destination subbands through the dual-tree (Re/Im) filter banks.
2. Delay Compensation: Automatically aligns every subband to the longest filter path delay.
3. Band Processing: Invokes the registered `BandProcessor` (pass-through when none is set).
4. Synthesis: Reconstructs the signal from the processed subbands and averages the Re and Im tree outputs.

#### Implementing BandProcessor

Subclass `dtcwpt::BandProcessor` and transfer ownership via `setBandProcessor()`. For simple band-independent processing, override `processBand()` or use `makeLambdaProcessor()`. For cross-band, cross-channel, or sidechain processing, override `processAllBands()`.

- `prepare(sampleRate, maxSamplesPerBand, numBands, numChannels)`: Called during `DTCWPTProcessor::prepareToPlay()`, or immediately when `setBandProcessor()` is called on an already-prepared processor. Allocate working buffers here.
- `processAllBands(BandData& data)`: Override for cross-band, cross-channel, or sidechain processing. The default implementation iterates over all channels and bands and calls `processBand()`.
- `processBand(bandIndex, re, im, numSamples)`: Override for independent per-band processing (default is a no-op).
- `reset()`: Clears internal state on playback restart or when `DTCWPTProcessor::reset()` is called.

Because `processAllBands()` and `processBand()` run on the audio thread, they must be real-time safe (no heap allocations, locks, or syscalls). Because the engine streams sample by sample, `numSamples` for each band varies with band depth and stream position and may be `0` on a given callback.

#### Sidechain Input

Pass a sidechain buffer alongside the main buffer to the 2-argument `processBlock()` overload to analyze both signals in parallel per subband. Oversized blocks exceeding `maxBlockSize` are chunked synchronously for both main and sidechain inputs:

```cpp
processor.processBlock(mainBuffer, &sidechainBuffer);
```

If `sidechain` is `nullptr`, has 0 channels, or has a different sample count from `mainBuffer`, sidechain processing is disabled for that block without throwing. Sidechain channel count is automatically adjusted to match the main input (duplicating the last channel if fewer, truncating if more), and decimation phase is automatically realigned to the main stream after gaps without sidechain input.

Inside `BandProcessor::processAllBands()`, check `BandData::hasSidechain` before reading `sidechainBands`:

```cpp
void processAllBands(dtcwpt::BandData& data) override {
    if (!data.hasSidechain) {
        return;
    }

    for (int ch = 0; ch < data.numChannels; ++ch) {
        for (int b = 0; b < data.numBands; ++b) {
            auto& main = data.bands[ch][b];
            auto& sc = data.sidechainBands[ch][b];
            // Process using main.re, main.im and sc.re, sc.im (length main.numSamples)
        }
    }
}
```

## API Reference

All symbols are defined in `namespace dtcwpt`.

#### DTCWPTProcessor

Main processing engine (non-copyable and non-movable).

```cpp
void prepareToPlay(double sampleRate, int maxBlockSize,
                   const Topology& topology, int channelNum);
void processBlock(juce::AudioBuffer<double>& buffer) noexcept;
void processBlock(juce::AudioBuffer<double>& buffer,
                  const juce::AudioBuffer<double>* sidechain) noexcept;
int getLatency() const noexcept;
int getTailLengthSamples() const noexcept;
const Topology& getTopology() const noexcept;
std::vector<NormalizedFrequencyRange> getDestinationFrequencyRanges() const;
void reset() noexcept;
void setBandProcessor(std::unique_ptr<BandProcessor> processor);
```

- `prepareToPlay()`: Requires a finite positive `sampleRate`, `maxBlockSize > 0`, `channelNum > 0`, and a non-empty valid `topology`. On validation, allocation, or registered `BandProcessor::prepare()` failure, throws without modifying existing prepared state (preserving a registered `BandProcessor`'s own prior state requires that custom `BandProcessor::prepare()` implementations also provide strong exception safety).
- `processBlock()`: Streams arbitrary block lengths. Blocks larger than `maxBlockSize` are chunked internally into slices of at most `maxBlockSize`. Passing a non-null `sidechain` with at least 1 channel and the same sample count as `buffer` to the 2-argument overload processes main and sidechain chunks synchronously even for oversized blocks.
- `getLatency()`: Returns the maximum filter-path delay of the topology in samples, independent of host `maxBlockSize`.
- `getTailLengthSamples()`: Returns the filter-bank tail length in samples.
- `getTopology()`: Returns a const reference to the currently prepared `Topology`.
- `getDestinationFrequencyRanges()`: Returns normalized frequency ranges in `Topology::bands()` order. Allocates memory; do not call on the audio thread.
- `reset()`: Zero-initializes all streaming state without allocating and calls `BandProcessor::reset()` if registered. Do not call concurrently with audio processing.
- `setBandProcessor()`: Takes ownership of a `BandProcessor`. If already prepared, calls `prepare()` before committing ownership and then calls `reset()`. Call while audio processing is stopped.

#### Topology and Callback Types

```cpp
enum class BranchKind : std::uint8_t { root, lowChild, highChild };

struct InternalNode {
    int depth = 0;
    BranchKind branch = BranchKind::root;
    int parentIndex = -1;
    int lowChildIndex = -1;
    int highChildIndex = -1;
    bool lowIsLeaf = false;
    bool highIsLeaf = false;

    bool operator==(const InternalNode&) const noexcept = default;
};

struct BandDescriptor {
    int depth = 0;
    int stride = 1;
    NormalizedFrequencyRange frequencyRange{};
    std::uint64_t frequencyOrderIndex = 0;
    bool isLowestFrequencyBand = false;
    bool isHighestFrequencyBand = false;
    std::string path;

    bool operator==(const BandDescriptor&) const noexcept;
};

class Topology {
public:
    static constexpr int kMaxDepth = 12;
    static Topology fromPaths(std::span<const std::string> paths, int maxDepth = kMaxDepth);
    static Topology fromPaths(const std::vector<std::string>& paths, int maxDepth = kMaxDepth);
    static Topology fromPaths(std::initializer_list<std::string> paths, int maxDepth = kMaxDepth);
    static std::optional<Topology> tryFromPaths(std::span<const std::string> paths,
                                                int maxDepth = kMaxDepth) noexcept;
    static std::optional<Topology> tryFromPaths(const std::vector<std::string>& paths,
                                                int maxDepth = kMaxDepth) noexcept;
    static std::optional<Topology> tryFromPaths(std::initializer_list<std::string> paths,
                                                int maxDepth = kMaxDepth) noexcept;
    static Topology fullPacket(int depth);
    static Topology waveletTree(int depth);

    std::span<const BandDescriptor> bands() const noexcept;
    std::span<const InternalNode> internalNodes() const noexcept;
    int numBands() const noexcept;
    int numInternalNodes() const noexcept;
    int maxDepth() const noexcept;
    bool empty() const noexcept;
    std::vector<std::string> paths() const;
    bool operator==(const Topology& other) const noexcept;
    bool operator!=(const Topology& other) const noexcept;
};

struct ChannelBandView {
    double* re = nullptr;
    double* im = nullptr;
    size_t numSamples = 0;
};

struct BandData {
    std::vector<std::vector<ChannelBandView>> bands;          // bands[ch][bandIndex]
    std::vector<std::vector<ChannelBandView>> sidechainBands; // valid when hasSidechain == true
    std::uint64_t inputStartSample = 0;                       // start input sample index for this callback
    std::size_t numInputSamples = 0;                          // number of input samples represented
    int numChannels = 0;
    int numBands = 0;
    bool hasSidechain = false;
    std::span<const BandDescriptor> descriptors;              // per-band metadata in band order
};

class BandProcessor {
public:
    virtual ~BandProcessor() = default;
    virtual void prepare(double sampleRate, int maxSamplesPerBand,
                         int numBands, int numChannels) = 0;
    virtual void processAllBands(BandData& data);
    virtual void processBand(int bandIndex, double* re, double* im,
                             size_t numSamples);
    virtual void reset() noexcept = 0;
};

using BandProcessorFunc =
    std::function<void(int bandIndex, double* re, double* im, size_t numSamples)>;
std::unique_ptr<BandProcessor> makeLambdaProcessor(BandProcessorFunc func);
```

In `BandProcessor::prepare()`, `maxSamplesPerBand` is the upper bound on samples delivered to a single band in one `processAllBands()` call (`ceil(maxBlockSize / 2^minDestinationLevel)`). Pointers and `descriptors` inside `BandData` are zero-copy views into the processor's internal buffers.

#### Complex Conversion and Frequency Mapping Utilities

```cpp
void complexToMagPhase(const double* re, const double* im,
                       double* mag, double* phase, size_t n) noexcept;
void magPhaseToComplex(const double* mag, const double* phase,
                       double* re, double* im, size_t n) noexcept;

struct NormalizedFrequencyRange {
    double lo = 0.0; // lower edge (0.0 = DC)
    double hi = 1.0; // upper edge (1.0 = Nyquist)
};

NormalizedFrequencyRange getNormalizedFrequencyRange(std::string_view path) noexcept;
std::uint64_t getFrequencyOrderIndex(std::string_view path) noexcept;
void sortPathsByFrequency(std::vector<std::string>& paths, bool descending = false);
```

`complexToMagPhase()` and `magPhaseToComplex()` support full in-place calls (`re == mag` and `im == phase`). All frequency mapping functions except `sortPathsByFrequency()` are `noexcept` and allocation-free.

`sample_plugins/` contains two JUCE sample plugins (`DtcwptMorph` and `DtcwptGate`) built on top of `dtcwpt` and shared utilities under `sample_plugins/common/`. Plugin state is persisted in a checksummed framed format (`stateVersion = 2`) and intentionally does not load pre-refactor unframed state blobs from v0.1.1 or earlier.

## Testing

A CMake-based specification test suite is provided in `tests/`, separated into `dtcwpt_core_tests` (core DSP specification), `dtcwpt_plugin_tests` (sample plugins and shared real-time primitives), and `dtcwpt_benchmarks` (performance benchmarks). Build and run the test suites with:

```bash
cmake -B build -S tests
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

`cmake/FindOrFetchJUCE.cmake` locates JUCE in the following priority order:

1. System-installed JUCE via CMake `find_package(JUCE)`
2. Local `JUCE` directory at the repository root (e.g., a git submodule)
3. Automatic download of JUCE 8.0.18-security via CMake `FetchContent` if neither is found

## Technical Details and References

#### Theoretical Background

The standard Discrete Wavelet Transform (DWT) recursively splits only the low-pass branch to create a logarithmic frequency tiling, but 2:1 decimation makes it shift-variant: small time shifts in the input cause large changes in the coefficients.

The Dual-Tree Complex Wavelet Transform (DT-CWT) [1] mitigates shift variance by running two parallel filter banks that form an approximate Hilbert pair, yielding nearly shift-invariant magnitudes and separated phase. The Dual-Tree Complex Wavelet Packet Transform (DT-CWPT) [2] generalizes this structure by also recursively splitting high-pass branches, enabling arbitrary frequency tilings beyond a fixed logarithmic layout.

#### Filter Coefficients

The implementation selects filter sets based on tree level and node position. At Level 1, the imaginary tree has a 1-sample delay; at Level >= 2 on L-branches, a half-sample delay difference between the real and imaginary trees produces the approximate 90-degree phase shift required for the Hilbert pair.

| Target Node | Filter Set | Analysis Taps (h0 / h1) | Synthesis Taps (g0 / g1) |
|---|---|---|---|
| Root (`BranchKind::root`, Level 1) | CDF 9/7 biorthogonal (`CDF_RE` / `CDF_IM`) | 10 / 8 | 8 / 10 |
| L-branch (`BranchKind::lowChild`, Level >= 2) | Kingsbury Q-shift (`QSHIFT14_RE` / `QSHIFT14_IM`) | 14 / 14 | 14 / 14 |
| H-branch (`BranchKind::highChild`, Level >= 2) | `PACKET` (identical coefficients to `QSHIFT14_RE`) | 14 / 14 | 14 / 14 |

#### Perfect Reconstruction Conditions

For any valid binary tree topology, each two-channel filter bank satisfies the perfect reconstruction conditions:

$$H_0(z)G_0(z) + H_1(z)G_1(z) = 2z^{-l}$$

$$H_0(-z)G_0(z) + H_1(-z)G_1(z) = 0$$

#### References

1. Selesnick, I. W., Baraniuk, R. G., & Kingsbury, N. G. (2005). The dual-tree complex wavelet transform. IEEE Signal Processing Magazine, 22(6), 123-151. https://doi.org/10.1109/MSP.2005.1550194
2. Bayram, I., & Selesnick, I. W. (2008). On the dual-tree complex wavelet packet and M-band transforms. IEEE Transactions on Signal Processing, 56(6), 2298-2310. https://doi.org/10.1109/TSP.2007.916129

#### License

MIT License. See [LICENSE](LICENSE) for details.
