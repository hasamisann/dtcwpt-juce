# DT-CWPT

JUCE8向けDual-Tree Complex Wavelet Packet Transformライブラリ

[English](README-en.md) | 日本語

## 概要

本ライブラリは、Bayram & Selesnick（2008）のDual-Tree Complex Wavelet Packet Transform（DT-CWPT）をJUCEモジュールとして実装したC++20ライブラリです。任意の有効な二分木トポロジーでオーディオ信号を複素サブバンドへ分解し、コールバック経由で帯域処理を行ったのち、完全再構成で出力信号を復元します。

リアルタイムの音響エフェクトで広く使われるSTFTは窓長が全帯域で固定のため、低域の周波数分解能と高域の時間分解能を同時に高められません。CQTは対数的な周波数配置（一定Q値）によって低域の周波数分解能と高域の時間分解能を両立しますが、帯域分割が対数スケールに固定されます。また、古典的なCQTは非可逆であり、非定常ガボールフレームやスライス処理で可逆化・リアルタイム化する場合も設計が複雑になり、遅延と低域分解能のトレードオフや係数変更時のブロックアーティファクトへの配慮が必要です。

これらに対し、DT-CWPTはリアルタイム処理において、任意の有効な二分木トポロジーによる多重解像度解析と完全再構成、さらに振幅と位相を分離した操作を同時に実現できます。実部と虚部の2本の並列フィルタバンクで近似ヒルベルト対を構成することで入力の時間シフトに対してほぼ不変な振幅と分離された位相を得ており、各段に完全再構成フィルタバンクを用いるため、どのような有効な二分木トポロジーでも完全再構成が成り立ちます。

| 方式 | 時間周波数分割 | 周波数分割の自由度 | リアルタイムでの完全再構成と特徴 |
|---|---|---|---|
| STFT | 全帯域で均一（窓長固定） | 線形等間隔に固定 | オーバーラップ加算（COLA条件）で完全再構成可能だが、全帯域で同一の時間周波数トレードオフが生じる |
| CQT | 低域は高周波数分解能、高域は高時間分解能 | 対数スケール（一定Q値）に固定 | 古典的CQTは非可逆。可逆・リアルタイム化にも非定常ガボールフレームやスライス処理などの設計が必要 |
| DT-CWPT | ノード深度に応じた多重解像度分割 | 任意の有効な二分木トポロジーで指定可能 | フィルタバンクで完全再構成でき、近似ヒルベルト対により振幅と位相を分離して扱える |

こうした多重解像度分割と振幅・位相の分離により、ボコーダーやスペクトルモーフィングなどのクロスシンセシスや、スペクトルゲーティングに適しています。一方の信号の振幅をもう一方の信号の位相と組み合わせる処理や、高域のトランジェントを保ちながら低域を細かく制御する処理をリアルタイムで実装できます。

## 特徴と動作要件

#### 主な特徴

- 最大深度12（フルパケット時最大4096バンド）までの任意の有効な二分木トポロジー（フルパケット、オクターブ帯域分割、混合深度）
- 任意の有効トポロジーに対する完全再構成と、バンド処理前の自動バンド間遅延補償
- ホストバッファサイズに依存しないストリーミング処理（`maxBlockSize`を超えるブロックは内部で`maxBlockSize`以下のチャンクに分割）
- `BandProcessor`インターフェースおよび`makeLambdaProcessor()`による帯域単位・クロスバンド処理
- オーディオスレッドでの一時バッファ確保を避けるインプレース対応のRe/Im⇔Magnitude/Phase変換
- メイン入力と並列に解析するサイドチェーン入力サポート
- `prepareToPlay()`での事前検証と強い例外安全（検証失敗、確保失敗、登録済み`BandProcessor::prepare()`失敗時も既存の準備済み状態を保持）

#### 動作要件

- JUCE: 8.0.18-securityでテスト設定済み（依存モジュールは`juce_core`と`juce_audio_basics`）
- C++標準: C++20以降（`dtcwpt.h`で`minimumCppStandard: 20`を指定）
- 対象環境: 64ビット環境（`std::size_t`が64ビット未満の環境ではコンパイルエラーになります）
- CMake: 3.22以降（ユニットテストおよびベンチマークのビルド時）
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
├── dtcwpt_topology.h/.ipp           <- 周波数順の不変トポロジー値オブジェクト（Topology, BandDescriptor）
├── dtcwpt_filter_bank_plan.h/.ipp   <- 周波数順トポロジーからの内部フィルタバンク実行計画
├── dtcwpt_dual_tree_banks.h/.ipp    <- 密インデックス解析・合成フィルタバンク
├── dtcwpt_analysis_node.h/.ipp      <- 解析フィルタバンクノード
├── dtcwpt_synthesis_node.h/.ipp     <- 合成フィルタバンクノード
├── dtcwpt_stateful_filter.h/.ipp    <- ステートフルFIRフィルタ
├── dtcwpt_delay_buffer.h/.ipp       <- インプレース遅延補償バッファ
├── dtcwpt_band_processor.h/.ipp     <- BandProcessorインターフェースとラムダ実装
├── dtcwpt_complex_utils.h/.ipp      <- Re/ImとMagnitude/Phaseの相互変換
├── dtcwpt_filter_structs.h          <- フィルタ係数ビュー構造体
└── dtcwpt_filter_coeffs.h           <- constexpr CDF 9/7およびKingsbury Q-shift係数
tests/                               <- コア仕様テストおよびベンチマーク（オプション）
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
// 低域から高域への深さ列から構築する場合:
// const auto topology = dtcwpt::Topology::fromBandDepths({3, 3, 2, 1});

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

本ライブラリは`juce::AudioBuffer<double>`を扱います。標準の`float`版`juce::AudioProcessor::processBlock()`から呼び出す場合は、`prepareToPlay()`で準備したチャンネル数と`maxBlockSize`で`juce::AudioBuffer<double>`を事前確保し、ホストから`maxBlockSize`を超えるブロックが渡されても安全に処理できるよう`maxBlockSize`単位でチャンク分割して変換してください。各チャンクでは`setSize(numChannels, chunk, false, false, true)`で確保済み容量内の論理サイズだけを更新して`doubleBuffer`を直接渡すことで、32チャンネル以上でもヒープ確保を発生させずに処理できます。

```cpp
// prepareToPlay()内で事前に確保しておく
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

## トポロジーと帯域構成

#### 有効なトポロジーの規則と構築

トポロジーは不変値オブジェクト`dtcwpt::Topology`で表現します。各帯域はDCからナイキスト周波数までの区間`[0, 1]`を低域から高域の順に隙間なく覆う二進分割として定義され、帯域番号は常に低域から高域の順（`0`が最低域、`numBands() - 1`が最高域）に並びます。ハイパスフィルタ後の2:1間引きに伴うスペクトル反転とフィルタバンクの結線は内部で自動的に解決されるため、利用者がフィルタ経路を意識する必要はありません。

`Topology`は既定構築で深さ1の2等分（`{1, 1}`）を表し、空のトポロジーや無効なトポロジーは構築できません。構築には次のファクトリと変換関数を使います。

- `Topology::fullPacket(depth)`: 深さ`depth`（`1`〜`12`）の等幅フルパケット分割（$2^{\text{depth}}$帯域）
- `Topology::octaveBand(depth)`: 低域側を再帰的に分割するオクターブ帯域分割（深さ列`{depth, depth, depth - 1, ..., 1}`、`depth + 1`帯域）
- `Topology::fromBandDepths(depthsLowToHigh)` / `Topology::tryFromBandDepths(depthsLowToHigh)`: 低域から高域への各帯域の深さ列から構築
- `withBandSplit(bandIndex)`: 指定帯域を低域半分・高域半分の2帯域に分割した新しい`Topology`を返す（範囲外または深さ12なら`std::nullopt`）
- `withBandsMerged(target)`: `target`に含まれるすべての帯域を`target`の1帯域へ統合した新しい`Topology`を返す（`target.depth == 0`、`target`が既存の帯域、または範囲に一致する帯域がない場合は`std::nullopt`）

深さ列が有効である条件は、すべての深さ`d`が`1`〜`12`の範囲内にあり、要素数が`2`〜`4096`で、各帯域の幅$2^{12 - d}$（$2^{-12}$単位の整数）を先頭から累積したとき各帯域の開始位置が自身の幅の倍数に揃い、最終的な合計が`4096`に一致することです。条件を満たさない場合、`fromBandDepths()`は`std::invalid_argument`を送出し、`tryFromBandDepths()`は`std::nullopt`を返します。

有効な深さ列の例を次に示します。

```text
深度2のフルパケット:       {2, 2, 2, 2}      // fullPacket(2)
混合深度ツリー:            {1, 2, 2}         // [0, 1/2), [1/2, 3/4), [3/4, 1)
深度3のオクターブ帯域分割: {3, 3, 2, 1}      // octaveBand(3)
```

無効な深さ列の例を次に示します。

```text
要素不足:        {1}               // 合計が4096に満たない
合計不一致:      {1, 2}            // 合計が3072で4096に一致しない
二進境界のずれ:  {2, 1, 2}         // 2番目の深さ1帯域が位置1024から始まり幅2048の倍数でない
合計超過:        {2, 2, 2, 2, 2}   // 合計が4096を超える
```

構築と編集の例を次に示します。

```cpp
const auto uniform = dtcwpt::Topology::fullPacket(3);
const auto octaves = dtcwpt::Topology::octaveBand(6);
const auto custom = dtcwpt::Topology::fromBandDepths({3, 3, 2, 1});

const auto refined = custom.withBandSplit(3);                       // 最高域[1/2, 1)を2分割
const auto coarse = uniform.withBandsMerged(dtcwpt::BandDescriptor{1, 1}); // [1/2, 1)の4帯域を統合

for (const auto& band : octaves.bands()) {
    const auto range = band.frequencyRange();
    // range.lo * nyquist 〜 range.hi * nyquist, 間引き率 band.stride()
}
```

#### バンド記述子（BandDescriptor）

`BandDescriptor`は同深度内での周波数番号`frequencyIndex`（`0`が最低域）と深さ`depth`を持つ軽量な値型です。`isValid()`は、`depth`が`0`〜`12`で`frequencyIndex`が$2^{\text{depth}}$未満のときに`true`を返します。デフォルト構築した`BandDescriptor{0, 0}`は、分割前の全帯域（`frequencyRange()`が`{0.0, 1.0}`）を表す深さ`0`の有効な値です。`Topology`が保持する帯域の`depth`は`1`〜`12`です。`Topology::bands()`および`BandProcessor::processAllBands()`へ渡される`BandData::descriptors`（`std::span<const BandDescriptor>`）は常に低域から高域の順に並んでおり、`stride()`、`frequencyRange()`、`isLowestFrequencyBand()`、`isHighestFrequencyBand()`、`lowerHalf()`、`upperHalf()`、`contains()`をメモリ確保なしで参照できます。

#### トポロジーと処理時間

フィルタ演算の量は入力サンプルごとに均等ではなく、最大深度を$D$とすると$2^D$サンプルの周期で特定のサンプル位置に集中します。そのため、深いフルパケットのようにノード数が多いトポロジーをブロック長の短いリアルタイム処理に使うと、`processBlock()`の呼び出しがブロック長に相当する時間内に完了しない場合があります。オフライン処理には処理時間の期限がないため、どのトポロジーも使用できます。

## サブバンド処理とサイドチェーン

#### 処理パイプライン

`DTCWPTProcessor`は固定の4ステージで信号を処理します。遅延補償ステージは、異なる深度の帯域間で解析から合成までの総経路遅延差を揃えて完全再構成を満たすための補償であり、解析フィルタ単独の群遅延差とは異なります。各サブバンド係数の到着時刻は`BandData::inputStartSample`および`BandDescriptor::stride()`から決定できます。

```text
入力 -> [解析] -> [遅延補償] -> [バンド処理] -> [合成] -> 出力
```

1. 解析: 実部・虚部のデュアルツリーフィルタバンクで入力を各帯域のサブバンドへ分解します。
2. 遅延補償: 最も遅延が大きい経路に合わせて各サブバンドの遅延を自動で揃えます。
3. バンド処理: 登録された`BandProcessor`を呼び出します（未登録時はパススルー）。
4. 合成: 処理済みサブバンドから逆変換して実部・虚部ツリーの出力を平均し、出力信号を復元します。

#### BandProcessorの実装

サブバンド処理を実装するには`dtcwpt::BandProcessor`を継承し、`setBandProcessor()`で所有権を渡します。単純なバンド単位の処理であれば`processBand()`のオーバーライドまたは`makeLambdaProcessor()`を使い、クロスバンド・クロスチャンネル・サイドチェーン参照が必要な場合は`processAllBands()`をオーバーライドします。

- `prepare(sampleRate, maxSamplesPerBand, numBands, numChannels)`: `DTCWPTProcessor::prepareToPlay()`実行時、または準備完了後に`setBandProcessor()`を呼んだ時点で呼び出されます。作業用バッファはこの中で確保してください。
- `processAllBands(const BandData& data)`: クロスバンド処理、クロスチャンネル処理、またはサイドチェーン参照を行う場合にオーバーライドします。既定実装は全チャンネル・全バンドを走査して`processBand()`を呼び出します。
- `processBand(bandIndex, re, im, numSamples)`: バンド単位の独立した処理を行う場合にオーバーライドします（既定実装はノーオペレーション）。
- `reset()`: 再生再開時や`DTCWPTProcessor::reset()`の呼び出し時に内部状態を初期化します。

`processAllBands()`および`processBand()`はオーディオスレッドから呼ばれるため、ヒープ確保・ロック・システムコールを行わないリアルタイムセーフな実装にしてください。また、エンジンはストリーミング方式で動作するため、1回の呼び出しで各バンドに渡される`numSamples`はバンド深度とストリーム位置に応じて変化し、`0`になるバンドも生じます。

#### サイドチェーン入力

2引数の`processBlock()`にサイドチェーンバッファを渡すことで、メイン入力と並列に解析し、サブバンド単位で両信号を参照できます。`maxBlockSize`を超えるブロックでもメインと同期してチャンク分割処理されます。

```cpp
processor.processBlock(mainBuffer, &sidechainBuffer);
```

`sidechain`が`nullptr`、チャンネル数0、またはサンプル数がメインと不一致の場合は、例外を送出せずそのブロックのサイドチェーンを無効として処理します。サイドチェーンのチャンネル数はメイン入力に合わせて自動調整（不足時は末尾チャンネルを複製、超過時は切り捨て）されます。サイドチェーンが無効なブロックは、サイドチェーンに無音が入力されたものとして解析されます。そのため、サイドチェーンの入力が再開したあとのサブバンドは、途切れていた区間に無音を渡し続けた場合と同じ値になります。サイドチェーンを一度渡すと、`reset()`または`prepareToPlay()`を呼ぶまで、サイドチェーンが無効なブロックでもサイドチェーン側の解析が実行されます。

`BandProcessor::processAllBands()`内では`BandData::hasSidechain`を確認して`sidechainBands`を参照します。

```cpp
void processAllBands(const dtcwpt::BandData& data) override {
    if (!data.hasSidechain) {
        return;
    }

    for (int ch = 0; ch < data.numChannels; ++ch) {
        for (int b = 0; b < data.numBands; ++b) {
            const auto& main = data.bands[ch][b];
            const auto& sc = data.sidechainBands[ch][b];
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
void reset() noexcept;
void setBandProcessor(std::unique_ptr<BandProcessor> processor);
```

- `prepareToPlay()`: 有限かつ正の`sampleRate`、`maxBlockSize > 0`、`channelNum > 0`、および`topology`を要求します。検証失敗、確保失敗、または登録済み`BandProcessor::prepare()`の例外送出時は既存の準備済み状態をそのまま保持します（登録済み`BandProcessor`自身の既存状態まで保持するには、ユーザ側の`BandProcessor::prepare()`実装も強い例外安全を満たす必要があります）。
- `processBlock()`: 任意のブロック長をストリーミング処理します。`maxBlockSize`を超えるブロックは内部で`maxBlockSize`以下のチャンクに分割して処理します。2引数版に1チャンネル以上かつメインと同一サンプル数の`sidechain`（`nullptr`可）を渡すと、超過ブロックでもサイドチェーンを同期してチャンク分割処理します。実行中は`juce::ScopedNoDenormals`で非正規化数の演算を無効にし、`BandProcessor`のコールバックもこの状態で呼び出します。戻るときに呼び出し元の浮動小数点モードを復元します。
- `getLatency()`: トポロジーの最大フィルタ経路遅延をサンプル数で返します。ホストの`maxBlockSize`には依存しません。
- `getTailLengthSamples()`: フィルタバンクの応答が残るテール長をサンプル数で返します。入力の最後の非ゼロサンプルから`getLatency() + getTailLengthSamples()`サンプルを過ぎると、出力は0になります。この値は、各バンドのサンプルに、同じバンドの同じ位置にある実部と虚部の線形結合（ゲインや位相回転）だけを適用する処理を対象としています。過去のサンプルを保持する処理や、別のバンドのサンプルを書き込む処理では、出力がこの長さを超えて続くことがあります。
- `getTopology()`: 現在の準備済み`Topology`への参照を返します。
- `reset()`: 確保を行わずに全ストリーム状態をゼロ初期化し、登録済み`BandProcessor::reset()`も呼びます。オーディオ処理と並行に呼ばないでください。
- `setBandProcessor()`: `BandProcessor`の所有権を取得します。準備完了済みであればコミット前に`prepare()`を呼び、成功後に差し替えて`reset()`を呼びます。オーディオ停止中に呼んでください。

#### トポロジー・コールバック型

```cpp
struct NormalizedFrequencyRange {
    double lo = 0.0; // 下端（0.0 = DC）
    double hi = 0.0; // 上端（1.0 = ナイキスト）

    constexpr bool operator==(const NormalizedFrequencyRange& other) const noexcept;
};

struct BandDescriptor {
    static constexpr int kMaxDepth = 12;

    std::uint16_t frequencyIndex = 0; // 同深度内の周波数順番号（0 = 最低域）
    std::uint8_t depth = 0;           // 分割の深さ（isValid()は0〜12、Topologyの帯域は1〜12）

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

    Topology() noexcept = default; // 既定値は深さ1の2帯域（{1, 1}）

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
    std::vector<std::vector<ChannelBandView>> sidechainBands; // hasSidechain == trueのとき有効
    std::uint64_t inputStartSample = 0;                       // このコールバックの開始入力サンプル位置
    std::size_t numInputSamples = 0;                          // このコールバックが表す入力サンプル数
    int numChannels = 0;
    int numBands = 0;
    bool hasSidechain = false;
    std::span<const BandDescriptor> descriptors;              // 低域から高域の順のメタデータビュー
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

`BandProcessor::prepare()`の`maxSamplesPerBand`は、1回の`processAllBands()`で1バンドに渡されるサンプル数の上限（`ceil(maxBlockSize / 2^minDepth)`）です。`BandData`のポインタおよび`descriptors`はプロセッサ内部バッファへのゼロコピー参照です。`BandData`は`const`で渡され、コールバックは`re`と`im`を通じてサンプルを書き換えますが、テーブル自体（`bands`、`sidechainBands`、`descriptors`と各スカラー値）は変更できません。`makeLambdaProcessor()`は、空の`BandProcessorFunc`を渡すと`std::invalid_argument`を送出します。

#### 複素変換ユーティリティ

```cpp
void complexToMagPhase(const double* re, const double* im,
                       double* mag, double* phase, size_t n) noexcept;
void magPhaseToComplex(const double* mag, const double* phase,
                       double* re, double* im, size_t n) noexcept;
```

`complexToMagPhase()`と`magPhaseToComplex()`は`re == mag`かつ`im == phase`の同時インプレース呼び出しに対応しており、`noexcept`かつメモリ非確保です。`complexToMagPhase()`は、振幅が`0`または`1e-150`以上`1e150`以下のサンプルを対象とします。`complexToMagPhase()`は振幅を`re`と`im`の二乗和の平方根として求めるため、振幅が約`1.3e154`を超えるサンプルでは`mag`が正の無限大になり、約`1.5e-154`を下回るサンプルでは`mag`が`0`になるか精度を失います。

## テスト

`tests/`ディレクトリにCMakeベースの仕様テストスイートが含まれており、`dtcwpt_core_tests`（コアDSP仕様）と`dtcwpt_benchmarks`（性能計測専用）の2ターゲットに分かれています。次のコマンドでビルドと実行を行えます。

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

#### フィルタ係数と割り当て規則

本実装のフィルタ割り当てはBayram & Selesnick（2008）[2]のSection III・Fig. 6の規則に従っています。1段目のルートでは虚部ツリーに1サンプル遅延を持つCDF 9/7双直交フィルタ対を使い、深さ$d \ge 1$のノードのうちスペクトル両端に接するセル（DCを含む$c = 0$またはナイキスト周波数を含む$c = 2^d - 1$）にだけ実部・虚部で約半サンプルの遅延差を持つKingsbury Q-shiftフィルタ対を割り当てます。すでに近似ヒルベルト対が形成されている内側のセル（$0 < c < 2^d - 1$）をさらに分割するときは両ツリーで同一の完全再構成フィルタ（`PACKET`）を用いることで、複素サブバンドの解析性を保ちます。

| 対象ノード（深さ$d$、周波数番号$c$） | フィルタ（実部 / 虚部） | 解析タップ数（h0 / h1） | 合成タップ数（g0 / g1） |
|---|---|---|---|
| ルート（$d = 0$） | CDF 9/7双直交（`CDF_RE` / `CDF_IM`） | 10 / 8 | 8 / 10 |
| スペクトル端セル（$d \ge 1$、$c = 0$または$c = 2^d - 1$） | Kingsbury Q-shift（`QSHIFT14_RE` / `QSHIFT14_IM`） | 14 / 14 | 14 / 14 |
| 内側セル（$d \ge 1$、$0 < c < 2^d - 1$） | 両ツリー共通`PACKET`（`QSHIFT14_RE`と同一係数） | 14 / 14 | 14 / 14 |

#### 完全再構成条件

任意の有効な二分木トポロジーに対して、各2チャンネルフィルタバンクは次の完全再構成条件を満たします。

$$H_0(z)G_0(z) + H_1(z)G_1(z) = 2z^{-l}$$

$$H_0(-z)G_0(z) + H_1(-z)G_1(z) = 0$$

#### 参考文献

1. Selesnick, I. W., Baraniuk, R. G., & Kingsbury, N. G. (2005). The dual-tree complex wavelet transform. IEEE Signal Processing Magazine, 22(6), 123-151. https://doi.org/10.1109/MSP.2005.1550194
2. Bayram, I., & Selesnick, I. W. (2008). On the dual-tree complex wavelet packet and M-band transforms. IEEE Transactions on Signal Processing, 56(6), 2298-2310. https://doi.org/10.1109/TSP.2007.916129

#### ライセンス

MIT Licenseです。詳細は[LICENSE](LICENSE)を参照してください。
