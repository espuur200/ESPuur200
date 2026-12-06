# ESPuur200 Decimal Math Engine 調査報告

対象: `docs/Decimal_Math_Engine.md`（第0節で現状に合わせて調整済み）の調査依頼。
実施: 2026-11-28〜29。Host は Linux x86-64（GCC 13.3）、実機は M5Stack CoreS3-SE（ESP32-S3、240 MHz、ESP-IDF v6.1.1、GCC 15.2）。実機は PPK2 給電・XIAO 経由 UART0 の bench 構成で計測した。

数値はすべて `research/decmath/results/` の生データから再生成できる（`tools/make_tables.py` が `results/tables.md` を作る）。この報告の表はそこからの抜粋である。

---

## 0. 結論

1. **HP 200LX の HP Calc は 16 桁十進演算である（二進 double ではない）。** Connectivity Pack 版を DOSBox で動かして確かめた（第2節）。既存の `architecture.md`「HP Calc compared」と依頼書初版の「二進 double」という記述は誤りだった。HP Calc の挙動は「16 桁・round half even・指数 ±99 の十進」で説明でき、IEEE decimal64 の精度と丸めに 200LX の指数範囲を組み合わせたものに一致する。
2. **現行エンジン `e200`（12 桁）は、測定したすべての軸で最良か、それに準じる。** 四則演算は 10 万件で全て correctly rounded、関数 25 種は各 1 万件で最大 0.5000000x ulp（ほぼ全件 correctly rounded）。ESP32-S3 で sin 0.48 ms、pow 0.56 ms（中央値）、全関数が P95 で 0.9 ms 未満、増分フラッシュ 22 KB、ヒープ不使用、スタック 5.7 KB。HP の 12 桁電卓（HP-42S、32SII、48、28S、71B）と calculator forensics の結果 8.99999864267 が一致する。弱点は桁数だけである。HP Calc の 16 桁とは 13 桁目以降が合わず、13 桁以上の入力は保持できない。
3. **ライブラリの中では decNumber と libmpdec が実用候補で、Intel と MAPM は不適である。**
   - **Intel BID**: 増分フラッシュ 2.34 MB と内部 RAM 34 KB（const でない表が `.data` に載る）。decimal128 の超越関数は内部で二進に変換するため 2〜48 ulp ずれる。GCC 13 の -O2 で `pow` が無限ループする（UB）。GCC 14 以降はそのままではビルドできない。
   - **MAPM**: スレッド間でヒープを破壊する。使用後も内部ヒープを 168 KB 保持し続ける。sin(1e100) などで大きな誤差を出す。
4. **decimal128（34 桁）は不要である。** HP 互換の観点では HP Calc と桁が合わなくなるだけで、ESP32-S3 では 16 桁の 2〜3 倍遅い（decNumber の pow は全桁入力で 15.9 ms と目標 10 ms を超える）。
5. **推奨:**
   - **既定 backend は当面 `e200` を維持する。** 移行の必要を示す精度上・性能上の問題は見つからなかった。
   - **HP 200LX と桁単位で一致させたいなら、16 桁十進へ移るのが唯一の方法になる。** その場合の第一候補は libmpdec（16 桁・half even・指数 ±99 に設定）、速度とヒープ不使用を優先するなら decNumber とする。どちらも三角関数は持たないため、本調査で書いた wrapper（`src/generic.c`、ランダム試験で correctly rounded）か `decmath.c` の手法を移植する必要がある。
   - **12 桁と 16 桁のどちらを採るかは所有者の判断事項**とする（第11節）。

---

## 1. 方法

- **抽象化層** `include/dm.h`: context ごとに backend・精度・丸めを持ち、数値は slot に置く。値は十進文字列でのみ出入りし、double を経由しない。各演算を backend が native / wrapper / unsupported のどれで扱うかを返す。
- **backend 7 種**: `e200`（`core/src` を直接コンパイル）、`double`（C double と libm。二進の比較対象）、`decnumber`（decNumber 型、任意精度）、`intel64`・`intel128`（BID）、`mpdec`（libmpdec）、`mapm`。
- **wrapper** `src/generic.c`: ライブラリに欠ける関数（三角・逆三角・双曲線・expm1・log1p・cbrt・度単位）を、そのライブラリ自身の十進演算で作る。精度を上げられる backend では「精度＋10 桁で計算して最後に 1 回だけ丸める」（Policy C）。度単位は 360・90 による剰余を十進で厳密にとる。π は mpmath で生成した 1050 桁の文字列から必要な桁だけを読む。
- **Oracle**:
  - A は Fraction による厳密値。
  - B は整数演算だけで実装した丸め（`oracle.round_fraction`）。Python decimal は libmpdec そのものなので、libmpdec の検証に使わないためである。
  - C は mpmath で、精度を引数の指数に応じて増やし、収束を確認する。
  - D は DOSBox 上の HP Calc。
- **テスト**:
  - T01〜T14 と T23（JSON 491 件 × 16 profile。`results/host/summary.md`）。
  - T22（四則 10 万、関数 1 万 × 25 種、parse 1 万、性質 1 万、演算列 1 万）。T02・T03 の n=1〜10000 sweep。
  - T21: speleotrove dectest 31,798 件と Intel 公式 readtest 119,993 件。
  - T15〜T19（アプリ層）。T24（ASan・UBSan、6 スレッド並行）。
- **実機**: 同じ line protocol を実機ファームウェアに実装した（`platforms/esp32s3`）。決定的ケースも実機で実行し、Host と比較した（第12節）。ベンチマークは CPU cycle counter で 1 呼び出しずつ計測し、計測自体のオーバーヘッドを差し引く。typical / full / extreme の 3 データセットで、backend ごとに再起動して heap とスタックの high-water mark を取る。
- **ライブラリの版**（`fetch.py` で URL と SHA-256 を固定）:
  - decNumber ICU 3.68（ICU License）
  - Intel RDFP Math Library 2.0 Update 2（BSD-3-Clause）
  - libmpdec 4.0.1（BSD-2-Clause）
  - MAPM 4.9.5a、LuaDist の d3627e8（MAPM 独自の freeware license）
  - dectest 2.62

---

## 2. HP Calc（HP 200LX）の演算方式

`tools/hpcalc_decimal_check.py` で、16 桁十進と二進 double で答えが分かれる計算を HP Calc に打ち込んだ（Scientific 11 で読み取り）。

| 計算 | HP Calc | 16 桁十進（half even） | binary double |
|---|---|---|---|
| sin→cos→tan→atan→acos→asin（9°から） | 9.00000000003e0 | 9.000000000029361 | 8.99999999983257 |
| 0.1 + 0.2 − 0.3 | 0 | 0 | 5.55e-17 |
| 1 ÷ 3 × 3 − 1 | −1e-16 | −1e-16 | 0 |
| √2² − 2 | 0 | 0 | 4.44e-16 |
| 1.000000000000003 × 1.5 − 1.5 | 4e-15 | 4e-15（half up なら 5e-15） | — |
| 1 ÷ 3 − 0.3333333333333333 | 3e-16 | — | — |

- 4 件とも 16 桁十進と一致し、二進とは一致しない。
- 同値（タイ）は half even で丸められる。
- 最後の行から、入力は先頭の 0 を含めて 16 文字までであることがわかる。
- 指数範囲 ±99 は既存調査（`architecture.md`）のとおりである。
- 二次資料の Mike Sebastian の calculator forensics 表も「HP 200LX Solver 9.000000000029361」としており、16 桁十進の値（本調査の decNumber/16・Intel64 の結果）と完全に一致する。同じ表で HP の 12 桁電卓は 8.99999864267 であり、これは `e200` の結果と完全に一致する。

既存の比較（`hpcalc_compare.py`、75 件を 10 桁で照合）は両者の桁数差を許容していたため、問題にならなかった。ただし docstring と `architecture.md` の「HP Calc computes in binary doubles」は直す必要がある。直すかどうかは所有者に任せ、本調査では変更していない。

---

## 3. Feature matrix（18.1）

| | e200 | decNumber | Intel BID | libmpdec | MAPM | double |
|---|---|---|---|---|---|---|
| 表現 | 12 桁係数 + 指数（u64） | 可変長 decNumber（DECDPUN=3） | decimal64/128 BID | 可変長、heap | 可変長、heap | binary64 |
| 精度 | 12 固定 | 1〜999,999,999 | 16 / 34 固定 | 実質無制限 | 無制限 | 約 15.9 |
| 指数範囲 | ±99（200LX） | 設定可（±999,999,999 まで） | ±384 / ±6144 | 設定可 | 実質無制限 | ±308 |
| 丸めモード | half away のみ | 7 種（05up を含む 8 種） | 5 種（half down と up なし） | 8 種 | half up のみ | 4（関数は nearest のみ） |
| 状態フラグ | 失敗の種類のみ（Inexact なし） | GDA 全種 | IEEE 5 種 | GDA 全種 | なし（stderr に出力） | fenv |
| NaN・∞・signed zero | なし（200LX と同じくエラー） | あり | あり | あり | なし | あり |
| sqrt・exp・ln・log10・pow | native | native（sqrt・exp・ln・log10 は常に half even） | native（二進経由） | native（allcr で correctly rounded） | native | native |
| 三角・逆三角 | native（DEG・RAD・GRAD） | なし → wrapper | native（RAD のみ） | なし → wrapper | native | native |
| 度単位の厳密化 | native（sin 180° = 0） | wrapper | wrapper（64 は 128 経由） | wrapper | wrapper | なし（sin 180° = 1.2e-16） |
| expm1・log1p | native | wrapper | native | wrapper | wrapper | native |
| 双曲線・cbrt | なし | wrapper | native | wrapper | native | native |
| 動的確保 | なし | なし（呼び出し側の固定長、内部で時々 malloc） | なし | あり（成長のみ） | あり（グローバル cache） | なし |
| スレッド（context を分けた場合） | 安全 | 安全 | 安全（by-value・非 global 構成） | 安全 | **ヒープ破壊** | 安全 |
| License | 自前 | ICU（許容型） | BSD-3 | BSD-2 | 独自 freeware | — |
| Host build | ✓ | ✓ | ✓（-fwrapv 必須） | ✓ | ✓ | ✓ |
| ESP32-S3 build | ✓ | ✓ | ✓（gnu17、stdlib.h の強制 include、DPML を ia32 設定、silent mode） | ✓（CONFIG_32 + ANSI） | ✓ | ✓ |
| 実機実行 | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |

LibBF、WP 34S、libqalculate-esp32 は文献調査のみとした。WP 34S は GPL で、リポジトリを公開する予定のため取り込まない。WP 34S の数学関数は decNumber 上に自前で書かれたものである（decn.c）。本調査の `generic.c` も同じ設計（decNumber に関数を足す）であり、その実現可能性と精度は第4節で実測している。

---

## 4. 精度（18.2）

### 4.1 基本演算

| 試験 | 結果 |
|---|---|
| 四則と sqrt、各 10 万件（16 profile） | 全 profile で correctly rounded 違反 0（double は「最も近い double」で判定） |
| 演算列、各 1 万列 × 8 段 | 違反 0（MAPM だけ 2 件と 1 件の二重丸め） |
| parse、各 1 万件 | 全 backend で correctly rounded、round trip 失敗 0 |
| 性質（a+0=a、交換則、floor≤a 等） | 全 backend で成立 |
| 決定的ケース（`summary.md`） | e200、decNumber、libmpdec は FAIL 0。Intel64 は FAIL 1（pow）、Intel128 は 13、MAPM は 2〜5、double は 29 |

GDA の仕様差: decNumber と libmpdec では、sqrt・exp・ln・log10 は context の丸めモードに関わらず half even で丸められる。Intel は IEEE どおり丸めモードに従う。

### 4.2 数学関数（各 1 万のランダム引数、最大 ulp と correctly rounded の割合）

| 関数 | e200/12 | double | decNumber/16 | decNumber/34 | Intel64 | Intel128 | libmpdec/34 | MAPM/34 |
|---|---|---|---|---|---|---|---|---|
| exp | 0.50（99.9%） | 0.94 | 0.50（100%） | 0.50 | 0.50 | 1.57（84.8%） | 0.50 | 0.50 |
| ln | 0.50（100%） | 0.89 | 0.58（99.0%） | 0.55（99.4%） | 0.50 | 1.78 | 0.50 | 0.50 |
| pow | 0.50（100%） | 0.99 | 0.51 | 0.51 | **35.6** | **47.9** | 0.50 | 0.50 |
| sin | 0.50 | 0.98 | 0.50 | 0.50 | 0.50 | 2.91（60.6%） | 0.50 | 0.50 |
| tan | 0.50 | 1.08 | 0.50 | 0.50 | 0.50 | 3.04 | 0.50 | **476** |
| sind | 0.50 | ∞（sin 180° ≠ 0） | 0.50 | 0.50 | 0.50 | 5.25 | 0.50 | 0.50 |
| tand | 0.50 | ∞ | 0.50 | 0.50 | 0.50 | 7.62 | 0.50 | 0.50 |
| atand | 0.50 | 1.52 | 0.50 | 0.50 | 0.50 | 3.92（44.5%） | 0.50 | 0.50 |
| tanh | — | 2.07 | 0.50 | 0.50 | 0.50 | 1.85 | 0.50 | **333** |
| cbrt | — | 4.33 | 0.50 | 0.50 | 0.50 | 1.17 | 0.50 | 0.50 |

25 関数すべての表は `results/host/random_summary.md` にある。

- decNumber の ln が 0.58 ulp になるのは、decNumber 自身が「稀に最大 1 ulp」と文書化しているとおりである。
- Intel は超越関数を二進（binary80 や DPML の 128-bit、ソフトウェア実装）で計算して戻す。そのため 16 桁では余裕があり correctly rounded になるが、34 桁では 2〜8 ulp ずれる。pow は両形式とも大きく外れる（1.000001^1000000 は decimal64 で 7.35×10⁴ ulp）。
- MAPM は小さい引数で桁落ちする（tan(1.05e-10)、tanh(1e-12)）。sin(1e100) は 50 桁で 1.7×10¹⁷ ulp ずれる（自前の引数還元が相対精度しか持たない）。

### 4.3 公式テスト（T21）

| Suite | Backend | 総数 | 実行 | Pass | Fail | Skip |
|---|---|---:|---:|---:|---:|---:|
| dectest 2.62 | decNumber | 31,798 | 29,342 | 29,336 | 6 | 2,456 |
| | libmpdec | 31,798 | 29,332 | 29,324 | 8 | 2,466 |
| dd* / dq*（decimal64/128 文脈） | Intel64 | 5,552 | 4,820 | 4,778 | 42 | 732 |
| | Intel128 | 5,464 | 4,854 | 4,808 | 46 | 610 |
| Intel readtest（公式） | Intel、-O0 | 119,993 | 119,993 | 119,993 | 0 | 0 |
| | Intel、-O3 | 119,993 | — | — | — | pow でハング（-fwrapv で 0 fail） |

- **decNumber の 6 件**: ln の 1 ulp が 2 件、ceiling 丸めで 1 付近の power が 4 件。
- **libmpdec の 8 件**: 同じ power 4 件と、decNumber 固有の演算数制限を前提とした 4 件。
- **Intel の 88 件**は全て文字列変換で、主なものは次のとおり。
  - parser が寛容: `"."` を 0、`"111e123-"` を 1.11E+125、`"7e99999a"` を Infinity と読む。
  - 本物の丸めバグ: ceiling・floor で `1.1111111111123450` が …346 になり、フラグも立たない。
- **Skip** の理由は件数とともに `dectest_summary.md` に記録してあり、Pass には含めていない。#hex 表現、05up、プロトコルで表せない空白入りの operand、compare の NaN 符号、範囲外の quantum、IEEE fmod の仕様差などである。

### 4.4 UB と並行性（T24）

- ASan: 全 backend でエラー 0、リーク 0。
- UBSan は次の箇所を検出した。e200、libmpdec、MAPM、double はいずれも 0 件。
  - decNumber 3.68: 6 か所（巨大な指数を parse するときの符号付きオーバーフロー、`decExpOp` の左シフト、`decDivideOp` の過読み）
  - Intel: `bid128_to_int32` の 64 ビットシフト、`bid64_pow` の INT_MIN 反転
- 6 スレッドがそれぞれ自分の context で計算した結果は、単一スレッドと全て一致した。MAPM だけは `realloc(): invalid next size` で異常終了した。
- ThreadSanitizer はこのカーネルでは起動できなかった（memory mapping エラー）ため、未測定とする。

---

## 5. 歴史的 HP テスト（18.3）

| Test | e200/12 | double | decNumber/16 = Intel64 | decNumber/34 = libmpdec/34 = Intel128 |
|---|---|---|---|---|
| 1/3 × 3（raw） | 0.999999999999 | 1 | 0.9999999999999999 | 0.(9)×34 |
| 同 FIX 9 表示 | 1.000000000 | 1.000000000 | 1.000000000 | 1.000000000 |
| 1/3 × 3 − 1 | −1e-12 | 0 | −1e-16 | −1e-34 |
| YHP 780（780 1/x √ x² 1/x） | 780.000000001 → 780.0000000 | 780.00000000000011 | 780.0000000000000 | 780.000…0 |
| √2² | 1.99999999999 | 2.0000000000000004 | 2.000000000000000 | 2.000…0 |
| √ を 10 回、x² を 10 回（2 から） | 1.99999999979 | 2.0000000000000235 | 1.999999999998849 | 2.000…028 |
| 同 20 回 | 1.9999852246 | 2.00000000016 | 2.000000000016184 | 2.000…000616 |
| 同 50 回 | **1**（情報消失） | 1.6487（≈√e） | **1** | 2.0000000000000000000194 |
| forensics（9° から） | **8.99999864267**（HP 12 桁機と一致） | 8.99999999983 | **9.000000000029361**（HP 200LX と一致） | 8.99999999999999999999999999993754 |
| 1/(√(1/n))² の 10 桁表示一致（n=1〜10000） | 10000/10000 | 10000/10000 | 10000/10000 | 10000/10000 |

YHP テストは全ての十進 backend が FIX 7 で 780.0000000 を表示し、合格した。

e200 で 1/3 × 3 の内部値が 0.999999999999 であることは、`architecture.md` の「1/3 × 3 is 1」が表示についてだけ成り立つことを意味する。

---

## 6. 性能（18.4、ESP32-S3 240 MHz、-O2）

中央値（µs、typical 入力）。P95、全桁入力、extreme 入力の表は `results/tables.md` にある。

| 演算 | e200/12 | decNumber/16 | decNumber/34 | Intel64 | Intel128 | libmpdec/16 | libmpdec/34 | MAPM/34 | double |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| add | 4.2 | 2.1 | 2.1 | 1.6 | 2.5 | 2.9 | 2.9 | 4.3 | 1.2 |
| div | 12.1 | 7.0 | 7.2 | 4.3 | 20.0 | 5.5 | 9.7 | 20.5 | 3.3 |
| sqrt | 16.0 | 132 | 253 | 9.8 | 36.8 | 159 | 313 | 629 | 4.1 |
| exp | 444 | 269 | 692 | 85.7 | 265 | 565 | 1,450 | 14,214 | 10.9 |
| ln | 263 | 1,278 | 3,032 | 44.1 | 358 | 1,696 | 3,286 | 48,156 | 11.3 |
| pow（非整数） | 562 | 2,645 | 6,532 | 410 | 3,753 | 4,486 | 8,164 | 64,536 | 27.9 |
| sin | 484 | 824 | 1,466 | 23.5 | 51.4 | 1,806 | 2,419 | 2,014 | 9.5 |
| tan | 501 | 1,326 | 2,462 | 50.7 | 100 | 2,717 | 3,862 | 9,426 | 17.0 |
| atan | 387 | 1,292 | 2,250 | 60.5 | 143 | 2,168 | 3,218 | 20,685 | 12.1 |
| sind | 504 | 1,225 | 2,276 | 2,696 | 2,566 | 2,276 | 3,462 | 9,569 | 9.1 |

- decNumber と libmpdec の三角関数は本調査の wrapper（`generic.c`）による値で、ライブラリ固有の速度ではない。
- Intel の sind は wrapper による十進の角度還元（BID の fmod 等）が大半を占め、最適化していない。native の sin は 23.5 µs である。
- 第1回の計測では wrapper が毎回 1050 桁の π を parse しており、三角関数が 1.3〜1.6 倍遅かった（`results/esp32s3/bench_run1_pi_full.csv`）。表は修正後の第2回の値である。

第14節の暫定目標と比べる（P95 と全桁入力の中央値。`tables.md` の表）:

- **e200、decNumber/16、libmpdec/16、Intel64**: 全項目を満たす。e200 は最も遅い pow でも P95 0.89 ms。
- **decNumber/34**: ln の全桁入力が 10.8 ms（目標 5 ms）、pow の全桁入力が 15.9 ms（目標 10 ms）で超過する。
- **libmpdec/34**: 全項目を満たすが、pow の P95 が 9.88 ms で余裕がない。
- **MAPM**: ln、exp、pow、34 桁の tan で超過する。

decimal128 は、34 桁の全桁入力の ln と pow で目標に届かないか余裕がない。16 桁なら decNumber、libmpdec とも収まる。

Host（x86-64）の速度順も同じである。Intel ≫ e200 > decNumber ≈ libmpdec ≫ MAPM（`tables.md`）。

---

## 7. メモリとフラッシュ（第12節）

ライブラリと backend ファイルによる増分。基準は抽象化層だけを含みライブラリを含まないファームウェア。

| | e200 | double | decNumber | Intel | libmpdec | MAPM |
|---|---:|---:|---:|---:|---:|---:|
| image 増分 | 22.2 KB | 24.7 KB | 32.9 KB | **2,344 KB** | 61.6 KB | 53.0 KB |
| うちコード | 21.4 KB | 23.9 KB | 31.2 KB（generic.c を含む） | 277 KB | 54.4 KB | 48.9 KB |
| うち rodata | 0.8 KB | 0.8 KB | 1.7 KB | 2,033 KB | 7.0 KB | 3.1 KB |
| 静的内部 RAM | 0 | 0 | 128 B | **34 KB** | 32 B | 2.9 KB |
| スタック使用（ベンチ中最大） | 5.7 KB | 6.9 KB | 5.1 KB | 8.4 KB | 7.8 KB | 8.4 KB |
| ベンチ中の heap peak | 0* | 0.3 KB | 5.7 KB | 1.0 KB | 2.2 KB | **173 KB** |
| 使用後に残る heap | 0* | 0 | 0 | 0 | 0 | **168 KB** |
| 数値 1 個（16 / 34 桁） | 16 B（12 桁） | 8 B | 22 / 34 B | 8 / 16 B | 32 / 40 B + header | 108 B |

\* e200 の行の heap 変化 24.6 KB は、初回だけ実行した全 backend のサイズ確認（`#SIZES`）によるもので、主に MAPM の初期化による。e200 自身はヒープを使わない。

数値の保持量（第12節）は「1 個のバイト数 × 個数」で見積もれる。例えば 34 桁の decNumber で 10,000 データ点なら 340 KB で、PSRAM が要る。16 桁なら 220 KB、e200 なら 160 KB である。

---

## 8. アプリ層（T15〜T19）と実装上の知見

- **低金利 TVM**（N=360 の年金係数）: 単純な `((1+i)^N − 1)/i` は、i=1e-12 で e200 が 0 桁、double が 4 桁、decimal64 が 9 桁しか正しくない。`expm1(N·log1p(i))/i` は全 backend でほぼ全桁正しい。e200 の TVM は後者の形（`decmath.c`）である。
- **分散**（1e12 + k）: 単純な 1 パス法は 16 桁の全形式で 0 桁、2 パス法と Welford は厳密に正しい。12 桁の e200 はそもそも 13 桁の入力を保持できない。
- **IRR、回帰、Solver**（bisection、secant、Brent 型）は、精度に応じた桁数で全 backend とも同じように振る舞う。(x−1)² のような重根では、どの backend でも精度の約半分の桁しか得られない。
- **Wrapper の性能**: wrapper が毎回 1050 桁の π 文字列を parse していたため、三角関数が遅くなっていた。必要な桁だけを読むように直して再計測した（第6節）。

---

## 9. 失敗の分類（18.5）

| 分類 | 内容 |
|---|---|
| Actual library bug | Intel: ceiling・floor 丸めでの from_string 誤丸め、寛容な parser、`bid64_pow` の UB による -O2 でのハング、GCC 14 以降でのビルドエラー（`abs` の暗黙宣言）。decNumber: UBSan で 6 か所、power が directed rounding で half even になる（4 件）。MAPM: スレッド非安全、168 KB の保持、tan・tanh・sinh の桁落ち、radian 還元の精度不足。 |
| Documented accuracy limit | decNumber の ln（稀に 1 ulp）。Intel128 の超越関数（1.5〜8 ulp）と pow（最大 48 ulp）。 |
| Wrapper bug（発見して修正済み） | 奇数象限で cos kernel を省いていた。π/2 の倍数付近で還元の相対精度を失っていた。固定精度で負の小角度を +90 で扱っていた（Intel128 の sind で 8.7×10⁶ ulp）。quantize の quantum の Subnormal フラグが混入していた。π の全桁 parse による遅さ。 |
| Expected finite-precision limitation | 1/3 × 3 が 9 の列になる、(1e34+1)−1e34 = 0、√ を 50 回繰り返すと 1 に潰れる、13 桁以上の入力が e200 で丸められる（LIMIT 判定）。 |
| Spec difference | GDA の sqrt・exp・ln は常に half even で丸める。IEEE fmod には Division impossible がない。BID には half down と up がない。 |
| Unsupported | e200 の cbrt・双曲線・REM・RINT。BID の 2 つの丸めモード。MAPM の 6 つの丸めモード。 |
| HP compatibility mismatch | e200（12 桁）と HP Calc（16 桁）は 13 桁目以降が異なる。double は HP Calc と異なる（HP Calc は十進）。 |
| Platform-specific | Intel DPML は amd64 か ia32 の設定、SIGFPE の silent mode、gnu17 を必要とする。ESP-IDF 6 の C23 環境で third-party コードは gnu17 に固定する必要がある。 |

---

## 10. Decision matrix（18.6、暫定）

1〜5 点で評価する。性能は ESP32-S3 の実測、メモリは実機の増分である。

| 基準（重み） | e200 | decNumber/16 | libmpdec/16 | Intel64 | MAPM |
|---|---:|---:|---:|---:|---:|
| 精度・頑健性（25%） | 4: 全件 correctly rounded に近いが 12 桁 | 4: correctly rounded、ln は稀に 1 ulp、UB 6 か所 | 5: correctly rounded、UB なし | 3: 関数は良いが pow が 36 ulp、UB、parser のバグ | 2 |
| 関数の網羅（20%） | 5: HP Calc の関数を全て持つ | 3: 三角関数がなく wrapper が要る | 3: 同左 | 5 | 4 |
| HP 互換（15%） | 3: HP 12 桁機と一致、200LX とは 12 桁まで | 5: 16 桁・half even・±99 に設定できる | 5: 同左 | 4: 範囲 ±384（±99 への制限は wrapper で必要） | 2 |
| ESP32-S3 移植性（15%） | 5 | 4: そのまま動くが UB を直したい | 5 | 2: 2.3 MB、ビルド設定が多い | 3 |
| 性能（10%） | 5 | 4 | 3 | 5 | 1 |
| メモリ（5%） | 5 | 5 | 4 | 1 | 1 |
| License・保守（10%） | 4: 自前（保守者は 1 人） | 3: ICU、upstream は 2010 年以降停止 | 5: BSD、CPython が保守 | 3: BSD、更新は稀 | 2 |
| **加重合計** | **4.35** | **3.90** | **4.35** | **3.50** | **2.40** |

加重合計は `tools/decision_matrix.py` が計算する（`--check` でこの表と照合する）。初版の表は手計算で、libmpdec を 4.30、Intel64 を 3.45、MAPM を 2.20 としていたが、これは誤りだった（2026-11-29 に訂正）。点数は変えていない。

double は比較対象として扱い、採点しない（HP Calc が十進であるため、互換の候補にならない）。decimal128 profile は第6節の理由で候補から外した。

e200 と libmpdec は同点である。第2節の発見で「HP 200LX 互換」の重みが上がれば libmpdec が上になり、性能やメモリの重みが上がれば e200 が上になる。そのため、この行列は暫定とする。その後、所有者は 12 桁の e200 を継続すると決めた（`docs/adr/ADR-Decimal-Math-Engine.md`）。

---

## 11. 問いへの回答と推奨

- **0. 維持・拡張・置換**: 精度・性能・サイズの理由で置き換える必要はない。置き換えに意味があるのは、200LX の 16 桁と桁単位で一致させたい場合だけである。その場合の選択肢は次の 2 つで、工数はどちらも大きい。
  - (a) e200 を 16 桁に拡張する。係数の積と関数内部は 128 ビット相当の多倍長が必要で、関数の内部精度は 18 桁から 26 桁程度に上げる必要がある。
  - (b) Calc の数値型を libmpdec か decNumber に移す。`calc.c`、`calcapps.c`、Solver、`calc.txt` の書式、`decmath.c` の関数群が対象になる。
- **1. ESP32-S3 で使えるか**: 6 ライブラリ全てがビルドでき、実機で動作した。Intel だけが大規模な設定と 2.3 MB を必要とする。
- **2. HP Calc に必要な関数**: e200 は全てを持つ。decNumber と libmpdec は三角系が欠け、wrapper（`generic.c`、約 450 行）で補える。補った結果は 1 万件の試験で correctly rounded だった。
- **3. 精度**: 第4節のとおり。
- **4. 歴史的テスト**: 全ての十進 backend が YHP 780 と 1/3 × 3 の表示を通過する。forensics では e200 が HP 12 桁機と、16 桁十進が HP 200LX と完全に一致する。
- **5. 資源**: 第6節と第7節のとおり。
- **6. decimal64 か decimal128 か**: decimal64（16 桁）にする。200LX の実際の精度と一致し、34 桁は ESP32-S3 で 2〜3 倍遅く、互換性も下がる。
- **7. 精度設計**:
  - stored = working = 16 桁（互換モード）または 12 桁（現行）。
  - 関数は working + 10 桁で計算し、1 回だけ丸める（Policy C）。e200 の「12 桁を 18 桁で計算する」は、この Policy C の 12 桁版にあたる。
  - 表示は 200LX の形式（FIX、SCI、ENG、ALL）で、内部値を変えない（T23 で確認済み）。
  - double rounding を避けるため、表示用の丸めは内部値から 1 回だけ行う（T05 の DR-B は 1.24 になることを確認）。
- **8. Compatibility Mode**: 実現できる。精度 16、half even、指数 ±99（emax 99、emin −99、それ未満は 0 に flush、超えたら 9.999999999999999e99 と Overflow 表示）の十進 context で HP Calc と桁が一致する見込みが高い。今回は 6 件で確認しただけである。`hpcalc_compare.py` の比較桁数を 16 に上げ、75 件で確認する作業が次の手順になる。e200 の丸めは half away、HP Calc は half even なので、12 桁のまま進める場合も、どちらに合わせるかを決める必要がある。
- **9. ライセンスと保守**: libmpdec（BSD-2、CPython が保守）が最も良い。decNumber は ICU License で、upstream が止まっているため UB は自前で直すことになる。Intel は BSD-3 だが更新が稀で巨大である。MAPM は不適。WP 34S は GPL なので取り込まない。

**推奨のまとめ**

| 項目 | 推奨 |
|---|---|
| 既定 backend | `e200`（現状維持） |
| 16 桁・200LX 互換へ進む場合 | libmpdec（第一候補）。ESP32-S3 での速度とヒープ不使用を優先するなら decNumber。 |
| 精度 | 12 桁（現行）か 16 桁（200LX）。34 桁は採らない。 |
| 丸め | HP Calc に合わせるなら half even。現行は half away。 |
| 採用しない | Intel（サイズ、RAM、UB、34 桁の関数精度）、MAPM（スレッド、ヒープ、精度）、double（HP Calc が十進のため） |

所有者に判断してほしいこと:

1. 200LX との 16 桁一致を目標にするか。
2. 丸めを half even に変えるか。

---

## 12. 未実施と制限

- **消費電力（第13節）**: 依頼書の調整どおり実施していない。
- **macOS ARM64**: 開発機にないため対象外。
- **ThreadSanitizer**: 起動できなかった（第4.4節）。
- **ビルド構成の比較**: Debug、-O3、-Os、LTO、160 MHz は未測定。実機は -O2（`CONFIG_COMPILER_OPTIMIZATION_PERF`）、240 MHz のみ。Host は -O3。
- **PSRAM 上の数値**: 未測定。実機ファームウェアは PSRAM を無効にし、内部 RAM だけで測った。
- **TVM、NPV、IRR、Solver の実機計時**: 演算をホストから 1 段ずつ送る方式なので、通信時間を含む。実機計時は行っていない。各関数の実機時間（第6節）から積算で見積もることはできるが、ここでは数値を示さない。
- **実機での精度試験**: 決定的ケース（T01〜T14、T23）を実機の 9 profile で実行した（`results/esp32s3/results.jsonl`）。十進 backend の 3,928 記録は、各段の生の値まで Host と全て一致した。唯一の差は MAPM が `1e999999999999999999999999` の指数を 32 ビットの `long` で読む点で、プラットフォーム依存である。double は、実機の picolibc の `printf("%.767g")` が正確な二進展開ではなく最短表現を出すため、Host と同じ判定ができない（判定の差 56 件は全て double）。ランダム試験は Host のみで行った。
- **HP Calc**: 16 桁十進と判断した根拠は 6 件の計算と二次資料である。200LX の User's Guide は「most numbers to their full precision」とだけ書き、桁数は明記していない（20-1 ページ）。
- **YHP カタログ**: 原本は確認できず、二次資料（tylor.jp）のみである。
