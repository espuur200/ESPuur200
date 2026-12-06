# ESPuur200 Decimal Math Engine — Architecture Decision & Development Roadmap

## 1. Background

Decimal Math Engineの調査・PoC・ベンチマークを実施してもらった結果、既存の自前演算エンジン `e200` が、精度、速度、メモリ消費、組み込み環境への適合性において非常に優秀であることが確認できた。

調査報告書をレビューし、さらに歴史的なHP電卓の演算仕様を確認した結果、今後の設計方針および開発リソースの配分を以下のように決定する。

## 2. Product Philosophy

ESPuur200はHP 200LXの完全な互換機を作ることが目的ではない。

HP 200LXが持っていたポケットコンピューターとしての魅力と、HPの科学技術計算用電卓が持っていた操作性、演算品質、信頼性を現代のハードウェアで継承することを目指す。

したがって、HP 200LXの全ての仕様を忠実に再現することよりも、以下を優先する。

- Practical usefulness
- Numerical accuracy
- Numerical robustness
- Predictable behavior
- Responsiveness
- Small resource footprint
- Portability
- Maintainability
- Quality of user experience

HP 200LXとの完全な数値互換性は必須要件としない。

ただし、HP Calcとの挙動の違いは把握し、意図的な設計上の差異として文書化する。

## 3. Architecture Decision: Retain the 12-digit Decimal Engine

### 3.1 Decision

現行の自前十進浮動小数点演算エンジン `e200` を正式な演算エンジンとして継続採用する。

当面、以下は実施しない。

- 16桁への拡張
- decimal128への移行
- decNumberへの置き換え
- libmpdecへの置き換え
- Intel Decimal Floating-Point Math Libraryへの置き換え
- 複数の演算backendを製品版に搭載すること

12桁という仕様を暫定的な妥協ではなく、意図的に選択した製品仕様として扱う。

### 3.2 Rationale

HPの代表的な科学技術計算用電卓は、12桁の十進数値表現を長期間採用してきた。

| Calculator | Stored precision | Intermediate precision |
|---|---:|---:|
| HP-71B | 12 digits (REAL) | 15 digits |
| HP-42S | 12 digits | 15 digits |
| HP-32SII | 12 digits | 15 digits |
| HP-48G/GX | 12 digits | 15 digits |
| HP-35s | 12 digits | 15 digits |
| HP 200LX HP Calc | 16 digits inferred | Not confirmed |
| ESPuur200 e200 | 12 digits | 18 digits for mathematical functions |

中間演算精度は関数や演算によって異なる可能性があるため、一律の保証値として扱わないこと。

HP-32SII、HP-48G/GX、HP-35sなどでは、公式マニュアルによって12桁の数値保持が確認できる。

References:

- HP-32SII User's Guide, Number of Decimal Places
  https://www.manualsdir.com/manuals/99013/hp-32sii.html?page=31

- HP-48G/GX User's Guide
  https://www.manualsdir.com/manuals/631929/hp-48g-graphing-calculator-48gx-graphing-calculator.html?page=50

- HP-42S Owner's Manual
  https://www.manualslib.com/manual/4255227/Hp-Hp-42s.html?page=42

- HP-35s Japanese User's Guide
  https://literature.hpcalc.org/official/hp35s-ug-ja.pdf

HP 200LXのHP Calcについては、今回のConnectivity Packを使った実験で16桁十進演算と整合する結果が得られた。

しかし、HP 200LX実機の全ての演算仕様が確定したわけではない。

また、HP 200LXより後に発売されたHP-35sでも12桁が採用されていることから、12桁は科学技術計算用電卓として十分に合理的な仕様と考える。

ESPuur200の想定用途では、12桁から16桁に拡張することで得られる実用上のメリットは限定的である。

一方、16桁化に伴う多倍長整数演算の導入、数学関数の変更、再検証、保守コストの増加は無視できない。

したがって、現時点では16桁化よりも、12桁演算の品質と電卓アプリケーションとしての完成度を高めることを優先する。

## 4. Confirmed Strengths of e200

今回の調査結果から、e200は以下の強みを持つ。

### Numerical quality

- 十進浮動小数点演算
- 四則演算のランダムテストでcorrectly rounded違反なし
- 数学関数のランダムテストでほぼcorrectly rounded
- YHP historical accuracy testに合格
- Calculator Forensicsの結果がHPの代表的な12桁電卓と一致
- 低金利TVMなどにおいて数値的に安定したアルゴリズムを使用

### Embedded performance

ESP32-S3、240 MHzにおける代表的な測定結果:

| Operation | Median latency |
|---|---:|
| Addition | 4.2 µs |
| Division | 12.1 µs |
| Square root | 16.0 µs |
| exp | 444 µs |
| ln | 263 µs |
| pow | 562 µs |
| sin | 484 µs |
| tan | 501 µs |
| atan | 387 µs |

測定対象となった数学関数のP95 latencyは0.9 ms未満。

### Resource efficiency

| Resource | Measured value |
|---|---:|
| Incremental flash footprint | 22.2 KB |
| Dynamic heap allocation | None in e200 itself |
| Maximum observed task stack usage | 5.7 KB |
| Numeric object size | 16 bytes |

### Reliability

- AddressSanitizerで検出されたエラーなし
- UndefinedBehaviorSanitizerで検出されたエラーなし
- 独立したcontextによる6スレッド並行テストで問題なし
- 決定的テストにおいてHostとESP32-S3の結果が一致

ただし、これらは実施済みテストの範囲内での結果であり、全ての入力に対する数学的な正しさ、メモリ安全性、スレッド安全性を証明したものではない。

今後もこの特性を維持することを重要な開発要件とする。

## 5. Recommended Numerical Specification

以下をESPuur200の標準演算仕様とする。

| Item | Specification | Status |
|---|---|---|
| Numeric engine | e200 | Decided |
| Numeric representation | Decimal floating point | Decided |
| Stored precision | 12 significant decimal digits | Decided |
| Arithmetic result precision | 12 significant decimal digits | Decided |
| Mathematical function internal precision | Current 18-digit approach | Retain |
| Additional intermediate precision | Where numerically justified | Investigate |
| Exponent range | Current ±99 | Retain for now |
| Extended exponent range | ±499 candidate | Investigate |
| Rounding mode | Current half away from zero | Retain pending investigation |
| Display rounding | Independent of stored value | Required |
| Heap allocation | None | Required |
| Binary floating-point fallback | Not permitted implicitly | Required |
| Error handling | Explicit calculator-style errors | Required |
| Portability | Portable C | Required |

### 5.1 Stored precision

数値は12桁の有効数字で保持する。

RPN stack、LAST X、memory registers、Solver variablesなどの数値表現を統一する。

表示桁数を変更しても内部値が変化してはならない。

### 5.2 Intermediate precision

現行の18桁中間演算を維持する。

全ての数学関数について機械的に中間精度を増やすことはしない。

hard-to-round casesなどで精度不足が確認された場合に限り、対象関数のアルゴリズムや中間精度を改善する。

必要に応じてadaptive precisionや、特定の演算だけに追加の整数精度を導入することも検討する。

ただし、heap-freeという特性を維持する。

### 5.3 Display precision

FIX、SCI、ENG、ALLなどの表示モードと、内部演算精度を明確に分離する。

以下を保証する。

- Changing display mode does not modify the stored value.
- Formatting does not modify the RPN stack.
- STO/RCL preserves the intended stored precision.
- LAST X preserves the correct pre-operation value.
- Display rounding does not introduce unintended double rounding.

### 5.4 Rounding mode

現行のhalf away from zeroを直ちにhalf evenへ変更しない。

Connectivity Pack版HP Calcの16桁演算がhalf evenと整合することは、HPの12桁電卓も同じ丸め方式を採用していることを意味しない。

以下の機種の丸め仕様を追加調査する。

- HP-32SII
- HP-42S
- HP-48
- HP-35s
- HP-71B

調査方法:

1. Official manuals
2. Technical documentation
3. ROM or emulator observations where legally available
4. Exact midpoint test cases
5. Positive and negative rounding tests
6. Arithmetic rounding and display roundingの区別

参考テスト:

| Expression | Half away from zero | Half even |
|---|---:|---:|
| 1 + 5e-12 | 1.00000000001 | 1.00000000000 |
| 1.00000000001 + 5e-12 | 1.00000000002 | 1.00000000002 |
| -1 - 5e-12 | -1.00000000001 | -1.00000000000 |
| 9.99999999999 + 5e-12 | 10 | 10 |

上記は12桁精度を前提とする。

実験結果をもとに、現行仕様を維持するか、half evenを採用するかを提案すること。

変更する場合は所有者の判断を得ること。

ユーザー向けに複数の丸めモードを提供する必要性は、具体的なユースケースがない限り低いと考える。

### 5.5 Exponent range

現在の±99を当面維持する。

ただし、16桁化よりも、指数範囲を拡張する方が科学技術計算用途で有益な可能性がある。

以下を調査する。

- HP-32SII、HP-42S、HP-48、HP-35sの指数範囲
- e200内部の指数型
- Overflow and underflow handling
- Mathematical constants
- Argument reduction
- Parsing and formatting
- Serialization compatibility
- Solver intermediate values
- Scientific and engineering notation
- UI display width

指数範囲を±499に拡張した場合の変更工数、性能、メモリ消費、数値精度への影響を評価する。

保存精度と指数範囲は独立した設計事項として扱う。

直ちに製品仕様を変更する必要はない。

### 5.6 Error handling

以下の挙動を明文化する。

- Division by zero
- Domain error
- Overflow
- Underflow
- Invalid input
- Unsupported operation
- Solver convergence failure

IEEE 754のNaNやInfinityを導入すること自体を目的としない。

ユーザーにとって予測可能な電卓としての挙動を優先する。

エラー発生時にRPN stackやmemory registersをどのように扱うかを定義し、回帰テストで保証する。

## 6. Development Resource Allocation

今後のDecimal Math Engine関連の開発リソースは、以下の優先順位で配分する。

これはESPuur200プロジェクト全体ではなく、演算エンジンおよび関連する数値計算機能の開発リソースについての目安である。

| Area | Priority | Suggested allocation |
|---|---|---:|
| Numerical quality and edge cases | P0 | 25% |
| Solver robustness | P0 | 20% |
| Financial and statistical numerical algorithms | P1 | 20% |
| Regression tests and CI | P1 | 15% |
| Numerical specification and HP-style behavior | P1 | 10% |
| Portability, documentation and library modularization | P2 | 10% |
| 16-digit expansion | Deferred | 0% |
| Replacement with external libraries | Deferred | 0% |

上記の配分は厳密な工数予算ではない。

既に実装・検証済みの機能を重複して作らず、現状との差分に基づいて優先順位を調整すること。

## 7. Priority 0: Numerical Quality and Hard-to-Round Cases

現行e200の精度は非常に高い。

しかし、ランダムテストで高いcorrect rounding率を得たことと、全ての入力についてcorrect roundingが保証されることは異なる。

今後は、ランダムテストの件数を単純に増やすよりも、失敗の可能性が高い入力を意図的に生成するテストを重視する。

### 7.1 Hard-to-round cases

12桁の丸め境界に数学的な結果が極めて近くなる入力を探索する。

対象:

- sqrt
- exp
- expm1
- ln
- log10
- log1p
- pow
- sin
- cos
- tan
- asin
- acos
- atan
- atan2

Host環境でmpmath、MPFRなどを利用して候補入力を生成する。

以下を測定する。

- Distance from rounding midpoint
- Expected correctly rounded result
- Actual result
- Error in ULP
- Input parameters
- Intermediate precision where observable
- Failure reproducibility

最悪ケースを永続的な回帰テストとして保存する。

### 7.2 Mathematical function boundaries

特に以下を重点的に検証する。

- exp and expm1 near zero
- ln and log1p near zero or one
- asin and acos near ±1
- atan near zero and at large magnitudes
- tan near singularities
- pow with negative bases and integer exponents
- pow with a base extremely close to one
- sqrt near representational boundaries
- Large and small exponents
- Intermediate overflow and underflow
- Argument reduction for large angles

一律に微小値をゼロとしたり、整数に近い値を整数に置き換えたりする補正は行わない。

### 7.3 Historical HP calculator tests

既存の歴史的テストを恒久的に維持する。

- 1 ÷ 3 × 3
- 1 ÷ 3 × 3 − 1
- YHP 780 reciprocal-square-root test
- Calculator Forensics
- Repeated square root and square
- Generalized reciprocal tests

期待値を以下に分けて管理する。

- Mathematical result
- Correctly rounded sequential result
- Expected display result
- Historical HP observed result

数学的な正解、内部値、表示値、HP互換性を混同しない。

Calculator ForensicsでHP電卓と同じ値が得られたことは有力な検証結果であるが、全ての演算アルゴリズムが同じであることの証明ではない。

## 8. Priority 0: Equation Solver Robustness

ESPuur200の電卓としての差別化を考えると、Equation Solverは極めて重要である。

16桁化よりも、12桁精度のもとで信頼できるSolverを提供することを優先する。

### Investigation and improvement

- Existing Solver implementation review
- Root-finding algorithm selection
- Safeguarded Newton method
- Secant method
- Bisection
- Brent-type hybrid methods
- Initial guess handling
- Search interval expansion
- Numerical derivative estimation
- Adaptive step size
- Convergence criteria
- Domain error recovery
- Discontinuity detection
- False convergence detection
- Multiple root handling

全ての方程式の解を必ず発見できるとは仮定しない。

解が見つからないことと、解が存在しないことを区別する。

### Test cases

| Equation | Expected behavior |
|---|---|
| x² − 2 = 0 | Valid root ±sqrt(2) |
| cos(x) − x = 0 | Approximately 0.739085133215 |
| (x − 1)² = 0 | Repeated root |
| (x − 1)³ = 0 | Flat derivative near root |
| x³ − x = 0 | Multiple roots |
| exp(x) − 2 = 0 | ln(2) |
| ln(x) − 1 = 0 | e |
| x² + 1 = 0 | No real root |
| 1/x = 0 | No finite real root |
| exp(x) = 0 | No finite real root |
| 1/(x − 1) = 0 | No finite root; avoid pole |
| (x − 1)(x − 1.000000001) = 0 | Closely spaced roots |
| 1e-20 × (x − 2) = 0 | Scale-independent convergence |
| 1e20 × (x − 2) = 0 | Scale-independent convergence |

評価項目:

- Root error
- Scaled residual
- Iteration count
- Function evaluation count
- Convergence success rate
- Initial guess sensitivity
- Incorrect success rate
- Failure classification
- On-device execution time

単純な絶対残差だけで収束を判断しない。

関数のスケールや根付近の条件数を考慮する。

また、12桁という有限精度では悪条件問題の解に12桁の正確さを保証できないことを明記する。

## 9. Priority 1: Stable Financial and Statistical Algorithms

数値精度を増やすことよりも、数値的に安定したアルゴリズムを採用することを優先する。

### 9.1 Financial mathematics

現行e200が使用している安定なTVM計算を維持する。

特に低金利での年金係数:

    ((1+i)^N − 1) / i

については、以下の形を利用する。

    expm1(N × log1p(i)) / i

検証対象:

- Zero interest rate
- Near-zero interest rate
- Negative interest rate
- Long repayment period
- Large principal
- Small payment relative to principal
- BEGIN and END modes
- Interest rate solving
- Amortization schedules
- Currency rounding policies

### 9.2 Cash flow analysis

NPVとIRRについて:

- Compensated summation
- Numerically stable discounting
- Multiple IRRs
- No valid IRR
- Repeated roots
- Negative IRR
- Initial guess dependence
- Large cash flow datasets
- Cash flows spanning different orders of magnitude

IRRについては、常に一意の解が存在するという仮定を置かない。

### 9.3 Statistics

以下を比較・検証する。

- Naive summation
- Compensated summation
- Two-pass variance
- Welford's algorithm
- Stable covariance
- Stable linear regression

重点ケース:

- Large offset and small variance
- Mixed magnitude values
- Nearly constant data
- Strong positive and negative correlations
- Near-zero correlation
- Empty data
- Single data point
- Degenerate regression

ただし、12桁の数値保持によって入力時点で失われた情報は、アルゴリズムによって復元できない。

この限界は、数値演算仕様として明記する。

### 9.4 Application-level benchmarks

前回の調査では、個々の数学関数の実機性能は測定できたが、TVM、NPV、IRR、Solver全体のESP32-S3上での実行時間は未測定である。

今後は通信時間を含まないon-device benchmarkを実装する。

暫定性能目標:

| Workload | Target P95 latency |
|---|---:|
| Typical TVM | < 20 ms |
| NPV, 100 cash flows | < 50 ms |
| IRR, 100 cash flows | < 200 ms |
| Typical Equation Solver | < 200 ms |
| Statistics, 1000 observations | Establish baseline |

測定結果に基づいて、実際のユーザー体験に適した性能目標へ調整する。

## 10. Priority 1: Regression Testing and CI

今回の調査で構築したテスト資産は、今後のESPuur200開発において重要な価値を持つ。

一度限りの調査コードとして放置しない。

### 10.1 Maintain independent reference engines

外部の演算ライブラリは、製品に組み込むのではなく、Host側のリファレンスや検証ツールとして利用する。

| Tool | Role |
|---|---|
| Python Fraction / integer arithmetic | Exact arithmetic oracle |
| Independent decimal rounding oracle | Correct rounding verification |
| mpmath | High-precision mathematical reference |
| MPFR | Additional independent reference |
| libmpdec | Mature decimal reference implementation |
| decNumber | Secondary comparison backend |
| HP emulators / Connectivity Pack | Historical behavior reference |

単一のライブラリの結果を無条件に正解としない。

### 10.2 Test tiers

Tier 1: Fast regression tests

- Basic arithmetic
- Known edge cases
- Historical HP tests
- Formatting
- Error handling
- Previously discovered bugs

通常のコード変更時に実行する。

Tier 2: Comprehensive deterministic tests

- All supported mathematical functions
- Boundary cases
- Rounding
- Financial calculations
- Statistics
- Solver
- Serialization
- RPN operation sequences

主要な変更時に実行する。

Tier 3: Extended numerical validation

- Large-scale randomized tests
- Property-based tests
- Hard-to-round searches
- Applicable General Decimal Arithmetic test cases
- Differential testing
- Sanitizer testing

定期的な検証やリリース前に実行する。

Tier 4: Embedded hardware tests

- ESP32-S3 numerical consistency
- Execution latency
- Stack usage
- Heap usage
- Flash footprint
- Watchdog behavior
- Application-level benchmarks

リリース前や数値エンジンの主要変更時に実行する。

### 10.3 Regression prevention

発見された全ての再現可能な不具合について、原則として修正と同時に回帰テストを追加する。

テストケースには以下を記録する。

- Test ID
- Original input
- Expected result
- Original failure
- Reference source
- Applicable numerical specification
- Date discovered

General Decimal Arithmeticの全仕様への準拠を目的としない。

e200の仕様に適用可能なテストを選択し、仕様外のテストは明示的に区別する。

## 11. Priority 1: Numerical Specification Documentation

ESPuur200の演算仕様を、実装を読まなくても理解できるように文書化する。

以下を含める。

- Numeric representation
- Significant digits
- Exponent range
- Rounding policy
- Intermediate precision
- Mathematical constants
- Parsing rules
- Formatting rules
- Error handling
- Special-angle behavior
- Supported mathematical functions
- Known numerical limitations
- Thread-safety requirements
- Memory allocation policy

特に以下の説明を正確にする。

### Decimal arithmetic

十進演算は、0.1や0.01などの有限十進小数を正確に表現できる。

ただし、1/3などの無限循環小数を有限精度で厳密に保持することはできない。

### 1/3 × 3

e200において:

    1 / 3 = 0.333333333333
    (1 / 3) × 3 = 0.999999999999

通常の表示桁数では1に丸められる。

内部値が厳密に1であるとは説明しない。

### HP compatibility

以下を区別する。

- Inspired by HP calculators
- Consistent with traditional 12-digit HP calculators
- Observed compatibility for specific test cases
- Exact numerical compatibility with HP 200LX

最後の項目を製品の保証として掲げない。

既存の`architecture.md`や関連docstringにある「HP Calc computes in binary doubles」という記述は、今回の調査結果に基づいて修正する。

HP 200LX実機について未確認の事項は、Connectivity Packでの観測から推定した内容であることを明示する。

## 12. Priority 2: Standalone Embedded Decimal Math Library

e200はESPuur200内部の電卓専用実装にとどまらず、独立した組み込み用十進数学ライブラリとしても価値を持つ可能性がある。

将来的に以下のようなライブラリとして公開することを検討する。

- 12-digit decimal floating-point arithmetic
- Scientific mathematical functions
- No dynamic memory allocation
- Small flash footprint
- Portable C
- Deterministic resource usage
- Extensive numerical validation
- HP-style numerical behavior

Target platforms:

- ESP32-S3
- Other ESP32 variants
- RP2040 / RP2350
- STM32
- Desktop Linux
- macOS
- Other 32-bit microcontrollers

ただし、独立ライブラリ化のためにESPuur200本体の開発を遅延させない。

まずは自然なモジュール境界を維持し、段階的に依存関係を整理する。

### Recommended separation

    Calculator applications
              |
    RPN / Algebraic / Solver / Finance
              |
    Decimal Math Public API
              |
    e200 Decimal Math Core
              |
    Portable integer arithmetic

Decimal Math Coreは以下に依存しないことが望ましい。

- Display drivers
- Keyboard handling
- ESP-IDF-specific application code
- FreeRTOS-specific application logic
- Filesystem
- Network access
- Calculator GUI

既存コードが既にこの分離を達成している場合は、大規模なリファクタリングを行わない。

## 13. Performance and Resource Budgets

現在のe200の軽量性は重要な設計資産である。

数値品質の改善に伴って、過剰にリソース消費が増えないようにする。

暫定的な予算:

| Metric | Current measured value | Preferred target |
|---|---:|---:|
| Incremental flash | 22.2 KB | Under 32 KB |
| Dynamic heap usage | 0 | 0 |
| Peak task stack | 5.7 KB | Under 8 KB |
| Typical scientific functions, P95 | Under 0.9 ms | Under 2 ms |
| Numeric object size | 16 bytes | Maintain 16 bytes |

上記は厳密な上限ではない。

明確な数値品質の改善や機能上の価値があれば、超過を許容してよい。

その場合は、変更前後の測定値とトレードオフを報告する。

Flash、RAM、Stack、実行時間だけでなく、worst-case execution timeについても実用的な範囲で評価する。

## 14. Deferred Work

以下は現在の開発スコープから外す。

### 16-digit numerical engine

12桁では解決できない実際のユースケースが確認されるまで着手しない。

### decimal128

製品版の標準数値型として採用しない。

高精度リファレンスとしてHost環境で利用することは妨げない。

### External library replacement

既存e200では解決できない重大な品質問題、性能問題、保守問題が確認されない限り、外部ライブラリへの全面置換は行わない。

### Full HP 200LX numerical compatibility

HP 200LXとの16桁単位での完全一致を目標にしない。

既存のHP互換性テストは維持するが、互換性の差異は設計判断として記録する。

### General-purpose arbitrary precision

ESPuur200の標準電卓機能として任意精度演算を提供することは、現時点では目標としない。

## 15. Conditions for Revisiting the 12-digit Decision

将来、以下のような事象が発生した場合は16桁化を再検討する。

- 12桁の保存精度によって実用上重要な入力情報が失われる。
- 数値的に安定したアルゴリズムでもSolverの要求精度を満たせない。
- 金融計算や統計計算において具体的なユーザー要求を満たせない。
- 新しいESPuur200アプリケーションが12桁以上の数値精度を必要とする。
- HP 200LXとの厳密な数値互換性が製品要件になる。
- 16桁化の技術的コストが十分に小さいことが確認される。

単に16桁の方が数学的に高精度であるという理由だけでは、再検討を開始しない。

具体的なユースケースと費用対効果に基づいて判断する。

## 16. Immediate Next Actions

今回の調査成果と既存コードを確認し、以下を実施する。

1. Update architecture documentation to reflect the 12-digit design decision.
2. Correct the outdated claim that HP Calc uses binary double.
3. Document the observed strengths and known limitations of e200.
4. Review existing regression tests and identify coverage gaps.
5. Investigate historical HP rounding behavior.
6. Investigate the feasibility of extending the exponent range without changing the stored precision.
7. Identify opportunities for hard-to-round test generation.
8. Review current Solver, TVM, IRR and statistical algorithms.
9. Design on-device application-level benchmarks.
10. Preserve and integrate the existing numerical test infrastructure.

調査報告書のDecision Matrixについても、加重合計を手作業ではなくスクリプトによって再計算し、表と元データの整合性を確認する。

ただし、外部ライブラリのランキングを作り直すこと自体に大きな開発工数を割かない。

## 17. Expected Deliverables

以下を作成または更新する。

### A. Architecture Decision Record

`docs/adr/ADR-Decimal-Math-Engine.md`

Include:

- Decision
- Context
- Alternatives considered
- Rationale
- Consequences
- Known limitations
- Conditions for revisiting the decision

### B. Numerical Specification

`docs/Decimal_Math_Specification.md`

### C. Development Roadmap

`docs/Decimal_Math_Roadmap.md`

優先順位、既存の実装状況、未実施の項目、工数見積もり、依存関係を整理する。

### D. Regression Test Plan

既存テストを再利用し、不足するケースとCIへの統合方法を整理する。

### E. Documentation updates

既存の`architecture.md`、README、関連コメントについて、今回の調査と矛盾する記述を修正する。

ファイル名や配置場所は既存リポジトリの構造に合わせて調整してよい。

## 18. Working Instructions

まず、既存のソースコード、調査報告書、テスト資産、開発計画を確認すること。

既に実装・検証済みの事項については重複作業を行わない。

この指示の目的は、大規模な演算エンジンの再開発を開始することではない。

今回の調査で得られた知見を正式な設計判断として反映し、今後の開発リソースを、より実用的な価値を生む活動へ集中させることである。

所有者の追加承認なしに以下を変更しないこと。

- Stored numerical precision
- Default rounding mode
- Exponent range
- Public numeric representation
- Persistent data format

明確な不具合修正と既存仕様を維持した品質改善については、適切な回帰テストを追加したうえで進めてよい。

最終的に目指すのは、最も多くの桁数を持つ電卓ではなく、限られた組み込みリソースの中で、高い演算品質、優れた応答性、信頼性、使いやすさを提供する電卓である。

**Keep the precision at twelve digits. Invest in numerical quality, not merely numerical quantity.**
