# ESPuur200 Decimal Math Engine
## 技術調査・PoC実装・演算精度検証・ベンチマーク計画

# 0. 現状と本計画の調整（2026-11-28 追記）

本書の初版はリポジトリの現状を知らずに書かれた。調査開始時点でESPuur200には次が既に存在するため、以下のとおり計画を調整する。本文中の記述と本節が矛盾する場合は本節を優先する。

## 0.1 既にあるもの

- **独自の十進エンジン `e200_dec`**（`core/src/dec.c`, `core/include/e200/dec.h`）: 係数12桁、指数 -99〜+99（HP 200LXの範囲）、各演算は正確な結果の13桁以上を64-bit整数で求めて一度だけ丸める（round half away from zero）。Python `decimal`（12桁、half up）と200,000件のランダム演算で差なし。
- **数学関数 `decmath.c`**: y^x, ln, e^x, log, 10^x, ln(1+x), e^x−1, sin/cos/tan とその逆関数（DEG/RAD/GRAD）、π、n!、組合せ等。内部18桁で計算し12桁へ一度丸める。DEG/GRADは十進で厳密に引数還元、RADは2/πを210桁持つPayne–Hanek還元。`tools/dec_check.py` で mpmath と照合し、634,488件すべて12桁目の1単位以内、うち7件以外はcorrectly rounded。
- **HP Calc全体**（Step 8〜9k）: RPNスタック、TVM、Cash Flows、List Stat、Solver、Plot等がこのエンジン上に構築済み。
- **Oracle D の実測環境**: 所有者の Connectivity Pack 版 HP Calc を DOSBox で自動操作する `tools/hpcalc_compare.py`（75 件、10 桁で全一致）。
- **実機測定**: CoreS3-SEで34件の重いケースがデスクトップと同一桁、最遅はC(400,200)の3.5 ms、他は1 ms未満（sin 1: 0.72 ms）。

## 0.2 調査で判明済みの重要事実

- **Connectivity Pack 版 HP Calc は 16 桁十進（round half even、指数 ±99）で計算する。** 当初は二進 double と考えていた（`architecture.md`）が、本調査で次のように確かめた（`research/decmath/tools/hpcalc_decimal_check.py`）。1/3×3 の表示 9.999999999999999e-1 は 16 桁十進の結果で、double なら 1 になる。0.1+0.2−0.3 は 0、√2²−2 は 0、9° からの forensics テストは 9.00000000003 で、いずれも十進 16 桁と一致し二進とは一致しない。同値は half even で丸められる。したがって Policy D（HP compatibility）は「16 桁・half even・±99 の十進演算＋200LX の表示とエラー規則」と定義する。詳細は `research/decmath/docs/report.md` 第2節を参照。
- T03-001（YHP 780 テスト）は HP の十進電卓世代のテストである。200LX も十進なので同じ種類のテストとして扱えるが、桁数は 12 桁機（HP-17BII 等）と 200LX（16 桁）で異なる。
- 200LX 実機は手元にない。Oracle D は Connectivity Pack 版の観測として記録し、実機とは区別する。

## 0.3 調整後の問い

第2節の問いに加え、最も重要な問いを次とする。

0. **現行の `e200_dec`（12桁）を維持するか、拡張する（16桁等）か、ライブラリ（decNumber等）へ置き換えるか。** 置き換えの利益が、移行コスト（`calc.c`、`calcapps.c`、Solver、表示形式、`calc.txt` の保存形式、既存テスト）を上回るかを判断する。

`e200_dec` を **incumbent backend** として第5節の抽象層に加え、全テストで他候補と同列に比較する。精度プロファイルに **P0: 12桁保存 / 18桁関数内部 / 12桁表示（現行）** を加える。指数範囲は各ライブラリ固有の範囲に加え、Calcの範囲（±99）でも評価する。

## 0.4 範囲と配置

- PoCは `research/decmath/` に独立したCMakeプロジェクトとして置き、トップの `CMakeLists.txt`・`core/`・既存テストは変更しない（第15節の `decimal-math/` の代わり）。
- 第三者ライブラリは `fetch.py` でバージョンとSHA-256を固定して取得し、git-ignoreする（`tools/fetch_mozc.py` と同じ方針）。リポジトリは将来公開されるため、GPLのWP 34Sはコードを取り込まず、読んで参考にするにとどめる。
- Host環境は Linux x86-64（GCC 13）のみ。macOS ARM64はこの開発機にないため対象外とする。
- ESP32-S3はM5Stack CoreS3-SE、ESP-IDF v6.1.1（固定）。クロスコンパイルとサイズ測定は常に行い、実機での実行・計時はボードがUSBに接続されているときのみ行う（ベンチ構成は所有者が切り替えるため、測定前に確認する）。
- 第13節（消費電力）は任意とし、今回は行わない。
- 結論は「どのライブラリを採用するか」に限らず「現行を維持する」も選択肢とする。

# 1. Background

ESPuur200は、HP 200LXの思想を現代のマイクロコントローラーで再現するポケットコンピュータープロジェクトである。

その内蔵アプリケーションとして、HP 200LXのHP Calcを参考にした高機能電卓をC言語で実装することを計画している。

HP Calcの特徴は、単なるRPN電卓ではなく、以下の機能を統合していることである。

- RPN / Algebraic Calculator
- Scientific Calculator
- Business Percentages
- Time Value of Money (TVM)
- Cash Flow Analysis (NPV / IRR)
- Statistics
- Unit Conversion
- Date Calculations
- Equation Solver
- Function Plotting

このプロジェクトでは、UIや機能だけでなく、HP電卓が伝統的に重視してきた数値演算の精度、信頼性、予測可能性も再現したい。

例えば、以下の計算がユーザーの期待通りに表示されることを重視する。

- 0.1 + 0.2 = 0.3
- 1 ÷ 3 × 3 = 1
- √2 × √2 = 2
- 1 / (√(1 / 780))² = 780

ただし、十進浮動小数点演算を採用するだけでは、有限精度に起因する丸め誤差は解消されない。

内部演算精度、表示精度、中間演算の丸め、誤差伝播、数学関数の実装品質を含めて総合的に評価すること。

# 2. Objective

ESP32-S3上で動作する高精度の十進浮動小数点演算エンジンの候補を調査し、実際にビルド、実装、テスト、ベンチマークを行い、ESPuur200に採用すべきライブラリを決定する。

調査だけで終了せず、可能な限り動作するPoCと再現可能な自動テスト環境を構築すること。

最終的には、以下の問いに答えること。

1. ESP32-S3で各ライブラリを利用できるか。
2. HP Calcに必要な数学関数を提供できるか。
3. どの程度の演算精度を達成できるか。
4. HP電卓の歴史的な演算精度テストを通過できるか。
5. RAM、Flash、CPU時間の消費量はどの程度か。
6. decimal64で十分か、decimal128が望ましいか。
7. 内部演算精度と表示精度をどのように設計すべきか。
8. HP 200LXの挙動を再現するCompatibility Modeは実現可能か。
9. ライセンス、保守性、移植性の観点でどれが最適か。

# 3. Target Environment

## 3.1 Embedded target

- MCU: ESP32-S3
- Architecture: Xtensa LX7
- CPU frequency: up to 240 MHz
- Internal SRAM: 512 KB（総容量。アプリケーションで利用できる容量とは区別すること）
- Flash: 16 MB
- PSRAM: 8 MB
- Framework: ESP-IDF v6.1.1 (pinned by the project)
- Language: C
- Operating system: FreeRTOS
- Board: M5Stack CoreS3-SE (the project's first board)
- Compiler: xtensa-esp-elf GCC; no `__int128`

演算エンジンは、可能な限り特定のディスプレイ、GUIフレームワーク、ボードに依存しない構造とする。

## 3.2 Host development environment

以下の環境でも同一コードをビルド、実行できることを目標とする。

- Linux x86-64
- macOS ARM64
- GCC / Clang
- CMake
- CTest
- Python 3

Host環境では高速な自動テスト、大規模ランダムテスト、高精度リファレンスとの比較を行う。

ESP32-S3では移植性、動作確認、メモリ消費、性能測定を行う。

実機が利用できない場合、クロスコンパイルと実機用テストファームウェアの生成までを行い、実機測定結果を捏造しないこと。

# 4. Candidate Libraries

## 4.1 Primary candidates

### A. IBM decNumber

- https://speleotrove.com/decimal/decnumber.html
- https://speleotrove.com/decimal/dnintro.html
- https://github.com/dnotq/decNumber

Investigate:

- decNumber
- decDouble
- decQuad
- decimal64
- decimal128
- Precision and rounding configuration
- Memory allocation
- Thread safety
- ESP32-S3 portability
- Availability of mathematical functions

固定長演算型と汎用decNumber型を混同しないこと。

三角関数などの不足する関数について、追加実装の必要性を調査する。

### B. Intel Decimal Floating-Point Math Library

- https://www.intel.com/content/www/us/en/developer/articles/tool/intel-decimal-floating-point-math-library.html
- https://github.com/xmake-mirror/IntelRDFPMathLib

Investigate:

- BID decimal64
- BID decimal128
- Arithmetic operations
- Transcendental functions
- Trigonometric functions
- 64-bit and 128-bit integer dependencies
- Compiler-specific extensions
- Endianness assumptions
- Xtensa compatibility
- Memory and stack usage
- Official test suite

x86固有のコード、アセンブリ、コンパイラ組み込み関数などへの依存がないか確認する。

必要に応じてFree42のビルド方法も参考にする。

## 4.2 Secondary candidates

### C. WP 34S Math Engine

- https://sourceforge.net/projects/wp34s/
- https://sourceforge.net/p/wp34s/wiki/Home/

Investigate:

- Integration of decNumber
- decn.c
- decn.h
- complex.c
- complex.h
- Mathematical function implementation
- Argument reduction
- Numerical accuracy
- Memory optimization
- GPL license implications

WP 34S全体を移植する必要はない。

演算エンジンとして参考にできる部分、独立して利用できる部分、ライセンス上の制約を明らかにする。

### D. MAPM

- https://github.com/LuaDist/mapm

Investigate:

- Arbitrary-precision decimal arithmetic
- Trigonometric functions
- Logarithmic functions
- Dynamic memory allocation
- Thread safety
- Embedded portability
- License

### E. libmpdec

- https://www.bytereef.org/mpdecimal/
- https://www.bytereef.org/mpdecimal/doc/libmpdec/index.html

Investigate:

- Arbitrary-precision decimal arithmetic
- 32-bit architecture support
- Correct rounding
- Memory consumption
- Performance at 16 and 34 digits
- Missing mathematical functions

### F. LibBF

- https://www.bellard.org/libbf/

Investigate:

- Decimal arithmetic
- Binary arithmetic
- Decimal / binary conversion
- Availability of transcendental functions for each numeric representation
- Embedded portability

### G. libqalculate-esp32

- https://github.com/lucasser/libqalculate-esp32

参考候補として、ESP32への移植方法、有理数演算、式評価などを調査する。

## 4.3 Reference implementations

- Free42: https://thomasokken.com/free42/
- SwissMicros DM42
- WP 34S
- HP 200LX HP Calc
- HP 100LX / 200LX Connectivity Pack Calculator

## 4.4 Baseline

比較対象として以下も実装する。

- Standard C float
- Standard C double
- Standard C math.h

floatおよびdoubleは主に比較対象であり、最初から採用対象とはしない。

ただし実測の結果、性能や精度が十分である場合は、その事実も報告すること。

各ライブラリのバージョン、取得元、コミットID、ライセンスを記録すること。

# 5. Software Architecture

以下のアーキテクチャを基本とする。

    HP Calc Application
            |
    Calculator Engine
            |
    Decimal Math Abstraction Layer
            |
    +---------------------------+
    | decNumber backend         |
    | Intel Decimal backend     |
    | MAPM backend              |
    | libmpdec backend          |
    | double baseline           |
    +---------------------------+
            |
    Host / ESP-IDF Platform

アプリケーション層が特定ライブラリのAPIや数値表現に直接依存しないようにする。

共通インターフェースを定義する。

    decimal_init()
    decimal_from_string()
    decimal_to_string()
    decimal_copy()
    decimal_add()
    decimal_sub()
    decimal_mul()
    decimal_div()
    decimal_neg()
    decimal_abs()
    decimal_inv()
    decimal_sqrt()
    decimal_cbrt()
    decimal_pow()
    decimal_exp()
    decimal_expm1()
    decimal_ln()
    decimal_log10()
    decimal_log1p()
    decimal_sin()
    decimal_cos()
    decimal_tan()
    decimal_asin()
    decimal_acos()
    decimal_atan()
    decimal_atan2()
    decimal_sinh()
    decimal_cosh()
    decimal_tanh()
    decimal_floor()
    decimal_ceil()
    decimal_trunc()
    decimal_round()
    decimal_compare()
    decimal_quantize()
    decimal_is_nan()
    decimal_is_inf()
    decimal_is_zero()
    decimal_get_status()
    decimal_clear_status()

必要に応じてAPIを追加・変更してよい。

各backendのnative機能と、wrapperで追加実装した機能を区別すること。

未対応の関数は明示的にUnsupportedとし、暗黙にdoubleへ変換しないこと。

doubleへの変換を利用する実験を行う場合は、別backendまたは明示的なオプションとして扱う。

# 6. Numerical Precision Policy

以下の精度プロファイルを比較する。

| Profile | Working precision | Display precision |
|---|---:|---:|
| P0 | 12 digits (functions 18 internally; current `e200_dec`) | 12 digits |
| P1 | 7 digits | 7 digits |
| P2 | 16 digits | 12 digits |
| P3 | 16 digits | 16 digits |
| P4 | 34 digits | 12 digits |
| P5 | 34 digits | 16 digits |
| P6 | 34 digits | 34 digits |
| P7 | 50 digits | 16 digits |
| P8 | 100 digits | 34 digits |

50桁、100桁については対応する任意精度ライブラリのみで評価する。

次の精度を区別すること。

- Stored precision: レジスタや変数に保存する精度
- Working precision: 演算中の精度
- Intermediate precision: 数学関数内部の中間演算精度
- Display precision: ユーザーに表示する精度

次の演算ポリシーを比較する。

### Policy A: Full internal precision

内部精度を保持し、表示時のみ丸める。

### Policy B: Round after every operation

各演算の完了時に指定した桁数へ丸める。

### Policy C: Extended intermediate precision

数学関数の内部では追加のguard digitsを使用し、関数の結果を保存精度に丸める。

### Policy D: HP compatibility

HP 200LXの実機またはConnectivity Pack版で確認した挙動を再現する。

HP電卓の世代によって演算仕様が異なる可能性があるため、HP-15C、HP-42S、HP 200LXなどを同一の仕様と仮定しないこと。

HP 200LXの内部精度、指数範囲、丸め方式については公式マニュアルと実機を優先して確認すること。

34桁演算のほうが常にHP互換性に優れるとは限らない。

# 7. Rounding and Error Policy

以下の丸めモードを対応可能な範囲で評価する。

- Round half even
- Round half up
- Round half down
- Round toward zero
- Round toward positive infinity
- Round toward negative infinity
- Round away from zero

以下の状態を検出、記録する。

- Inexact
- Rounded
- Overflow
- Underflow
- Subnormal
- Division by zero
- Invalid operation
- Clamped
- Domain error
- Unsupported operation

演算ライブラリの内部ステータスと、電卓のユーザー向けエラー表示は分離すること。

例えばIEEE 754上ではInfinityになる演算でも、HP互換モードではエラーメッセージが必要かもしれない。

数学関数に対して一律に微小値をゼロにする処理や、整数に近い値を整数に置換する処理を行わないこと。

このような補正は正当な微小値を破壊する可能性がある。

# 8. Reference and Oracle Strategy

テストの正解を以下の4種類に分類する。

## Oracle A: Exact mathematical result

数学的に厳密な値。

例:

- 0.1 + 0.2 = 0.3
- 2 × 3 = 6
- 25! = 15511210043330985984000000

Pythonの整数やFractionを使用する。

## Oracle B: Correctly rounded result

指定された十進精度と丸めモードに従った正解。

Python decimalを用いて、各演算ステップを個別にシミュレートする。

Python decimalがlibmpdecを使用している点に注意し、libmpdec自体を検証する際には公式テストデータなど独立した参照値も利用する。

## Oracle C: High-precision numerical reference

数学関数、金融計算、数値解析など。

Host環境で以下を使用する。

- Python mpmath
- MPFR / gmpy2
- Python decimal
- Python fractions

原則として100～200桁程度でリファレンス値を計算する。

丸め境界に近い場合や巨大な角度の三角関数では、必要に応じて参照精度を増やし、参照値が収束していることを確認する。

十進文字列を一度binary doubleへ変換してからリファレンスを生成してはならない。

## Oracle D: Legacy HP observed result

HP 200LXのHP CalcまたはConnectivity Pack版から得た実測結果。

以下を記録する。

- Device / software version
- Calculation mode
- Display mode
- Decimal places
- Angle mode
- RPN keystrokes
- Intermediate displayed values
- Final displayed value
- Error message
- Test date
- Source of observation

アクセスできない実機の結果を推測して期待値にしてはならない。

Not measuredまたはPendingとして管理する。

# 9. Accuracy Metrics

全ての数値テストについて、可能な範囲で以下を記録する。

- Mathematical expected result
- Correctly rounded expected result
- Actual raw result
- Actual formatted result
- Absolute error
- Relative error
- Error in decimal ULP
- Correct significant digits
- Display match
- HP compatibility match
- Status flags
- Execution time

定義:

    absolute_error = abs(actual - reference)

    relative_error = abs(actual - reference) / abs(reference)

参照値がゼロの場合はrelative errorを使用せず、absolute errorを使用する。

ULPは比較する数値形式、精度、指数範囲における最小刻み幅として定義する。

十進正規数に対するULPと、ゼロ、subnormal、指数範囲の境界に対するULPを適切に区別する。

基本演算ではcorrect roundingを期待する。

数学関数ではライブラリが保証する精度と実測誤差を分けて評価する。

Correctly rounded、faithfully rounded、display-compatibleを混同しないこと。

# 10. Test Suite

以下のテストを最低限実装する。

各テストケースに一意なIDを付与し、JSONまたはCSVなどの機械可読形式で管理すること。

## T01: Basic Decimal Arithmetic

| Expression | Mathematical expected result |
|---|---|
| 0.1 + 0.2 | 0.3 |
| 0.3 - 0.2 | 0.1 |
| 0.3 - 0.1 - 0.2 | 0 |
| 0.1 + 0.1 + 0.1 | 0.3 |
| 0.7 + 0.1 | 0.8 |
| 0.1 × 0.1 | 0.01 |
| 0.1 × 0.2 | 0.02 |
| 0.3 ÷ 0.1 | 3 |
| 0.01 ÷ 0.1 | 0.1 |
| 1.23 + 4.56 | 5.79 |
| 1.23 × 4.56 | 5.6088 |
| 10 ÷ 4 | 2.5 |
| 100 ÷ 8 | 12.5 |
| -2 × -3 | 6 |
| -2 × 3 | -6 |
| -2 ÷ -3 | 2/3 |
| 0 × 123456789 | 0 |
| 1 ÷ 1 | 1 |
| 123456789 × 1 | 123456789 |
| 123456789 - 123456789 | 0 |

Measure:

- Exact decimal representation
- Correct rounding
- Unexpected binary floating-point contamination
- Sign handling
- Representation of trailing zeros

## T02: Repeating Decimal and Reciprocal Tests

| Expression | Mathematical expected result |
|---|---|
| 1 ÷ 3 | 0.333... |
| 1 ÷ 3 × 3 | 1 |
| 2 ÷ 3 × 3 | 2 |
| 1 ÷ 7 × 7 | 1 |
| 1 ÷ 9 × 9 | 1 |
| 1 ÷ 11 × 11 | 1 |
| 1 ÷ 13 × 13 | 1 |
| 1 ÷ 17 × 17 | 1 |
| 1 ÷ 19 × 19 | 1 |
| 10 ÷ 3 × 3 | 10 |
| 1 ÷ 81 × 81 | 1 |
| 1 ÷ 97 × 97 | 1 |
| 1 ÷ (1 ÷ 3) | 3 |
| 1 ÷ (1 ÷ 7) | 7 |
| (1 ÷ 3) + (1 ÷ 3) + (1 ÷ 3) | 1 |
| (1 ÷ 3 × 3) - 1 | 0 |
| (1 ÷ 7 × 7) - 1 | 0 |

重要:

有限精度の演算では、数学的期待値とcorrectly roundedな逐次演算の期待値が異なる場合がある。

例えば、精度pで1/3を丸めて保存すると、その後3を掛けた内部結果がp桁の9になる場合がある。

表示時に1となることと、内部値が厳密に1であることは別々に検証する。

追加テストとして、整数n = 2～10000について以下を自動実行する。

- (1 / n) × n
- 1 / (1 / n)

誤差分布、最大誤差、display match率を算出する。

## T03: Historical HP / YHP Calculator Accuracy Tests

### T03-001: YHP catalog accuracy test

Expression:

    1 / (sqrt(1 / 780))^2

Expected mathematical result:

    780

Reported historical HP display result:

    780.0000000

RPN keystrokes:

    780
    1/x
    SQRT
    x²
    1/x

演算順序を変更したり、数式を代数的に簡略化したりしてはならない。

各演算を独立した電卓操作として実行する。

以下をそれぞれ保存する。

1. Input: 780
2. Reciprocal
3. Square root
4. Square
5. Reciprocal
6. Final raw result
7. Final displayed result

Reference:

https://www.tylor.jp/HP製RPN電卓の特長

これは横河・ヒューレット・パッカードの製品カタログに掲載されていたと二次資料が報告しているテストである。

可能であれば当時のカタログ原本を探すこと。

原本が確認できない場合は、その旨を記録する。

### T03-002: Historical HP repeating decimal test

    1 / 3 × 3

Reported display:

    1.000000000

### T03-003: Generalized YHP test

以下の各nについて実行する。

    1 / (sqrt(1 / n))^2

n:

    2, 3, 5, 7, 10, 11, 17, 37, 99,
    100, 101, 123, 780, 999, 1024, 9999,
    123456789, 0.1, 0.01, 1e-20, 1e20

Mathematical expected result:

    n

追加でn = 1～10000について一括実行する。

### T03-004: Trigonometric torture test

DEG mode:

    sin(atan(cos(atan(tan(89°))))) 

各逆三角関数の戻り値もDEG modeとして扱う。

このような複合三角関数テストに加え、歴史的に使用されてきたcalculator torture testを調査し、正確な式、出典、参照値を検証してから追加する。

### T03-005: Repeated square root and square

Start with 2.

1. Apply square root 10 times.
2. Apply square 10 times.

Mathematical expected result:

    2

Repeat for:

- 5 iterations
- 10 iterations
- 20 iterations
- 50 iterations

Also test:

- 0.1
- 3
- 10
- 780
- 1e20
- 1e-20

誤差増幅の測定に使用する。

繰り返し平方根によって内部値が1へ丸められ、情報が不可逆に失われる可能性があることを考慮する。

全ケースで数学的期待値と完全一致することを要求するのではなく、精度の限界を評価する。

## T04: Square Root, Cube Root and Power

| Expression | Mathematical expected result |
|---|---|
| sqrt(0) | 0 |
| sqrt(1) | 1 |
| sqrt(4) | 2 |
| sqrt(0.04) | 0.2 |
| sqrt(2) | High-precision oracle |
| sqrt(2)² | 2 |
| sqrt(3)² | 3 |
| sqrt(10)² | 10 |
| sqrt(780)² | 780 |
| sqrt(1e-100) | 1e-50 |
| sqrt(1e100) | 1e50 |
| sqrt(-1) | Domain error in real mode |
| cbrt(8) | 2 |
| cbrt(-8) | -2 |
| cbrt(0.001) | 0.1 |
| cbrt(2)³ | 2 |
| 2^10 | 1024 |
| 2^-10 | 0.0009765625 |
| 10^-30 | 1e-30 |
| 10^30 | 1e30 |
| 2^0.5 | sqrt(2) |
| 9^0.5 | 3 |
| 0.25^0.5 | 0.5 |
| (-2)^3 | -8 |
| (-2)^4 | 16 |
| (-2)^0.5 | Domain error in real mode |
| 0^0 | Record defined policy |
| 0^-1 | Division by zero or equivalent |
| 1^1000000 | 1 |
| (1.000000000000001)^1000000 | High-precision oracle |

負数の非整数べき乗、整数指数の認識、0^0の仕様差を確認する。

## T05: Rounding and Quantization

Test exact decimal inputs:

    0.005
    0.015
    0.025
    0.035
    1.005
    1.015
    2.675
    9.995
    99.995

期待値の例:

| Input | Decimal places | Half even | Half up |
|---|---:|---:|---:|
| 1.005 | 2 | 1.00 | 1.01 |
| 1.015 | 2 | 1.02 | 1.02 |
| 2.675 | 2 | 2.68 | 2.68 |
| 2.685 | 2 | 2.68 | 2.69 |
| -1.005 | 2 | -1.00 | -1.01 |
| 9.995 | 2 | 10.00 | 10.00 |
| 2.5 | 0 | 2 | 3 |
| 3.5 | 0 | 4 | 4 |
| -2.5 | 0 | -2 | -3 |

丸め境界の前後も検証する。

    1.004999999999999
    1.005000000000000
    1.005000000000001

正数、負数、ゼロ、極小数、極大数について、各丸めモードをテストする。

### Double rounding test

    1.2451

Case A:

- Round directly to 2 decimal places, half even.
- Expected: 1.25

Case B:

- Round to 3 decimal places, half even.
- Round again to 2 decimal places, half even.
- Expected: 1.24

内部丸めと表示丸めを重ねることでdouble roundingが発生しないか調査する。

## T06: Cancellation and Loss of Significance

| Expression | Mathematical expected result |
|---|---|
| (1e15 + 1) - 1e15 | 1 |
| (1e16 + 1) - 1e16 | 1 |
| (1e20 + 1) - 1e20 | 1 |
| (1e30 + 1) - 1e30 | 1 |
| (1e33 + 1) - 1e33 | 1 |
| (1e34 + 1) - 1e34 | 1 |
| (1 + 1e-15) - 1 | 1e-15 |
| (1 + 1e-16) - 1 | 1e-16 |
| (1 + 1e-33) - 1 | 1e-33 |
| (1 + 1e-34) - 1 | 1e-34 |

期待される逐次演算結果は精度設定に依存する。

例えば34桁、round half evenの場合:

- (1e33 + 1) - 1e33 = 1
- (1e34 + 1) - 1e34 = 0

これは必ずしもライブラリの不具合ではなく、有限精度の結果である。

次の数値解析上の典型的な問題も検証する。

### Cancellation in square root

    sqrt(1 + x) - 1

Compare with:

    x / (sqrt(1 + x) + 1)

x:

    1e-5, 1e-10, 1e-15, 1e-20, 1e-30, 1e-34

### Difference of square roots

    sqrt(x + 1) - sqrt(x)

Compare with:

    1 / (sqrt(x + 1) + sqrt(x))

x:

    1e5, 1e10, 1e20, 1e30

### Quadratic equation

    x² - 1e8 × x + 1 = 0

通常の解の公式と、桁落ちを回避する安定なアルゴリズムを比較する。

Evaluate:

- Small root accuracy
- Large root accuracy
- Residual
- Forward error

## T07: Accumulation and Error Propagation

| Test | Mathematical expected result |
|---|---|
| Add 0.1 10 times | 1 |
| Add 0.1 1000 times | 100 |
| Add 0.01 100000 times | 1000 |
| Add 1/3 3000 times | 1000 |
| Multiply by 1.01 100 times | 1.01^100 |
| Multiply by 1.01 10000 times | 1.01^10000 |
| Multiply and divide by 3 alternately | Original value |
| Multiply and divide by 7 alternately | Original value |
| Add and subtract 0.1 alternately | Original value |

Compare:

- Sequential summation
- Pairwise summation
- Kahan compensated summation
- Neumaier compensated summation

対象データ:

- 全て同一の値
- 大きな値と小さな値の混合
- 正負が交互に現れる値
- Magnitude順の昇順、降順
- Randomized order

例:

    [1e20, 1, -1e20]

Mathematical expected result:

    1

測定項目:

- Error growth versus operation count
- Sensitivity to operation order
- Performance cost of compensated algorithms

## T08: Exponential and Logarithmic Functions

| Expression | Mathematical expected result |
|---|---|
| exp(0) | 1 |
| exp(1) | e |
| exp(-1) | 1/e |
| ln(1) | 0 |
| ln(e) | 1 |
| ln(exp(1)) | 1 |
| exp(ln(2)) | 2 |
| log10(1) | 0 |
| log10(10) | 1 |
| log10(1000) | 3 |
| log10(0.001) | -3 |
| ln(0) | Negative infinity or domain error |
| ln(-1) | Domain error in real mode |
| exp(100) | High-precision oracle |
| exp(-100) | High-precision oracle |

小さい引数に対する安定性を重点的に検証する。

    exp(x) - 1
    expm1(x)
    ln(1 + x)
    log1p(x)

x:

    ±1e-2
    ±1e-5
    ±1e-10
    ±1e-15
    ±1e-20
    ±1e-30
    ±1e-34

期待値は高精度リファレンスで計算する。

expやlnを組み合わせただけの実装と専用関数の違いを測定する。

これらの関数は金融計算の低金利領域においても重要である。

## T09: Trigonometric Functions

### Exact or special angles in DEG mode

| Expression | Mathematical expected result |
|---|---|
| sin(0°) | 0 |
| sin(30°) | 0.5 |
| sin(45°) | sqrt(2)/2 |
| sin(60°) | sqrt(3)/2 |
| sin(90°) | 1 |
| sin(180°) | 0 |
| sin(270°) | -1 |
| sin(360°) | 0 |
| cos(0°) | 1 |
| cos(30°) | sqrt(3)/2 |
| cos(60°) | 0.5 |
| cos(90°) | 0 |
| cos(180°) | -1 |
| cos(270°) | 0 |
| cos(360°) | 1 |
| tan(0°) | 0 |
| tan(45°) | 1 |
| tan(90°) | Undefined |
| tan(135°) | -1 |
| tan(180°) | 0 |
| sin(-30°) | -0.5 |
| cos(-60°) | 0.5 |

角度単位変換によって導入される誤差と、三角関数自体の誤差を分離する。

数学的に厳密なDEG modeの特殊角を処理する専用実装も検討する。

### RAD mode

    sin(0)
    sin(pi / 6)
    sin(pi / 2)
    sin(pi)
    cos(pi / 2)
    cos(pi)
    tan(pi / 4)

数学的なπと有限精度のπ定数を区別する。

有限精度のπを入力したsin(pi)が微小な非ゼロ値になることを、無条件に不具合と判定しない。

使用したπの桁数を記録する。

### Inverse trigonometric functions

| Expression | Expected DEG result |
|---|---|
| asin(0) | 0 |
| asin(0.5) | 30 |
| asin(1) | 90 |
| asin(-1) | -90 |
| acos(1) | 0 |
| acos(0.5) | 60 |
| acos(0) | 90 |
| acos(-1) | 180 |
| atan(0) | 0 |
| atan(1) | 45 |
| atan(-1) | -45 |

atan2については全象限を検証する。

    atan2(1, 1)
    atan2(1, -1)
    atan2(-1, -1)
    atan2(-1, 1)
    atan2(0, 1)
    atan2(0, -1)
    atan2(1, 0)
    atan2(-1, 0)
    atan2(0, 0)

signed zeroについても対応可能な範囲で評価する。

## T10: Trigonometric Edge Cases

### Near singularity

    tan(89°)
    tan(89.9°)
    tan(89.99°)
    tan(89.999999°)
    tan(89.999999999999°)
    tan(90°)
    tan(90.000000000001°)
    tan(90.000001°)
    tan(91°)

特異点の左右で符号が正しく変化するか確認する。

数学的な特異点と、有限精度の引数変換によって発生する巨大な有限値を区別する。

### Argument reduction

| Expression | Expected result |
|---|---|
| sin(360000030°) | 0.5 |
| cos(360000060°) | 0.5 |
| sin(360000000000030°) | 0.5 |
| sin(360000000000000000030°) | 0.5 |
| sin(-360000030°) | -0.5 |

入力精度が低い場合、角度の下位桁が入力段階で失われることがある。

入力丸めとargument reductionの誤差を分離して測定する。

RAD modeでは以下も評価する。

    sin(1e10)
    sin(1e20)
    sin(1e30)
    sin(1e100)
    cos(1e100)

高精度oracleの精度が十分であることを確認する。

### Near inverse function domain boundary

    asin(1 - 1e-15)
    asin(1 - 1e-30)
    asin(1)
    asin(1 + 1e-15)
    asin(1 + 1e-30)

入力時の丸めによって1になる場合と、domain errorになる場合を区別する。

## T11: Mathematical Identities

Evaluate the numerical residual of:

    sin(x)^2 + cos(x)^2 - 1

    tan(x) - sin(x)/cos(x)

    exp(x) × exp(-x) - 1

    ln(a × b) - ln(a) - ln(b)

    ln(a^b) - b × ln(a)

    sinh(x)^2 - cosh(x)^2 + 1

    cosh(x) - (exp(x) + exp(-x))/2

    sinh(x) - (exp(x) - exp(-x))/2

    atan(x) + atan(1/x) - pi/2

各式について成立条件を満たす引数のみを使用する。

期待値は数学的にはゼロだが、残差の大きさは有限精度や問題の条件数に依存する。

巨大な引数や極小値についても評価する。

数学的恒等式が成立しない定義域をテスト失敗と誤認しないこと。

## T12: Exponent Range, Overflow and Underflow

IEEE decimal64:

- Precision: 16 digits
- Maximum adjusted exponent: +384
- Minimum normal adjusted exponent: -383
- Minimum positive subnormal: 1e-398

IEEE decimal128:

- Precision: 34 digits
- Maximum adjusted exponent: +6144
- Minimum normal adjusted exponent: -6143
- Minimum positive subnormal: 1e-6176

上記について公式仕様を確認したうえでテストする。

Test:

- Maximum finite value
- Minimum normal value
- Minimum positive subnormal
- Just below minimum normal
- Just above maximum finite
- Overflow by multiplication
- Overflow by exponentiation
- Underflow by division
- Underflow by exponentiation
- Gradual underflow
- Rounding from subnormal to normal
- Rounding from finite to infinity
- Rounding from subnormal to zero

具体例:

    1e384 × 10
    1e-398 / 10
    1e6144 × 10
    1e-6176 / 10

各テストは対応する数値形式で実行する。

汎用decNumberではcontextの指数範囲が同一になるよう設定するか、別プロファイルとして記録する。

## T13: Special Values and Invalid Operations

    1 / 0
    -1 / 0
    0 / 0
    0 × Infinity
    Infinity - Infinity
    Infinity / Infinity
    Infinity + 1
    NaN + 1
    NaN × 0
    sqrt(-1)
    ln(-1)
    ln(0)
    asin(2)
    acos(-2)
    0^0
    0^-1

Additional cases:

- Positive zero
- Negative zero
- Quiet NaN
- Signaling NaN
- Positive infinity
- Negative infinity
- Comparison with NaN
- Equality of +0 and -0
- Min / max involving NaN

全ライブラリがIEEE 754の特殊値をサポートするとは限らないため、仕様上の未対応と実装不具合を区別する。

演算エラーがESP32のクラッシュ、ハング、watchdog resetを引き起こさないことを確認する。

## T14: Number Parsing and Formatting

入力テスト:

    0
    -0
    +0
    00000123
    001.2300
    .5
    -.5
    5.
    +1.23
    -1.23
    1e10
    1E-10
    1e+100
    1.234567890123456789012345678901234

異常入力:

    ""
    "."
    "+"
    "-"
    "1.2.3"
    "1e"
    "1e+"
    "abc"
    "12abc"
    "1e999999999999999999999999"
    extremely long numeric strings

Test formatting modes:

- FIX
- SCI
- ENG
- General
- Full internal precision
- Configurable display digits
- Trailing-zero suppression
- Thousands separator
- Decimal separator
- Negative zero handling

各表示モードで以下を重点評価する。

- 0.999999999999から1への繰り上がり
- 9.999999から10への繰り上がり
- 999999から1e6への切り替え
- Scientific notationの指数繰り上がり
- Engineering notationの指数が3の倍数であること
- Very small nonzero values
- Display width overflow

Round-trip test:

    parse → format full precision → parse

元の値が正確に復元されることを確認する。

表示用に丸めた文字列の再入力では元の内部値が復元されない場合があるため、別のテストとする。

## T15: Financial Calculation — Basic

### Percentage calculations

| Test | Expected result |
|---|---|
| 200 × 10% | 20 |
| 200 increased by 10% | 220 |
| 200 decreased by 10% | 180 |
| Percentage change from 100 to 120 | 20% |
| Percentage change from 120 to 100 | -16.666...% |
| Cost 80, selling price 100, margin | 20% |
| Cost 80, selling price 100, markup | 25% |
| Price 100 increased by 10%, then decreased by 10% | 99 |

Edge cases:

- Zero cost
- Zero original value
- Negative margin
- Negative price
- Percentage greater than 100%
- Extremely small percentage

### Currency rounding

    1000.05 × 0.1

税額、金額の丸めを単独でテストする。

- Round per transaction
- Round after aggregation
- Half even
- Half up
- Truncation

実際の税制を特定せず、純粋な数値演算として評価する。

## T16: Time Value of Money (TVM)

END mode, periodic interest rate i as a fraction:

    FV + PV × (1+i)^N
       + PMT × ((1+i)^N - 1)/i = 0

i = 0の場合:

    FV + PV + N × PMT = 0

BEGIN modeでは年金項に追加の(1+i)を掛ける。

符号規約を明示する。

| Case | Parameters | Expected result |
|---|---|---|
| Simple investment | PV=-1000, i=10%, N=1, PMT=0 | FV=1100 |
| Compound investment | PV=-1000, i=10%, N=2, PMT=0 | FV=1210 |
| Zero interest | PV=-1000, i=0, N=10, FV=0 | PMT=100 |
| Negative interest | PV=-1000, i=-10%, N=1, PMT=0 | FV=900 |
| Monthly mortgage | PV=100000, annual nominal rate=6%, N=360, FV=0 | PMT≈-599.550525 |
| END annuity | PV=0, PMT=-100, i=10%, N=2 | FV=210 |
| BEGIN annuity | PV=0, PMT=-100, i=10%, N=2 | FV=231 |

正確な期待値は高精度oracleで生成すること。

Test all unknown variables:

- Solve for N
- Solve for I/Y
- Solve for PV
- Solve for PMT
- Solve for FV

Edge cases:

- N = 0
- N = 1
- Very large N
- i = 0
- i approaching zero
- Negative interest rate
- i approaching -100%
- Invalid rates
- Very large PV
- Very small PMT
- Zero payment
- No valid solution
- Multiple possible solutions
- Fractional periods where supported

特に以下を比較する。

    ((1+i)^N - 1)/i

vs.

    expm1(N × log1p(i))/i

低金利における桁落ち、収束性、演算速度を測定する。

## T17: Cash Flow, NPV and IRR

NPV:

    NPV(r) = sum(CF[t] / (1+r)^t)

| Cash flow | Rate | Expected NPV |
|---|---:|---:|
| [-100, 110] | 10% | 0 |
| [-1000, 1210] | 0% | 210 |
| [-1000, 1100] | 10% | 0 |
| [-1000, 0, 1210] | 10% | 0 |
| [-100, 30, 40, 50] | 0% | 20 |
| [-100, 60, 60] | 10% | 4.132231404958677... |

IRR cases:

| Cash flow | Expected IRR |
|---|---|
| [-100, 110] | 10% |
| [-1000, 0, 1210] | 10% |
| [-100, 100] | 0% |
| [-100, 90] | -10% |
| [-100, 230, -132] | 10% and 20% |
| [-100, 200, -100] | 0%, repeated root |
| [-100, -50, -20] | No admissible real IRR |
| [100, 50, 20] | No admissible real IRR |
| [0, 0, 0] | Indeterminate |

Test:

- Multiple IRRs
- No solution
- Repeated roots
- Very large cash flows
- Very small cash flows
- Cash flows spanning different magnitudes
- Zero rate
- Negative rate
- Rate approaching -100%
- 100 periods
- 1000 periods
- Repeated cash-flow groups

Evaluate:

- Root accuracy
- NPV residual
- Iteration count
- Convergence rate
- Dependence on initial guess
- Failure classification
- Execution time

複数のIRRが存在する場合、単一の期待値だけを正解としない。

HP互換モードでは実機の初期値依存性や解の選択方法を調査する。

## T18: Statistics and Regression

Test data:

    [1, 2, 3, 4, 5]

Expected:

- Count: 5
- Sum: 15
- Mean: 3
- Sum of squares: 55
- Population variance: 2
- Sample variance: 2.5
- Population standard deviation: sqrt(2)
- Sample standard deviation: sqrt(2.5)

### Numerically difficult dataset

    [1e12+1, 1e12+2, 1e12+3, 1e12+4, 1e12+5]

Expected mathematical population variance:

    2

Expected mathematical sample variance:

    2.5

Compare:

- Naive single-pass variance
- Two-pass variance
- Welford's algorithm
- Compensated summation

### Linear regression

Data:

    x = [1, 2, 3, 4, 5]
    y = [3, 5, 7, 9, 11]

Expected:

- Slope: 2
- Intercept: 1
- Correlation coefficient: 1
- R²: 1

Additional cases:

- Perfect negative correlation
- Near-zero correlation
- Constant X
- Constant Y
- Single observation
- Empty dataset
- Repeated values
- Large offsets
- Very small variance
- Mixed magnitude values
- 1000 observations
- 10000 observations

ライブラリの精度だけでなく、統計アルゴリズムの安定性も評価する。

## T19: Equation Solver

以下の方程式の数値解を求める共通テストハーネスを作成する。

| Equation | Expected roots |
|---|---|
| x - 2 = 0 | 2 |
| 2x + 3 = 0 | -1.5 |
| x² - 2 = 0 | ±sqrt(2) |
| x² - 4 = 0 | ±2 |
| x³ - 8 = 0 | 2 |
| (x - 1)² = 0 | 1 |
| (x - 1)³ = 0 | 1 |
| x³ - x = 0 | -1, 0, 1 |
| exp(x) - 2 = 0 | ln(2) |
| ln(x) - 1 = 0 | e |
| cos(x) - x = 0 | 0.739085133215160641... |
| x² + 1 = 0 | No real root |
| exp(x) = 0 | No finite real root |
| 1/x = 0 | No finite real root |
| 0 × x = 0 | Infinitely many solutions |

追加ケース:

- Nearly repeated roots
- Very small derivative
- Discontinuous functions
- Root close to a pole
- Extremely flat functions
- Poor initial guesses
- Very large and very small roots
- Multiple roots
- Domain errors during iteration

例:

    (x-1)(x-1.000000001) = 0

    (x-1)/(x-1) = 0

後者はx=1が定義域外であり、有効な解は存在しない。

Compare:

- Bisection
- Newton-Raphson
- Secant
- Brent or safeguarded hybrid method

測定項目:

- Root error
- Function residual
- Iteration count
- Number of function evaluations
- Convergence success rate
- Dependence on initial conditions
- Detection of false convergence

PoCの目的は数値演算ライブラリの評価である。HP CalcのSolver全体や数式パーサーを完成させる必要はない。

## T20: Mathematical Constants

Verify constants:

- pi
- e
- ln(2)
- ln(10)
- sqrt(2)
- sqrt(3)
- Euler-Mascheroni constant, if supported

以下を調査する。

- Stored precision
- Working precision
- Correctly rounded representation
- Generation algorithm
- Conversion method

C言語のdouble定数を介して生成していないことを確認する。

特に次のような実装は禁止する。

    decimal_from_double(M_PI)

34桁精度のエンジンで利用するπは、十分な桁数の文字列または高精度演算から生成すること。

## T21: Official Decimal Arithmetic Test Suites

以下の公式テストスイートを調査し、可能な限り利用する。

### General Decimal Arithmetic Testcases

- https://speleotrove.com/decimal/dectest.html
- https://speleotrove.com/decimal/dtnotes.html

対象:

- Addition
- Subtraction
- Multiplication
- Division
- Square root
- Quantize
- Compare
- Conversion
- Rounding
- Overflow
- Underflow
- Special values
- Context parameters

### Intel Decimal test suite

Intelライブラリに付属するテストデータとテストランナーを調査する。

公式テストに対して、native library APIとabstraction layerの両方を可能な範囲で検証する。

Report:

- Total cases
- Executed cases
- Passed cases
- Failed cases
- Skipped cases
- Unsupported cases
- Failure reasons

テストをスキップした場合は理由を記録し、スキップをPassに含めないこと。

## T22: Randomized and Property-Based Testing

ランダムな十進数を生成する。

Distribution:

- Uniform decimal significands
- Log-uniform exponents
- Positive and negative numbers
- Values near zero
- Values near integers
- Values near rounding boundaries
- Maximum precision inputs
- Subnormal values
- Extreme exponents

Host環境で最低以下を実施する。

- 100000 random arithmetic cases
- 10000 random transcendental cases per supported function where practical
- 10000 random parsing / formatting cases
- 10000 randomized operation sequences

乱数seedを固定し、再現可能にする。

Property tests:

- a + 0 = a
- a × 1 = a
- a - a = 0
- a + b = b + a
- a × b = b × a
- abs(a) >= 0
- abs(-a) = abs(a)
- sqrt(a) >= 0 for nonnegative a
- floor(a) <= a
- ceil(a) >= a
- parse(format(a)) = a, for lossless formatting

特殊値、signed zero、overflow、入力丸めなどの成立条件を考慮する。

結合則、分配則、逆演算の一致などは浮動小数点演算では一般に厳密には成立しないため、無条件のPass/Failテストではなく誤差評価に用いる。

## T23: RPN Operation Sequence Testing

RPN電卓の最小限のテストエンジンを作成する。

以下を備える。

- X, Y, Z, T registers
- ENTER
- Stack lift
- Stack drop
- LAST X
- CHS
- SWAP
- ROLL
- STO
- RCL

HP 200LX固有のスタック挙動はマニュアルまたは実機で確認する。

特に次を検証する。

- Display rounding does not modify X
- STO retains the intended internal precision
- RCL restores the original stored value
- LAST X retains the correct pre-operation value
- Stack operations do not introduce conversion errors
- Failed operations do not unexpectedly corrupt registers

Example sequence:

    1 ENTER 3 ÷ 3 ×

Observe:

- Raw X
- Displayed X
- LAST X
- Stack state

Then:

    1 -

Observe whether the result is:

- Exactly zero
- Small negative number
- Small positive number
- Display-rounded zero

表示上1になったことだけで、内部演算結果が1であるとは判断しないこと。

## T24: State, Persistence and Memory Safety

Test:

- Copying numeric values
- In-place arithmetic
- Aliasing input and output
- Serialization
- Deserialization
- Repeated allocation and deallocation
- Concurrent calculations in multiple tasks
- Independent rounding contexts
- Independent status flags
- Invalid input handling
- Repeated initialization

Host環境で可能な範囲で以下を使用する。

- AddressSanitizer
- UndefinedBehaviorSanitizer
- Valgrind
- ThreadSanitizer

ESP32では以下を確認する。

- Heap integrity
- Stack overflow
- Watchdog reset
- Memory leak
- Allocation failure handling
- PSRAM availability
- Operation without PSRAM

任意精度の数値入力によって無制限にRAMが消費されないよう、入力長や最大精度に合理的な制限を設けること。

# 11. Performance Benchmark

## 11.1 Operations

以下の各演算を個別に測定する。

- Number parsing
- Number formatting
- Addition
- Subtraction
- Multiplication
- Division
- Reciprocal
- Square root
- Power with integer exponent
- Power with noninteger exponent
- exp
- expm1
- ln
- log10
- log1p
- sin
- cos
- tan
- asin
- acos
- atan
- atan2
- TVM
- NPV
- IRR
- Statistics
- Solver

## 11.2 Benchmark datasets

各演算を以下の入力グループで測定する。

- Typical calculator inputs
- Full precision inputs
- Very small values
- Very large values
- Values near domain boundaries
- Expensive worst-case candidates

Examples:

    sqrt(2)
    sqrt(1e100)
    ln(2)
    ln(1.000000000000001)
    exp(1)
    exp(100)
    sin(30°)
    sin(89.999999°)
    sin(1e100 radians)
    pow(1.000001, 1000000)

## 11.3 Measurement method

ESP32-S3ではesp_timer_get_time()等を使用する。

短時間の演算については多数回のバッチ実行や適切なcycle counterを用いる。

原則として:

- Basic arithmetic: 10000～100000 iterations
- Transcendental functions: 1000 iterations
- Financial calculations: 100～1000 iterations
- Solver: 100 iterations

実行時間が長い場合は反復回数を調整してよい。

測定ループ内では以下を行わない。

- Serial output
- File I/O
- GUI rendering
- Wi-Fi communication
- Logging
- Unnecessary number formatting

演算結果をchecksumなどに使用し、コンパイラによる演算の除去や定数畳み込みを防止する。

固定入力の繰り返しだけでなく、事前生成した複数入力による測定も行う。

以下を記録する。

- Minimum latency
- Median latency
- Mean latency
- P95 latency
- P99 latency
- Maximum observed latency
- Standard deviation
- Operations per second

P95、P99を報告する際は十分なサンプル数を確保する。

タイマーおよび測定ループのオーバーヘッドも測定する。

## 11.4 Build configurations

Compare:

- Debug
- Release
- -O2
- -O3
- -Os
- LTO enabled / disabled
- 160 MHz
- 240 MHz
- Internal RAM
- PSRAM where applicable

高速化オプションによって数値仕様やエラー処理が変化していないか、精度テストを再実行する。

特にbinary baselineにおけるfast-mathの使用有無を明示する。

# 12. Memory Footprint

Measure:

- Size of numeric object
- .text size
- .rodata size
- .data size
- .bss size
- Linked firmware size
- Incremental backend flash size
- Static RAM usage
- Heap usage
- Peak heap usage
- Allocation count
- Largest allocation
- Peak task stack usage
- Stack high-water mark
- Memory fragmentation
- PSRAM usage

比較時には同じ最小限のESP-IDFファームウェアをbaselineとし、ライブラリを追加したことによる増分を測定する。

以下の数値データ保持ケースも評価する。

- 4 RPN registers
- 4 RPN registers + LAST X
- 100 storage registers
- 1000 statistical data points
- 10000 statistical data points
- 1000 cash flows
- Solver working variables

固定長の数値型については構造体の実際のsizeofを確認する。

任意精度ライブラリでは構造体本体だけでなく、参照先の動的割り当て領域も含めて測定する。

# 13. Power Consumption (Optional Hardware Benchmark)

実機とNordic Power Profiler Kit II (PPK2)が利用可能な場合、電流と消費エネルギーを測定する。

Measure:

- Idle current
- Active current during arithmetic
- Active current during transcendental functions
- Peak current
- Energy per operation
- Energy per TVM calculation
- Energy per IRR calculation
- Energy per Solver operation

演算開始と終了をGPIOで通知する。

短時間の処理はバッチ実行して計測する。

Wi-Fi、Bluetooth、LCDバックライトなどの影響を可能な限り排除する。

内部バッテリーの充放電の影響を避け、測定系の電源供給条件を確認する。

USB接続からの意図しない給電によって測定値が変化しないよう注意する。

単位:

- mA
- mW
- µJ / operation
- mJ / calculation

処理時間が短いライブラリが必ずしも最小エネルギーとは限らないため、可能なら実測する。

# 14. Provisional Acceptance Criteria

以下は暫定目標であり、実測後に妥当性を再評価する。

## Numerical requirements

| Item | Target |
|---|---|
| Basic arithmetic | Correctly rounded for supported specifications |
| Exact representable decimal cases | 100% pass |
| Official applicable decimal tests | 100% pass or documented exceptions |
| Historical YHP 780 test | Display matches 780 at selected HP-style precision |
| 1/3 × 3 | Display matches 1 at selected HP-style precision |
| Mathematical functions | Within documented accuracy guarantees |
| General well-conditioned scientific calculations | Target 12–16 reliable displayed digits |
| Rounding tests | 100% pass for supported modes |
| Parsing and lossless formatting | 100% round-trip pass |
| Error handling | No crash or undefined behavior |

Correctly roundedを保証しない数学関数に対しては、最初の評価目安として1～2 decimal ULPを検討する。

ただし、この値を満たさない場合でも、条件数、ライブラリ仕様、用途を考慮して評価する。

一般的な12～16桁表示の目標は、全ての数学関数や悪条件問題について12～16桁の精度を保証するという意味ではない。

## Performance requirements

ESP32-S3 240 MHzでの暫定目標:

| Operation | Target latency |
|---|---:|
| Add / Subtract | < 100 µs |
| Multiply | < 200 µs |
| Divide | < 500 µs |
| Square root | < 2 ms |
| sin / cos / tan | < 5 ms |
| ln / exp | < 5 ms |
| General power | < 10 ms |
| TVM | < 20 ms |
| NPV, 100 cash flows | < 50 ms |
| IRR, 100 cash flows | < 200 ms |
| Typical Solver operation | < 200 ms |
| Number formatting | < 1 ms |

一般的な入力に対するP95 latencyを目標値と比較する。

極端な入力に対する処理時間は別途報告する。

## Memory requirements

| Item | Preferred target |
|---|---:|
| Incremental flash footprint | < 512 KB |
| Peak additional internal RAM | < 64 KB |
| Calculator operation task stack | < 16 KB |
| Persistent heap growth | 0 |
| PSRAM dependency for ordinary operations | None |

これらは厳密なハードウェア上限ではなく、HP Calcを他のESPuur200アプリケーションと共存させるための暫定的な設計予算である。

# 15. Repository Structure

既存のリポジトリ構造を確認し、既存コードを壊さない範囲で以下を参考に構成する。

    decimal-math/
    ├── README.md
    ├── CMakeLists.txt
    ├── include/
    │   └── decimal_math.h
    ├── src/
    │   ├── decimal_math.c
    │   └── backends/
    │       ├── backend_decnumber.c
    │       ├── backend_intel.c
    │       ├── backend_double.c
    │       └── backend_mapm.c
    ├── third_party/
    ├── tests/
    │   ├── cases/
    │   │   ├── arithmetic.json
    │   │   ├── historical_hp.json
    │   │   ├── rounding.json
    │   │   ├── transcendental.json
    │   │   ├── edge_cases.json
    │   │   ├── finance.json
    │   │   ├── statistics.json
    │   │   └── solver.json
    │   ├── official/
    │   ├── oracle/
    │   │   ├── generate_reference.py
    │   │   └── requirements.txt
    │   ├── test_runner.c
    │   └── property_tests.py
    ├── benchmarks/
    │   ├── benchmark_runner.c
    │   └── analyze_results.py
    ├── platforms/
    │   ├── host/
    │   └── esp32s3/
    ├── tools/
    ├── results/
    │   ├── host/
    │   └── esp32s3/
    └── docs/
        ├── research.md
        ├── precision_policy.md
        ├── hp_compatibility.md
        ├── benchmark_report.md
        └── recommendation.md

ライブラリ本体を変更する場合は、upstreamとの差分を明確に管理する。

第三者コードのライセンスファイルを保持する。

# 16. Test Case Data Format

Use a machine-readable schema similar to:

    {
      "id": "YHP-001",
      "category": "historical_hp",
      "description": "YHP catalog reciprocal-square-root test",
      "input": "780",
      "operations": [
        {"op": "reciprocal"},
        {"op": "sqrt"},
        {"op": "square"},
        {"op": "reciprocal"}
      ],
      "mathematical_expected": "780",
      "expected_display": "780.0000000",
      "display_format": {
        "mode": "FIX",
        "decimal_places": 7
      },
      "working_precision": 34,
      "rounding": "half_even",
      "reference_type": "mathematical_and_historical",
      "hp_reference_status": "secondary_source",
      "capture_intermediate_results": true
    }

数値をJSONのnumberとして保存せず、原則として文字列で保存する。

JSONパーサーによるbinary doubleへの変換を防ぐためである。

実行結果にも以下を含める。

    {
      "test_id": "YHP-001",
      "backend": "backend_name",
      "backend_version": "version",
      "precision": 34,
      "rounding": "half_even",
      "actual_raw": "...",
      "actual_display": "...",
      "reference_raw": "...",
      "mathematical_expected": "780",
      "absolute_error": "...",
      "relative_error": "...",
      "ulp_error": "...",
      "display_match": true,
      "status_flags": [],
      "elapsed_us": 0,
      "result": "PASS"
    }

上記はschemaの例であり、実測結果ではない。

elapsed_usなどの測定値は実行時に生成すること。

# 17. Execution Plan

## Phase 0: Environment and existing code inspection

- Inspect current repository.
- Identify existing ESP-IDF environment.
- Identify available host compilers.
- Identify available ESP32-S3 boards.
- Check license and dependency constraints.
- Create a detailed implementation plan.

## Phase 1: Research and dependency setup

- Obtain and inspect candidate libraries.
- Verify licenses.
- Document supported functions.
- Document build requirements.
- Identify platform-specific code.
- Pin versions.
- Create reproducible dependency acquisition scripts.

## Phase 2: Host proof of concept

優先順位:

1. decNumber
2. Intel Decimal
3. double baseline
4. MAPM or libmpdec
5. Other candidates where useful

実装:

- Common API
- String conversion
- Basic arithmetic
- Precision selection
- Error handling
- Basic test runner

最初にT01～T03を実行して比較する。

## Phase 3: Extended mathematical functions

- Scientific math functions
- Trigonometric functions
- Degree/radian conversion
- Rounding and formatting
- Extended precision handling
- Missing function investigation

## Phase 4: Accuracy test suite

- Implement T01～T24.
- Integrate official test suites.
- Generate high-precision references.
- Run deterministic test cases.
- Run randomized test cases.
- Analyze numerical failures.
- Classify unsupported functions.

## Phase 5: ESP32-S3 port

- Add ESP-IDF build configuration.
- Cross-compile each primary backend.
- Resolve portability problems.
- Measure binary size.
- Run smoke tests on hardware if available.
- Run the same deterministic tests used on host.
- Compare host and target results.

## Phase 6: Benchmarking

- Execution latency
- Throughput
- Flash consumption
- RAM consumption
- Stack consumption
- Heap fragmentation
- Optional power consumption

## Phase 7: HP compatibility investigation

- Read HP 200LX User's Guide.
- Examine HP Calc numerical settings.
- Run available tests on HP 200LX or Connectivity Pack.
- Record raw observations.
- Compare display and operation sequences.
- Propose compatibility settings.

## Phase 8: Final evaluation

- Summarize all results.
- Identify numerical weaknesses.
- Identify portability limitations.
- Recommend a default backend.
- Recommend a fallback backend.
- Recommend working and display precision.
- Recommend rounding policy.
- Recommend further improvements.

# 18. Final Report

最終報告書には以下を含める。

## 18.1 Feature matrix

各ライブラリについて:

- Supported mathematical functions
- Native decimal representation
- Supported precision
- Exponent range
- Rounding modes
- Error flags
- Thread safety
- Dynamic allocation
- License
- Host build status
- ESP32-S3 build status
- Hardware execution status

## 18.2 Accuracy comparison

テストカテゴリ別に:

- Number of tests
- Pass
- Fail
- Unsupported
- Skipped
- Maximum absolute error
- Maximum relative error
- Maximum ULP error
- Median ULP error
- Display match rate
- HP compatibility match rate

Basic arithmeticとtranscendental functionsの結果を分ける。

全体の平均だけでなく、worst casesとその発生条件を報告する。

## 18.3 Historical HP test comparison

少なくとも以下を独立した比較表にまとめる。

| Test | Backend | Precision | Raw result | Display result | Error |
|---|---|---|---|---|---|
| 1/3 × 3 | | | | | |
| 1/3 × 3 - 1 | | | | | |
| YHP 780 | | | | | |
| sqrt(2)² | | | | | |
| Repeated sqrt/square | | | | | |

各バックエンドの中間演算結果も保存する。

## 18.4 Performance comparison

演算別に:

- Median
- P95
- P99
- Worst observed latency
- Flash footprint
- Peak heap
- Peak stack

decimal64とdecimal128についても比較する。

## 18.5 Failure analysis

失敗ケースを以下に分類する。

- Actual library bug
- Wrapper implementation bug
- Incorrect reference
- Expected finite-precision limitation
- Unsupported operation
- Incorrect rounding configuration
- Argument reduction error
- Numerical instability of algorithm
- HP compatibility mismatch
- Platform-specific problem
- Performance limitation

## 18.6 Decision matrix

暫定評価ウェイト:

| Criterion | Weight |
|---|---:|
| Numerical accuracy and robustness | 25% |
| Mathematical function coverage | 20% |
| HP compatibility | 15% |
| ESP32-S3 portability | 15% |
| Performance | 10% |
| Memory footprint | 5% |
| License and maintainability | 10% |

各項目を1～5で評価し、評価根拠を明記する。

未測定の項目はN/Aとする。

不足する測定結果によってランキングが変化する可能性がある場合は、暫定結論として扱う。

# 19. Research References

## Decimal arithmetic

- General Decimal Arithmetic
  https://speleotrove.com/decimal/

- decNumber
  https://speleotrove.com/decimal/decnumber.html

- Decimal Arithmetic Testcases
  https://speleotrove.com/decimal/dectest.html

- Intel Decimal Floating-Point Math Library
  https://www.intel.com/content/www/us/en/developer/articles/tool/intel-decimal-floating-point-math-library.html

- mpdecimal
  https://www.bytereef.org/mpdecimal/

## HP calculators

- HP 200LX User's Guide
  https://www.primostudio.pl/nfsk/komputery/hp200lx/hp200lx_man.pdf

- HP 100LX / 200LX Connectivity Pack User's Guide
  https://literature.hpcalc.org/items/2264

- HP製RPN電卓の特長
  https://www.tylor.jp/HP製RPN電卓の特長

- HP-15C Advanced Functions Handbook
  https://www.hp.com/ctg/Manual/c03308725.pdf

- HP Palmtop Paper
  https://www.palmtoppaper.com/

- Free42
  https://thomasokken.com/free42/

- WP 34S
  https://sourceforge.net/projects/wp34s/

## Additional numerical analysis research

Research the following:

- William Kahan's work on calculator arithmetic
- IEEE 754 decimal floating-point arithmetic
- Correct rounding
- Guard digits
- Catastrophic cancellation
- Argument reduction
- Compensated summation
- Stable financial mathematics
- Stable root-finding algorithms
- Historical calculator torture tests

追加の歴史的な電卓テストを発見した場合は、式の出典と正確な演算順序を確認したうえでテストに追加する。

# 20. Working Instructions

- Do not stop at a literature survey.
- Implement working code.
- Run the tests.
- Preserve reproducibility.
- Do not fabricate benchmark results.
- Do not silently replace decimal calculations with binary floating-point calculations.
- Do not assume that all historical HP calculators behave identically.
- Do not classify every finite-precision difference as a bug.
- Do not modify existing unrelated application code.
- Keep third-party library licenses intact.
- Avoid unnecessary dependencies.
- Prefer portable C implementations.
- Document all platform-specific modifications.
- Document compiler options.
- Keep tests independent from the calculator GUI.
- Preserve raw numerical results.
- Make the test suite extensible.
- Keep unsupported, skipped, and failed tests distinct.
- Commit logical changes separately if working in a Git repository and permitted to do so.
- When encountering a blocker, investigate alternatives and proceed with other independent tasks.

最初から全候補ライブラリを完全移植することを必須としない。

まずdecNumber、Intel Decimal、double baselineを優先し、実際に得られた情報に基づいて他候補への投資を判断する。

最終的な目的は、ベンチマークそのものではなく、ESPuur200のHP Calcに安心して採用できる数値演算エンジンを決定することである。

最終報告書は日本語で作成し、ソースコード、関数名、テストID、技術用語、コードコメントは原則として英語とする。

まず現在の環境とリポジトリを確認し、Phase 0から実施を開始せよ。