# DT-CWPT

Dual-Tree Complex Wavelet Packet Transform library for JUCE 8

English | [日本語](README.md)

## Overview

This library is a C++20 JUCE module implementing the Dual-Tree Complex Wavelet Packet Transform (DT-CWPT) of Bayram & Selesnick (2008). It decomposes an audio signal into complex subbands along any valid binary tree topology, processes those subbands through a user callback, and reconstructs the output signal with perfect reconstruction.

The Short-Time Fourier Transform (STFT), widely used in real-time audio effects, uses a fixed window length across all frequencies, so high frequency resolution at low frequencies and high time resolution at high frequencies cannot be achieved simultaneously. The Constant-Q Transform (CQT) achieves finer low-frequency resolution and finer high-frequency time resolution via a logarithmic (constant-Q) frequency grid, but its band layout is fixed to a logarithmic scale. Moreover, the classical CQT is not invertible, and invertible real-time formulations (such as nonstationary Gabor frames with slicing) add design complexity and require managing delay-vs-resolution trade-offs and blocking artifacts under coefficient modification.

In contrast, DT-CWPT simultaneously provides real-time execution, multiresolution analysis over any valid binary tree topology, direct manipulation of separated magnitude and phase, and perfect reconstruction. Two parallel filter banks (real and imaginary trees) form an approximate Hilbert pair, yielding nearly shift-invariant magnitude and separated phase, while perfect-reconstruction filter banks at every stage guarantee perfect reconstruction for any valid binary tree topology.

| Method | Time-Frequency Tiling | Band Layout Flexibility | Real-Time Perfect Reconstruction and Properties |
|---|---|---|---|
| STFT | Uniform across all frequencies (fixed window) | Fixed linear spacing | Perfect reconstruction via overlap-add (COLA condition), with a uniform time-frequency trade-off across all bands |
| CQT | High frequency resolution at low frequencies, high time resolution at high frequencies | Fixed logarithmic scale (constant-Q) | Classical CQT is non-invertible; invertible real-time designs require nonstationary Gabor frames or slicing |
| DT-CWPT | Multiresolution according to node depth | Arbitrary valid binary tree topology | Perfect reconstruction via filter banks; approximate Hilbert pair separates magnitude and phase |

With this multiresolution tiling and magnitude/phase separation, DT-CWPT is well suited to real-time cross-synthesis (such as vocoders and spectral morphing) and spectral gating. You can combine the magnitude of one signal with the phase of another, or shape low frequencies finely while preserving high-frequency transients.

## Features and Requirements

#### Key Features

- Arbitrary valid binary tree topologies up to depth 12 (up to 4096 bands for a full packet), including full packet, octave-band, and mixed-depth trees
- Perfect reconstruction for any valid topology with automatic inter-band delay compensation before band processing
- Streaming execution independent of host buffer size (blocks exceeding `maxBlockSize` are split internally into chunks of at most `maxBlockSize`)
- Per-band and cross-band processing via `BandProcessor` and `makeLambdaProcessor()`
- In-place Re/Im to Magnitude/Phase conversion utilities that avoid temporary allocations on the audio thread
- Parallel sidechain analysis synchronized with the main input
- Up-front validation and strong exception safety in `prepareToPlay()` (validation, allocation, or registered `BandProcessor::prepare()` failures preserve the previous prepared state)

#### Requirements

- JUCE: tested against 8.0.18-security (module dependencies: `juce_core` and `juce_audio_basics`)
- C++ standard: C++20 or later (`minimumCppStandard: 20` in `dtcwpt.h`)
- Target platforms: 64-bit only (compilation fails where `std::size_t` is narrower than 64 bits)
- CMake: 3.22 or later (for building unit tests and benchmarks)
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
├── dtcwpt_topology.h/.ipp           <- Immutable frequency-ordered Topology & BandDescriptor
├── dtcwpt_filter_bank_plan.h/.ipp   <- Internal filter-bank execution plan from Topology
├── dtcwpt_dual_tree_banks.h/.ipp    <- Dense-indexed analysis and synthesis filter banks
├── dtcwpt_analysis_node.h/.ipp      <- Analysis filter-bank node
├── dtcwpt_synthesis_node.h/.ipp     <- Synthesis filter-bank node
├── dtcwpt_stateful_filter.h/.ipp    <- Stateful FIR filter
├── dtcwpt_delay_buffer.h/.ipp       <- In-place inter-band delay compensation buffer
├── dtcwpt_band_processor.h/.ipp     <- BandProcessor interface and lambda adapter
├── dtcwpt_complex_utils.h/.ipp      <- Re/Im and Magnitude/Phase conversions
├── dtcwpt_filter_structs.h          <- Filter coefficient view structure
└── dtcwpt_filter_coeffs.h           <- constexpr CDF 9/7 and Kingsbury Q-shift coefficients
tests/                               <- Core spec tests and benchmarks (optional)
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
// Or construct explicitly from low-to-high band depths:
// const auto topology = dtcwpt::Topology::fromBandDepths({3, 3, 2, 1});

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

This library processes `juce::AudioBuffer<double>`. When calling it from the standard `float` overload of `juce::AudioProcessor::processBlock()`, pre-allocate a `juce::AudioBuffer<double>` in `prepareToPlay()` for `preparedChannels` and `maxBlockSize`, and chunk the conversion in slices of at most `maxBlockSize` so oversized host blocks stay within bounds. Before converting each chunk, update the logical view inside the pre-allocated capacity with `setSize(numChannels, chunk, false, false, true)` and pass `doubleBuffer` directly; this avoids heap allocations even for 32 or more channels.

```cpp
// Pre-allocate in prepareToPlay():
// doubleBuffer.setSize(preparedChannels, maxBlockSize);

const int numChannels = std::min(floatBuffer.getNumChannels(), preparedChannels);
const int totalSamples = floatBuffer.getNumSamples();

for (int offset = 0; offset < totalSamples; offset += maxBlockSize) {
    const int chunk = std::min(maxBlockSize, totalSamples - offset);
    doubleBuffer.setSize(numChannels, chunk, false, false, true);

    for (int ch = 0; ch < numChannels; ++ch) {
        const float* src = floatBuffer.getReadPointer(ch) + offset;
        double* dst = doubleBuffer.getWritePointer(ch);
        for (int i = 0; i < chunk; ++i) {
            dst[i] = static_cast<double>(src[i]);
        }
    }

    processor.processBlock(doubleBuffer);

    for (int ch = 0; ch < numChannels; ++ch) {
        const double* src = doubleBuffer.getReadPointer(ch);
        float* dst = floatBuffer.getWritePointer(ch) + offset;
        for (int i = 0; i < chunk; ++i) {
            dst[i] = static_cast<float>(src[i]);
        }
    }
}
```

## Topology and Band Layout

#### Valid Topology Rules and Construction

A frequency partition is represented by the immutable value object `dtcwpt::Topology`. Each band covers a dyadic subinterval of `[0, 1]` (DC to Nyquist) with no gaps or overlaps, and band indices are always ordered from lowest to highest frequency (`0` is the lowest band and `numBands() - 1` is the highest band). Spectral inversion from 2:1 decimation after high-pass filtering and internal filter-bank wiring are handled automatically, so callers never manage filter paths.

A default-constructed `Topology` represents a depth-1 two-band split (`{1, 1}`); empty or invalid topologies are unrepresentable. Construct or transform topologies with:

- `Topology::fullPacket(depth)`: uniform full-packet split at `depth` (`1` to `12`, $2^{\text{depth}}$ bands)
- `Topology::octaveBand(depth)`: recursive low-frequency octave split with depths `{depth, depth, depth - 1, ..., 1}` (`depth + 1` bands)
- `Topology::fromBandDepths(depthsLowToHigh)` / `Topology::tryFromBandDepths(depthsLowToHigh)`: construct from a low-to-high sequence of band depths
- `withBandSplit(bandIndex)`: returns a new `Topology` with the specified band split into lower and upper halves (`std::nullopt` if out of range or already at depth 12)
- `withBandsMerged(target)`: returns a new `Topology` merging all bands contained in `target` into a single band (`std::nullopt` if `target.depth == 0`, `target` is already a band, or no bands match)

A band-depth sequence is valid if and only if every depth `d` is in `1` to `12`, the length is in `2` to `4096`, each band's width $2^{12 - d}$ (in units of $2^{-12}$) aligns to a multiple of itself as cumulative positions advance from `0`, and the total width equals `4096`. Otherwise, `fromBandDepths()` throws `std::invalid_argument` and `tryFromBandDepths()` returns `std::nullopt`.

Valid band-depth examples:

```text
Depth-2 full packet:  {2, 2, 2, 2}      // fullPacket(2)
Mixed-depth tree:     {1, 2, 2}         // [0, 1/2), [1/2, 3/4), [3/4, 1)
Depth-3 octave bands: {3, 3, 2, 1}      // octaveBand(3)
```

Invalid band-depth examples:

```text
Too few bands:       {1}               // total width is less than 4096
Incomplete sum:      {1, 2}            // total width is 3072, not 4096
Dyadic misalignment: {2, 1, 2}         // depth-1 band starts at 1024, not a multiple of 2048
Overflowing sum:     {2, 2, 2, 2, 2}   // total width exceeds 4096
```

Construction and editing example:

```cpp
const auto uniform = dtcwpt::Topology::fullPacket(3);
const auto octaves = dtcwpt::Topology::octaveBand(6);
const auto custom = dtcwpt::Topology::fromBandDepths({3, 3, 2, 1});

const auto refined = custom.withBandSplit(3);                       // split highest band [1/2, 1)
const auto coarse = uniform.withBandsMerged(dtcwpt::BandDescriptor{1, 1}); // merge 4 bands in [1/2, 1)

for (const auto& band : octaves.bands()) {
    const auto range = band.frequencyRange();
    // [range.lo * nyquist, range.hi * nyquist], decimation factor band.stride()
}
```

#### Band Descriptors

`BandDescriptor` is a compact value type storing `frequencyIndex` within its depth (`0` = lowest frequency) and `depth`. `isValid()` returns `true` when `depth` is in `0` to `12` and `frequencyIndex` is less than $2^{\text{depth}}$. A default-constructed `BandDescriptor{0, 0}` is a valid depth-`0` value that represents the whole unsplit band (`frequencyRange()` is `{0.0, 1.0}`). The bands held by a `Topology` have `depth` in `1` to `12`. Both `Topology::bands()` and `BandData::descriptors` (`std::span<const BandDescriptor>` passed to `BandProcessor::processAllBands()`) are always ordered from lowest to highest frequency, exposing `stride()`, `frequencyRange()`, `isLowestFrequencyBand()`, `isHighestFrequencyBand()`, `lowerHalf()`, `upperHalf()`, and `contains()` with zero allocations.

#### Topology and Processing Time

The amount of filter computation is not uniform across input samples: with maximum depth $D$, it concentrates on specific sample positions with a period of $2^D$ samples. As a result, when a topology with many nodes, such as a deep full packet, is used for real-time processing with a short block length, a `processBlock()` call may not complete within the duration of its block. Offline processing has no such deadline, so every topology can be used there.

## Subband Processing and Sidechain

#### Processing Pipeline

`DTCWPTProcessor` processes audio through four fixed stages. Delay compensation equalizes the total analysis-plus-synthesis path delay across bands of different depths so perfect reconstruction holds (this differs from analysis-only group delay; per-coefficient causal timestamps follow `BandData::inputStartSample` and `BandDescriptor::stride()`).

```text
Input -> [Analysis] -> [Delay Compensation] -> [Band Processing] -> [Synthesis] -> Output
```

1. Analysis: Decomposes the input into subbands through the dual-tree (Re/Im) filter banks.
2. Delay Compensation: Automatically aligns every subband to the longest filter path delay.
3. Band Processing: Invokes the registered `BandProcessor` (pass-through when none is set).
4. Synthesis: Reconstructs the signal from the processed subbands and averages the Re and Im tree outputs.

#### Implementing BandProcessor

Subclass `dtcwpt::BandProcessor` and transfer ownership via `setBandProcessor()`. For simple band-independent processing, override `processBand()` or use `makeLambdaProcessor()`. For cross-band, cross-channel, or sidechain processing, override `processAllBands()`.

- `prepare(sampleRate, maxSamplesPerBand, numBands, numChannels)`: Called during `DTCWPTProcessor::prepareToPlay()`, or immediately when `setBandProcessor()` is called on an already-prepared processor. Allocate working buffers here.
- `processAllBands(const BandData& data)`: Override for cross-band, cross-channel, or sidechain processing. The default implementation iterates over all channels and bands and calls `processBand()`.
- `processBand(bandIndex, re, im, numSamples)`: Override for independent per-band processing (default is a no-op).
- `reset()`: Clears internal state on playback restart or when `DTCWPTProcessor::reset()` is called.

Because `processAllBands()` and `processBand()` run on the audio thread, they must be real-time safe (no heap allocations, locks, or syscalls). Because the engine streams sample by sample, `numSamples` for each band varies with band depth and stream position and may be `0` on a given callback.

#### Sidechain Input

Pass a sidechain buffer alongside the main buffer to the 2-argument `processBlock()` overload to analyze both signals in parallel per subband. Oversized blocks exceeding `maxBlockSize` are chunked synchronously for both main and sidechain inputs:

```cpp
processor.processBlock(mainBuffer, &sidechainBuffer);
```

If `sidechain` is `nullptr`, has 0 channels, or has a different sample count from `mainBuffer`, sidechain processing is disabled for that block without throwing. Sidechain channel count is automatically adjusted to match the main input (duplicating the last channel if fewer, truncating if more). A block without a valid sidechain is analyzed as sidechain silence, so when the sidechain returns, its subbands equal those obtained by passing silence throughout the gap. Once a sidechain has been supplied, the sidechain analysis keeps running on blocks without a valid sidechain until `reset()` or `prepareToPlay()` is called.

Inside `BandProcessor::processAllBands()`, check `BandData::hasSidechain` before reading `sidechainBands`:

```cpp
void processAllBands(const dtcwpt::BandData& data) override {
    if (!data.hasSidechain) {
        return;
    }

    for (int ch = 0; ch < data.numChannels; ++ch) {
        for (int b = 0; b < data.numBands; ++b) {
            const auto& main = data.bands[ch][b];
            const auto& sc = data.sidechainBands[ch][b];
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
void reset() noexcept;
void setBandProcessor(std::unique_ptr<BandProcessor> processor);
```

- `prepareToPlay()`: Requires a finite positive `sampleRate`, `maxBlockSize > 0`, `channelNum > 0`, and a `topology`. On validation, allocation, or registered `BandProcessor::prepare()` failure, throws without modifying existing prepared state (preserving a registered `BandProcessor`'s own prior state requires that custom `BandProcessor::prepare()` implementations also provide strong exception safety).
- `processBlock()`: Streams arbitrary block lengths. Blocks larger than `maxBlockSize` are chunked internally into slices of at most `maxBlockSize`. Passing a non-null `sidechain` with at least 1 channel and the same sample count as `buffer` to the 2-argument overload processes main and sidechain chunks synchronously even for oversized blocks. While it runs, `juce::ScopedNoDenormals` disables denormal arithmetic, and `BandProcessor` callbacks are called in that state. The caller's floating-point mode is restored on return.
- `getLatency()`: Returns the maximum filter-path delay of the topology in samples, independent of host `maxBlockSize`.
- `getTailLengthSamples()`: Returns the filter-bank tail length in samples. The output is zero once more than `getLatency() + getTailLengthSamples()` samples have passed since the last non-zero input sample. This value covers band processing that applies only a linear combination of the real and imaginary parts at the same position in the same band, such as gain or phase rotation. Processing that keeps past samples, or that writes one band's samples into another band, can make the output last longer.
- `getTopology()`: Returns a const reference to the currently prepared `Topology`.
- `reset()`: Zero-initializes all streaming state without allocating and calls `BandProcessor::reset()` if registered. Do not call concurrently with audio processing.
- `setBandProcessor()`: Takes ownership of a `BandProcessor`. If already prepared, calls `prepare()` before committing ownership and then calls `reset()`. Call while audio processing is stopped.

#### Topology and Callback Types

```cpp
struct NormalizedFrequencyRange {
    double lo = 0.0; // lower edge (0.0 = DC)
    double hi = 0.0; // upper edge (1.0 = Nyquist)

    constexpr bool operator==(const NormalizedFrequencyRange& other) const noexcept;
};

struct BandDescriptor {
    static constexpr int kMaxDepth = 12;

    std::uint16_t frequencyIndex = 0; // low-to-high index within depth (0 = lowest)
    std::uint8_t depth = 0;           // split depth (0..12 for isValid(), 1..12 for Topology bands)

    constexpr bool isValid() const noexcept;
    constexpr int stride() const noexcept;
    constexpr NormalizedFrequencyRange frequencyRange() const noexcept;
    constexpr bool isLowestFrequencyBand() const noexcept;
    constexpr bool isHighestFrequencyBand() const noexcept;
    constexpr BandDescriptor lowerHalf() const noexcept;
    constexpr BandDescriptor upperHalf() const noexcept;
    constexpr bool contains(BandDescriptor other) const noexcept;

    friend constexpr bool operator==(const BandDescriptor&, const BandDescriptor&) noexcept = default;
};

class Topology {
public:
    static constexpr int kMaxDepth = BandDescriptor::kMaxDepth;
    static constexpr int kMaxBands = 1 << kMaxDepth;

    Topology() noexcept = default; // default: 2 half-bands ({1, 1})

    static Topology fullPacket(int depth);
    static Topology octaveBand(int depth);
    static Topology fromBandDepths(std::span<const int> depthsLowToHigh);
    static Topology fromBandDepths(std::initializer_list<int> depthsLowToHigh);
    static std::optional<Topology> tryFromBandDepths(std::span<const int> depthsLowToHigh) noexcept;

    std::span<const BandDescriptor> bands() const noexcept;
    int numBands() const noexcept;
    int maxDepth() const noexcept;
    int minDepth() const noexcept;

    std::optional<Topology> withBandSplit(int bandIndex) const;
    std::optional<Topology> withBandsMerged(BandDescriptor target) const;

    friend bool operator==(const Topology& a, const Topology& b) noexcept;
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
    std::span<const BandDescriptor> descriptors;              // per-band metadata from lowest to highest frequency
};

class BandProcessor {
public:
    virtual ~BandProcessor() = default;
    virtual void prepare(double sampleRate, int maxSamplesPerBand,
                         int numBands, int numChannels) = 0;
    virtual void processAllBands(const BandData& data);
    virtual void processBand(int bandIndex, double* re, double* im,
                             size_t numSamples);
    virtual void reset() noexcept = 0;
};

using BandProcessorFunc =
    std::function<void(int bandIndex, double* re, double* im, size_t numSamples)>;
std::unique_ptr<BandProcessor> makeLambdaProcessor(BandProcessorFunc func);
```

In `BandProcessor::prepare()`, `maxSamplesPerBand` is the upper bound on samples delivered to a single band in one `processAllBands()` call (`ceil(maxBlockSize / 2^minDepth)`). Pointers and `descriptors` inside `BandData` are zero-copy views into the processor's internal buffers. `BandData` is passed as `const`: a callback rewrites samples through `re` and `im`, but it cannot change the tables themselves (`bands`, `sidechainBands`, `descriptors`, and the scalar fields). `makeLambdaProcessor()` throws `std::invalid_argument` when given an empty `BandProcessorFunc`.

#### Complex Conversion Utilities

```cpp
void complexToMagPhase(const double* re, const double* im,
                       double* mag, double* phase, size_t n) noexcept;
void magPhaseToComplex(const double* mag, const double* phase,
                       double* re, double* im, size_t n) noexcept;
```

`complexToMagPhase()` and `magPhaseToComplex()` support full in-place calls (`re == mag` and `im == phase`) and are `noexcept` and allocation-free. `complexToMagPhase()` supports samples whose magnitude is `0` or lies between `1e-150` and `1e150`. It computes the magnitude as the square root of the sum of the squares of `re` and `im`, so `mag` becomes positive infinity for a sample whose magnitude exceeds about `1.3e154`, and becomes `0` or loses precision for a sample whose magnitude is below about `1.5e-154`.

## Testing

A CMake-based specification test suite is provided in `tests/`, separated into `dtcwpt_core_tests` (core DSP specification) and `dtcwpt_benchmarks` (performance benchmarks). Build and run the test suites with:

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

#### Filter Coefficients and Assignment Rule

Filter assignment follows Bayram & Selesnick (2008) [2], Section III and Fig. 6. The root node ($d = 0$) uses the CDF 9/7 biorthogonal pair with a 1-sample delay in the imaginary tree. For subsequent nodes at depth $d \ge 1$, the dual-tree Kingsbury Q-shift pair (with an approximate half-sample delay offset between trees) is assigned only to cells touching the spectrum edges ($c = 0$ at DC or $c = 2^d - 1$ at Nyquist). Interior cells ($0 < c < 2^d - 1$), whose subbands already form an approximate Hilbert pair, are split using the same perfect-reconstruction filter set (`PACKET`) in both trees so analyticity is preserved.

| Target Node (depth $d$, frequency index $c$) | Filter Set (Real / Imaginary) | Analysis Taps (h0 / h1) | Synthesis Taps (g0 / g1) |
|---|---|---|---|
| Root ($d = 0$) | CDF 9/7 biorthogonal (`CDF_RE` / `CDF_IM`) | 10 / 8 | 8 / 10 |
| Spectrum-edge cell ($d \ge 1$, $c = 0$ or $c = 2^d - 1$) | Kingsbury Q-shift (`QSHIFT14_RE` / `QSHIFT14_IM`) | 14 / 14 | 14 / 14 |
| Interior cell ($d \ge 1$, $0 < c < 2^d - 1$) | Shared `PACKET` (identical coefficients to `QSHIFT14_RE`) | 14 / 14 | 14 / 14 |

#### Perfect Reconstruction Conditions

For any valid binary tree topology, each two-channel filter bank satisfies the perfect reconstruction conditions:

$$H_0(z)G_0(z) + H_1(z)G_1(z) = 2z^{-l}$$

$$H_0(-z)G_0(z) + H_1(-z)G_1(z) = 0$$

#### References

1. Selesnick, I. W., Baraniuk, R. G., & Kingsbury, N. G. (2005). The dual-tree complex wavelet transform. IEEE Signal Processing Magazine, 22(6), 123-151. https://doi.org/10.1109/MSP.2005.1550194
2. Bayram, I., & Selesnick, I. W. (2008). On the dual-tree complex wavelet packet and M-band transforms. IEEE Transactions on Signal Processing, 56(6), 2298-2310. https://doi.org/10.1109/TSP.2007.916129

#### License

MIT License. See [LICENSE](LICENSE) for details.
