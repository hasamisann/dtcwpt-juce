# DT-CWPT

JUCE8向けDual-Tree Complex Wavelet Packet Transformライブラリ

[English](README-en.md) | 日本語

## 概要

本ライブラリは、Bayram & Selesnick（2008）のDual-Tree Complex Wavelet Packet Transform（DT-CWPT）をJUCEモジュールとして実装したC++20ライブラリです。任意の有効な二分木トポロジーでオーディオ信号を複素サブバンドへ分解し、コールバック経由で帯域処理を行ったのち、完全再構成で出力信号を復元します。

リアルタイムの音響エフェクトで広く使われるSTFTは窓長が全帯域で固定のため、低域の周波数分解能と高域の時間分解能を同時に高められません。フレーム長に応じたレイテンシーも発生します。CQTは対数的な周波数配置（一定Q値）によって低域の周波数分解能と高域の時間分解能を両立しますが、帯域分割が対数スケールに固定されます。また、古典的なCQTは非可逆であり、非定常ガボールフレームやスライス処理で可逆化・リアルタイム化する場合も設計が複雑になり、遅延と低域分解能のトレードオフや係数変更時のブロックアーティファクトへの配慮が必要です。

これらに対し、DT-CWPTはリアルタイム処理において、任意の有効な二分木トポロジーによる多重解像度解析と完全再構成、さらに振幅と位相を分離した操作を同時に実現できます。実部と虚部の2本の並列フィルタバンクで近似ヒルベルト対を構成することで入力の時間シフトに対してほぼ不変な振幅と分離された位相を得ており、各段に完全再構成フィルタバンクを用いるため、どのような有効な二分木トポロジーでも完全再構成が成り立ちます。

| 方式 | 時間周波数分割 | 周波数分割の自由度 | リアルタイムでの完全再構成と特徴 |
|---|---|---|---|
| STFT | 全帯域で均一（窓長固定） | 線形等間隔に固定 | オーバーラップ加算（COLA条件）で完全再構成可能だが、窓長依存の遅延と時間周波数トレードオフが生じる |
| CQT | 低域は高周波数分解能、高域は高時間分解能 | 対数スケール（一定Q値）に固定 | 古典的CQTは非可逆。可逆・リアルタイム化にも非定常ガボールフレームやスライス処理などの設計が必要 |
| DT-CWPT | ノード深度に応じた多重解像度分割 | 任意の有効な二分木トポロジーで指定可能 | フィルタバンクで完全再構成でき、近似ヒルベルト対により振幅と位相を分離して扱える |

こうした多重解像度分割と振幅・位相の分離により、ボコーダーやスペクトルモーフィングなどのクロスシンセシスや、スペクトルゲーティングに適しています。一方の信号の振幅をもう一方の信号の位相と組み合わせる処理や、高域のトランジェントを保ちながら低域を細かく制御する処理をリアルタイムで実装できます。

## 特徴と動作要件

#### 主な特徴

- 最大深度12（フルパケット時最大4096バンド）までの任意の有効な二分木トポロジー（フルパケット、ウェーブレットツリー、混合深度）
- 任意の有効トポロジーに対する完全再構成と、バンド処理前の自動バンド間遅延補償
- ホストバッファサイズに依存しないストリーミング処理（処理量は渡したブロック長に比例して均等配分され、`maxBlockSize`を超えるブロックは内部で`maxBlockSize`以下のチャンクに分割）
- `BandProcessor`インターフェースおよび`makeLambdaProcessor()`による帯域単位・クロスバンド処理
- オーディオスレッドでの一時バッファ確保を避けるインプレース対応のRe/Im⇔Magnitude/Phase変換
- メイン入力と並列に解析するサイドチェーン入力サポート
- `prepareToPlay()`での事前検証と強い例外安全（検証失敗、確保失敗、登録済み`BandProcessor::prepare()`失敗時も既存の準備済み状態を保持）

#### 動作要件

- JUCE: 8.0.18-securityでテスト設定済み（依存モジュールは`juce_core`と`juce_audio_basics`）
- C++標準: C++20以降（`dtcwpt.h`で`minimumCppStandard: 20`を指定）
- CMake: 3.22以降（ユニットテストおよびサンプルプラグインのビルド時）
- 対応チャンネル数: 1チャンネル以上の任意チャンネル数
- オーディオバッファ型: `juce::AudioBuffer<double>`

#### プロジェクト構成

```text
cmake/
└── FindOrFetchJUCE.cmake            <- 共通JUCE探索・FetchContentモジュール
dtcwpt/                              <- JUCEモジュールルート
├── dtcwpt.h                         <- マスターヘッダとJUCEモジュール宣言
├── dtcwpt.cpp                       <- Unityビルド用コンパイル単位
├── dtcwpt_processor.h/.ipp          <- メインエンジン（DTCWPTProcessor）
├── dtcwpt_topology.h/.ipp           <- 不変トポロジー値オブジェクト（Topology, BandDescriptor）
├── dtcwpt_dual_tree_banks.h/.ipp    <- 密インデックス解析・合成フィルタバンク
├── dtcwpt_analysis_node.h/.ipp      <- 解析フィルタバンクノード
├── dtcwpt_synthesis_node.h/.ipp     <- 合成フィルタバンクノード
├── dtcwpt_stateful_filter.h/.ipp    <- ステートフルFIRフィルタ
├── dtcwpt_delay_buffer.h/.ipp       <- インプレース遅延補償バッファ
├── dtcwpt_frequency_mapping.h/.ipp  <- グレイコード周波数対応API
├── dtcwpt_band_processor.h/.ipp     <- BandProcessorインターフェースとラムダ実装
├── dtcwpt_complex_utils.h/.ipp      <- Re/ImとMagnitude/Phaseの相互変換
├── dtcwpt_filter_structs.h          <- フィルタ係数ビュー構造体
└── dtcwpt_filter_coeffs.h           <- constexpr CDF 9/7およびKingsbury Q-shift係数
sample_plugins/                      <- サンプルJUCEプラグイン（Morph, Gate, common）
tests/                               <- コア仕様・プラグイン仕様・ベンチマーク（オプション）
```

## 導入方法

#### CMake

`CMakeLists.txt`でC++20を有効にし、`dtcwpt/`をJUCEモジュールとして登録してターゲットへリンクします。

```cmake
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

juce_add_module("path/to/dtcwpt")
target_link_libraries(MyTarget PRIVATE dtcwpt)
```

#### Projucer

`dtcwpt/`フォルダをProjucerプロジェクトの「Modules」セクションへドラッグして追加します。プロジェクトのC++ Language StandardはC++20以上に設定してください。

#### ヘッダのインクルード

ソースファイルではマスターヘッダをインクルードします。`dtcwpt.h`が全公開APIのヘッダをまとめて読み込みます。

```cpp
#include <dtcwpt/dtcwpt.h>
```

## クイックスタート

#### 最小構成（パススルー）

`BandProcessor`を登録しない場合、`DTCWPTProcessor`は解析から合成までの完全再構成パススルーとして動作します。

```cpp
#include <dtcwpt/dtcwpt.h>

dtcwpt::DTCWPTProcessor processor;

const dtcwpt::Topology topology = dtcwpt::Topology::fullPacket(3);
// パス一覧から構築する場合:
// const auto topology = dtcwpt::Topology::fromPaths({"LLL", "LLH", "LHL", "LHH", "HLL", "HLH", "HHL", "HHH"});

processor.prepareToPlay(sampleRate, maxBlockSize, topology, numChannels);

// ホストのレイテンシー補償に設定するサンプル数
int latency = processor.getLatency();

// オーディオブロックをインプレース処理
processor.processBlock(doubleBuffer);
```

#### ラムダによるサブバンド処理と極座標変換

単純なバンド単位の処理には`makeLambdaProcessor()`を使用できます。`complexToMagPhase()`と`magPhaseToComplex()`は入力と出力に同じポインタを渡すインプレース変換に対応しており、オーディオスレッドでの一時バッファ確保を省けます。

```cpp
processor.setBandProcessor(dtcwpt::makeLambdaProcessor(
    [](int /*bandIndex*/, double* re, double* im, size_t n) {
        // インプレース変換: reがmagnitude、imがphaseになる
        dtcwpt::complexToMagPhase(re, im, re, im, n);

        for (size_t i = 0; i < n; ++i) {
            if (re[i] < 0.01) {
                re[i] = 0.0;
            }
        }

        // インプレース逆変換: magnitudeがre、phaseがimに戻る
        dtcwpt::magPhaseToComplex(re, im, re, im, n);
    }
));
```

#### JUCEプラグインでのfloatとdoubleの変換

本ライブラリは`juce::AudioBuffer<double>`を扱います。標準の`float`版`juce::AudioProcessor::processBlock()`から呼び出す場合は、`prepareToPlay()`で準備したチャンネル数と`maxBlockSize`で`juce::AudioBuffer<double>`を事前確保し、ホストから`maxBlockSize`を超えるブロックが渡されても安全に処理できるよう`maxBlockSize`単位でチャンク分割して変換してください（なおJUCEの外部ポインタ配列ビューコンストラクタは32チャンネル以上でヒープ確保を伴うため、32チャンネル以上を扱う場合は事前確保済みの多チャンネル`juce::AudioBuffer<double>`を直接渡してください）。

```cpp
// prepareToPlay()内で事前に確保しておく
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

## トポロジーと周波数対応

#### 有効なトポロジーの規則と検証

トポロジーは不変値オブジェクト`dtcwpt::Topology`で表現します。リーフノードは`'L'`（ローパス）と`'H'`（ハイパス）からなるパス文字列の列で指定し、`Topology::fromPaths()`、`Topology::tryFromPaths()`、`Topology::fullPacket()`、`Topology::waveletTree()`で構築します。文字列の長さがそのノードの深度になり、許容する深度の上限は`maxDepth`引数（既定値`Topology::kMaxDepth = 12`、設定可能範囲`1`〜`12`、フルパケット時最大4096バンド）で指定します。

有効なトポロジーは、すべての内部ノードがLとHの2つの子を持ち、リーフノードが子を持たない完全な二分木のリーフ集合でなければなりません。以下のいずれかに該当する場合、`Topology::fromPaths()`は`std::invalid_argument`を送出し、`Topology::tryFromPaths()`は`std::nullopt`を返します。

1. パス配列が空である
2. 空文字列または`'L'`・`'H'`以外の文字を含むパスがある
3. 重複したパスがある
4. あるパスが別パスの祖先（プレフィックス）になっている
5. いずれかの内部ノードでLまたはHの片方の子が欠けている
6. `maxDepth`が`1`〜`12`の範囲外、または最も深いパスの長さが`maxDepth`を超えている

有効なトポロジーの例を次に示します。

```text
深度2のフルパケット:       {"LL", "LH", "HL", "HH"}
混合深度ツリー:            {"L", "HL", "HH"}
深度3のウェーブレット木:   {"LLL", "LLH", "LH", "H"}
```

無効なトポロジーの例を次に示します。

```text
兄弟ノードの欠落:  {"L", "HL"}               // HにHHがない
祖先との重複:      {"L", "LL", "LH", "H"}    // Lがリーフと内部ノードを兼ねている
不完全なリーフ:    {"LL", "H"}               // LにLHがない
```

#### バンド記述子（BandDescriptor）

検証済みの`Topology`は、呼び出し側が指定した順序の密なインデックス（`0..numBands()-1`）で各リーフのメタデータを`BandDescriptor`として保持します。`BandProcessor::processAllBands()`には`BandData::descriptors`（`std::span<const BandDescriptor>`）として渡されるため、ユーザコードはパス文字列の再解析なしで深度、間引き率、正規化周波数範囲、最低域・最高域端フラグを参照できます。

#### パス文字列と周波数の対応（グレイコード順）

パス文字列の辞書順は周波数順と一致しません。ハイパスフィルタ後の2:1間引きでサブバンドのスペクトルが反転するため、Hを1回通過するたびにその下位にあるLとHの高低が入れ替わります。根からパスを辿るとき、反転フラグがオフの間はLが下半分・Hが上半分、反転中はLが上半分・Hが下半分となり、Hを通過するたびにフラグが切り替わります。

48kHz・深度3のフルパケット（各バンド3kHz幅）を低い周波数から順に並べると次のとおりです。

| 周波数帯 | 0-3kHz | 3-6kHz | 6-9kHz | 9-12kHz | 12-15kHz | 15-18kHz | 18-21kHz | 21-24kHz |
|---|---|---|---|---|---|---|---|---|
| パス | `LLL` | `LLH` | `LHH` | `LHL` | `HHL` | `HHH` | `HLH` | `HLL` |

最高域は`HHH`ではなく`HLL`になります。パス文字列から周波数を手計算せず、次の周波数マッピングAPIまたは`BandDescriptor`を利用してください。

```cpp
// 正規化周波数範囲（0.0 = DC, 1.0 = ナイキスト）
dtcwpt::NormalizedFrequencyRange r = dtcwpt::getNormalizedFrequencyRange("HLL"); // {0.875, 1.0}

// 同深度内での周波数順インデックス（0 = 最低域）
std::uint64_t idx = dtcwpt::getFrequencyOrderIndex("HLL"); // 7

// パス一覧を周波数順に並べ替える（第2引数trueで降順）
std::vector<std::string> paths = {"HLL", "LLL", "LLH"};
dtcwpt::sortPathsByFrequency(paths, /*descending=*/false);

// prepareToPlay()後: 各デスティネーションの正規化周波数範囲（バンドインデックス順）
auto ranges = processor.getDestinationFrequencyRanges();
```

## サブバンド処理とサイドチェーン

#### 処理パイプライン

`DTCWPTProcessor`は固定の4ステージで信号を処理します。遅延補償ステージは、異なる深度のリーフ間で解析から合成までの総経路遅延差を揃えて完全再構成を満たすための補償であり、解析フィルタ単独の群遅延差とは異なります。各サブバンド係数の到着時刻は`BandData::inputStartSample`および`BandDescriptor::stride`から決定できます。

```text
入力 -> [解析] -> [遅延補償] -> [バンド処理] -> [合成] -> 出力
```

1. 解析: 実部・虚部のデュアルツリーフィルタバンクで入力を各デスティネーションのサブバンドへ分解します。
2. 遅延補償: 最も遅延が大きい経路に合わせて各サブバンドの遅延を自動で揃えます。
3. バンド処理: 登録された`BandProcessor`を呼び出します（未登録時はパススルー）。
4. 合成: 処理済みサブバンドから逆変換して実部・虚部ツリーの出力を平均し、出力信号を復元します。

#### BandProcessorの実装

サブバンド処理を実装するには`dtcwpt::BandProcessor`を継承し、`setBandProcessor()`で所有権を渡します。単純なバンド単位の処理であれば`processBand()`のオーバーライドまたは`makeLambdaProcessor()`を使い、クロスバンド・クロスチャンネル・サイドチェーン参照が必要な場合は`processAllBands()`をオーバーライドします。

- `prepare(sampleRate, maxSamplesPerBand, numBands, numChannels)`: `DTCWPTProcessor::prepareToPlay()`実行時、または準備完了後に`setBandProcessor()`を呼んだ時点で呼び出されます。作業用バッファはこの中で確保してください。
- `processAllBands(BandData& data)`: クロスバンド処理、クロスチャンネル処理、またはサイドチェーン参照を行う場合にオーバーライドします。既定実装は全チャンネル・全バンドを走査して`processBand()`を呼び出します。
- `processBand(bandIndex, re, im, numSamples)`: バンド単位の独立した処理を行う場合にオーバーライドします（既定実装はノーオペレーション）。
- `reset()`: 再生再開時や`DTCWPTProcessor::reset()`の呼び出し時に内部状態を初期化します。

`processAllBands()`および`processBand()`はオーディオスレッドから呼ばれるため、ヒープ確保・ロック・システムコールを行わないリアルタイムセーフな実装にしてください。また、エンジンはストリーミング方式で動作するため、1回の呼び出しで各バンドに渡される`numSamples`はバンド深度とストリーム位置に応じて変化し、`0`になるバンドも生じます。

#### サイドチェーン入力

2引数の`processBlock()`にサイドチェーンバッファを渡すことで、メイン入力と並列に解析し、サブバンド単位で両信号を参照できます。`maxBlockSize`を超えるブロックでもメインと同期してチャンク分割処理されます。

```cpp
processor.processBlock(mainBuffer, &sidechainBuffer);
```

`sidechain`が`nullptr`、チャンネル数0、またはサンプル数がメインと不一致の場合は、例外を送出せずそのブロックのサイドチェーンを無効として処理します。サイドチェーンのチャンネル数はメイン入力に合わせて自動調整（不足時は末尾チャンネルを複製、超過時は切り捨て）され、サイドチェーン未入力の区間を挟んだあともデシメーション位相がメインストリームへ自動で整合されます。

`BandProcessor::processAllBands()`内では`BandData::hasSidechain`を確認して`sidechainBands`を参照します。

```cpp
void processAllBands(dtcwpt::BandData& data) override {
    if (!data.hasSidechain) {
        return;
    }

    for (int ch = 0; ch < data.numChannels; ++ch) {
        for (int b = 0; b < data.numBands; ++b) {
            auto& main = data.bands[ch][b];
            auto& sc = data.sidechainBands[ch][b];
            // main.re, main.im と sc.re, sc.im（長さ main.numSamples）を使って処理
        }
    }
}
```

## APIリファレンス

すべて`namespace dtcwpt`に定義されています。

#### DTCWPTProcessor

コピー・ムーブ不可のメインエンジンです。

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

- `prepareToPlay()`: 有限かつ正の`sampleRate`、`maxBlockSize > 0`、`channelNum > 0`、および空でない有効な`topology`を要求します。検証失敗、確保失敗、または登録済み`BandProcessor::prepare()`の例外送出時は既存の準備済み状態をそのまま保持します（登録済み`BandProcessor`自身の既存状態まで保持するには、ユーザ側の`BandProcessor::prepare()`実装も強い例外安全を満たす必要があります）。
- `processBlock()`: 任意のブロック長をストリーミング処理します。`maxBlockSize`を超えるブロックは内部で`maxBlockSize`以下のチャンクに分割して処理します。2引数版に1チャンネル以上かつメインと同一サンプル数の`sidechain`（`nullptr`可）を渡すと、超過ブロックでもサイドチェーンを同期してチャンク分割処理します。
- `getLatency()`: トポロジーの最大フィルタ経路遅延をサンプル数で返します。ホストの`maxBlockSize`には依存しません。
- `getTailLengthSamples()`: フィルタバンクの応答が残るテール長をサンプル数で返します。
- `getTopology()`: 現在の準備済み`Topology`への参照を返します。
- `getDestinationFrequencyRanges()`: `Topology::bands()`順の正規化周波数範囲を返します。メモリを確保するためオーディオスレッドでは呼ばないでください。
- `reset()`: 確保を行わずに全ストリーム状態をゼロ初期化し、登録済み`BandProcessor::reset()`も呼びます。オーディオ処理と並行に呼ばないでください。
- `setBandProcessor()`: `BandProcessor`の所有権を取得します。準備完了済みであればコミット前に`prepare()`を呼び、成功後に差し替えて`reset()`を呼びます。オーディオ停止中に呼んでください。

#### トポロジー・コールバック型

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
    std::vector<std::vector<ChannelBandView>> sidechainBands; // hasSidechain == trueのとき有効
    std::uint64_t inputStartSample = 0;                       // このコールバックの開始入力サンプル位置
    std::size_t numInputSamples = 0;                          // このコールバックが表す入力サンプル数
    int numChannels = 0;
    int numBands = 0;
    bool hasSidechain = false;
    std::span<const BandDescriptor> descriptors;              // バンド順のメタデータビュー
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

`BandProcessor::prepare()`の`maxSamplesPerBand`は、1回の`processAllBands()`で1バンドに渡されるサンプル数の上限（`ceil(maxBlockSize / 2^最小デスティネーションレベル)`）です。`BandData`のポインタおよび`descriptors`はプロセッサ内部バッファへのゼロコピー参照です。

#### 複素変換・周波数マッピングユーティリティ

```cpp
void complexToMagPhase(const double* re, const double* im,
                       double* mag, double* phase, size_t n) noexcept;
void magPhaseToComplex(const double* mag, const double* phase,
                       double* re, double* im, size_t n) noexcept;

struct NormalizedFrequencyRange {
    double lo = 0.0; // 下端（0.0 = DC）
    double hi = 1.0; // 上端（1.0 = ナイキスト）
};

NormalizedFrequencyRange getNormalizedFrequencyRange(std::string_view path) noexcept;
std::uint64_t getFrequencyOrderIndex(std::string_view path) noexcept;
void sortPathsByFrequency(std::vector<std::string>& paths, bool descending = false);
```

`complexToMagPhase()`と`magPhaseToComplex()`は`re == mag`かつ`im == phase`の同時インプレース呼び出しに対応しています。周波数マッピング関数は`sortPathsByFrequency()`を除きすべて`noexcept`かつメモリ非確保です。

`sample_plugins/`には、`dtcwpt`モジュールを使用する2つのJUCEサンプルプラグイン（`DtcwptMorph`および`DtcwptGate`）と共通基盤（`sample_plugins/common/`）が含まれます。プラグイン状態はチェックサム付きフレーム形式（`stateVersion = 2`）で保存され、旧バージョン（v0.1.1以前）の未フレーム状態データとは互換性がありません。

## テスト

`tests/`ディレクトリにCMakeベースの仕様テストスイートが含まれており、`dtcwpt_core_tests`（コアDSP仕様）、`dtcwpt_plugin_tests`（サンプルプラグインおよびリアルタイム共通部品仕様）、`dtcwpt_benchmarks`（性能計測専用）の3ターゲットに分かれています。次のコマンドでビルドと実行を行えます。

```bash
cmake -B build -S tests
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

`cmake/FindOrFetchJUCE.cmake`は以下の優先順でJUCEを自動探索します。

1. システムにインストールされたJUCE（CMakeの`find_package(JUCE)`）
2. リポジトリ直下の`JUCE`（gitサブモジュール等のローカル配置）
3. 上記が見つからない場合、CMakeの`FetchContent`でJUCE8.0.18-securityを自動取得

## 技術的詳細と参考文献

#### 理論背景

標準的な離散ウェーブレット変換（DWT）は、ローパス側のみを再帰的に2分割して対数的な周波数タイリングを構成します。しかし、2:1の間引きを伴うDWTはシフト変動的であり、入力信号のわずかな時間ずれで係数が大きく変化します。

Dual-Tree Complex Wavelet Transform（DT-CWT）[1]は、近似ヒルベルト対を形成する2本の並列フィルタバンクを用いることでこの問題を軽減し、ほぼシフト不変な振幅と分離された位相を得ます。さらにDual-Tree Complex Wavelet Packet Transform（DT-CWPT）[2]は、ローパス側だけでなくハイパス側も再帰的に分割できるよう木構造を一般化し、固定の対数配置にとどまらない任意の周波数タイリングを実現します。

#### フィルタ係数

本実装ではノードのレベルと位置に応じて次のフィルタセットを使い分けています。レベル1の虚部ツリーには1サンプルの遅延が与えられ、レベル2以降のL分岐では実部・虚部ツリー間の半サンプル遅延差によって近似90度の位相シフトを生成します。

| 対象ノード | フィルタ | 解析タップ数（h0 / h1） | 合成タップ数（g0 / g1） |
|---|---|---|---|
| ルート（`BranchKind::root`、Level 1） | CDF 9/7双直交（`CDF_RE` / `CDF_IM`） | 10 / 8 | 8 / 10 |
| L子ノード（`BranchKind::lowChild`、Level >= 2） | Kingsbury Q-shift（`QSHIFT14_RE` / `QSHIFT14_IM`） | 14 / 14 | 14 / 14 |
| H子ノード（`BranchKind::highChild`、Level >= 2） | `PACKET`（`QSHIFT14_RE`と同一係数） | 14 / 14 | 14 / 14 |

#### 完全再構成条件

任意の有効な二分木トポロジーに対して、各2チャンネルフィルタバンクは次の完全再構成条件を満たします。

$$H_0(z)G_0(z) + H_1(z)G_1(z) = 2z^{-l}$$

$$H_0(-z)G_0(z) + H_1(-z)G_1(z) = 0$$

#### 参考文献

1. Selesnick, I. W., Baraniuk, R. G., & Kingsbury, N. G. (2005). The dual-tree complex wavelet transform. IEEE Signal Processing Magazine, 22(6), 123-151. https://doi.org/10.1109/MSP.2005.1550194
2. Bayram, I., & Selesnick, I. W. (2008). On the dual-tree complex wavelet packet and M-band transforms. IEEE Transactions on Signal Processing, 56(6), 2298-2310. https://doi.org/10.1109/TSP.2007.916129

#### ライセンス

MIT Licenseです。詳細は[LICENSE](LICENSE)を参照してください。
