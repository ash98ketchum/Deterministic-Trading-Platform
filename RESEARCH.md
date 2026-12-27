# Signal research log

## Rules, written before looking at any result (23 December 2026)

**Question.** Can anything we can measure predict BTCUSDT or ETHUSDT moves well
enough to beat the cost of trading? Cost: 0.1% fee per trade, so 20 bps (0.20%)
per round trip.

**Bar study (minutes to hours).** One-minute bars, 23 Dec 2025 to 22 Dec 2026 UTC,
split by time and never shuffled:

| Part | Share | Use |
|---|---|---|
| Train | first 243 days | Fit the model |
| Validation | next 61 days | Compare the options below |
| Final test | last 61 days | Sealed. Opened once, for one chosen option |

- Model: ridge regression on 20 fixed features (past returns, share of aggressive
  buying, volume, volatility, the other coin, time of day). Penalty fixed at 1%.
- Options tried: 2 symbols x 4 horizons (5, 15, 60, 240 min) x 3 entry thresholds
  (predicted move above 1.0, 1.5 or 2.0 times the cost) = 24.
- Trading rule: long only, enter at the next bar's open, hold for the horizon.
- An option may be tested on the final data only if, on validation, it makes money
  after costs with at least 30 trades. If none does, the final test stays sealed.
- Uncertainty is computed over whole days, because nearby minutes are not
  independent. With 24 options, one looking good at 2 standard errors is expected
  by luck.

**Order book study (seconds).** Features from the recorded book and trades, sampled
once per second. The entry price is taken 200 ms after the decision. Fit on the
22 December session, measured on the 23 December session. This is a first look at
under an hour of data; the full 24-hour recording decides.

## Results

### 23 December 2026, first pass

**Verdict: direction is predictable, profit is not.** No option passed the
validation rule, so the final test period stays sealed.

**Bar study, validation period**

```
Validation period, day 243 to 304; cost 20 bps per round trip

symbol   hold   corr train  corr  | right, all calls  right, top 5%  move, top 5% (bps) | largest predicted | better than one-way guess
BTCUSDT    5m   +0.0199    +0.0173 | 51.40% +- 0.24   55.17% +- 1.39   +0.62 +- 0.49     |   1.8 bps         | +1.28% +- 0.36
BTCUSDT   15m   +0.0236    +0.0093 | 51.54% +- 0.36   53.22% +- 1.34   +0.39 +- 0.85     |   2.8 bps         | +1.50% +- 0.66
BTCUSDT   60m   +0.0316    -0.0107 | 50.52% +- 0.83   52.86% +- 3.17   -0.59 +- 3.53     |   7.4 bps         | -0.19% +- 1.21
BTCUSDT  240m   +0.0513    -0.0112 | 49.60% +- 1.35   49.19% +- 4.83   -3.36 +- 7.40     |  20.1 bps         | -2.11% +- 2.60
ETHUSDT    5m   +0.0185    +0.0075 | 51.21% +- 0.29   52.35% +- 1.17   +0.32 +- 0.85     |   2.4 bps         | +1.00% +- 0.40
ETHUSDT   15m   +0.0253    -0.0041 | 50.80% +- 0.48   50.66% +- 1.71   -0.53 +- 1.88     |   5.9 bps         | +0.77% +- 0.54
ETHUSDT   60m   +0.0378    -0.0182 | 49.34% +- 0.91   48.91% +- 4.41   -0.18 +- 5.05     |  12.8 bps         | -1.38% +- 1.15
ETHUSDT  240m   +0.0731    -0.0534 | 48.41% +- 1.49   38.78% +- 6.15   -14.52 +- 12.71     |  42.6 bps         | -3.92% +- 2.23

Trading rule (long only, sums over the period)
BTCUSDT    5m   > 20 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
BTCUSDT    5m   > 30 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
BTCUSDT    5m   > 40 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
BTCUSDT   15m   > 20 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
BTCUSDT   15m   > 30 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
BTCUSDT   15m   > 40 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
BTCUSDT   60m   > 20 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
BTCUSDT   60m   > 30 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
BTCUSDT   60m   > 40 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
BTCUSDT  240m   > 20 bps       1 trades   gross    +43.9   net    +23.9 bps   won 100.0%
BTCUSDT  240m   > 30 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
BTCUSDT  240m   > 40 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
ETHUSDT    5m   > 20 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
ETHUSDT    5m   > 30 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
ETHUSDT    5m   > 40 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
ETHUSDT   15m   > 20 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
ETHUSDT   15m   > 30 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
ETHUSDT   15m   > 40 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
ETHUSDT   60m   > 20 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
ETHUSDT   60m   > 30 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
ETHUSDT   60m   > 40 bps       0 trades   gross     +0.0   net     +0.0 bps   won   0.0%
ETHUSDT  240m   > 20 bps      26 trades   gross   +329.8   net   -190.2 bps   won  38.5%
ETHUSDT  240m   > 30 bps       6 trades   gross   -531.7   net   -651.7 bps   won  33.3%
ETHUSDT  240m   > 40 bps       1 trades   gross   -362.1   net   -382.1 bps   won   0.0%
BTCUSDT buy and hold: +563.1 bps
ETHUSDT buy and hold: -137.2 bps
```

- At 5 minutes both coins are called better than chance and better than always
  guessing one direction: BTC 51.40% +- 0.24, ETH 51.21% +- 0.29.
- At 60 and 240 minutes there is nothing. Correlations were highest in training
  there and turned negative on validation, which is what overfitting looks like.
- The 5-minute edge is worth about 0.6 bps on the strongest 5% of BTC calls, and
  that is not clearly different from zero. The cost is 20 bps.
- The only option with 20 or more trades (ETH, 240 min) lost 190 bps after costs.

**Order book study, 22 December session to the first half hour of 23 December**

```
symbol   hold  samples  no move | corr train  corr  | right, all calls  right, top 5%   move, top 5% (bps)  | better than one-way guess
BTCUSDT    1s    1585   71.4%  |  +0.274    +0.203  | 68.7% +- 2.4     85.2% +- 6.5     +0.266 +- 0.138  | +14.8% +- 2.3
BTCUSDT    5s    1585   25.6%  |  +0.250    +0.150  | 58.0% +- 1.8     73.9% +- 7.2     +0.500 +- 0.256  | +6.8% +- 2.2
BTCUSDT   10s    1585    8.2%  |  +0.173    +0.059  | 49.4% +- 2.7     56.6% +- 8.2     +0.305 +- 0.431  | -2.3% +- 5.4
BTCUSDT   30s    1585    0.4%  |  +0.230    +0.011  | 54.2% +- 3.9     52.5% +- 11.5     +0.108 +- 0.549  | +1.8% +- 5.3
BTCUSDT   60s    1585    0.3%  |  +0.247    -0.145  | 45.2% +- 4.1     35.0% +- 14.3     -1.442 +- 1.224  | -8.2% +- 7.3
ETHUSDT    1s    1584   68.0%  |  +0.290    +0.240  | 74.4% +- 2.2     83.3% +- 6.7     +0.205 +- 0.058  | +22.9% +- 2.2
ETHUSDT    5s    1584   24.7%  |  +0.249    +0.182  | 60.4% +- 2.4     67.1% +- 6.9     +0.344 +- 0.200  | +10.1% +- 3.0
ETHUSDT   10s    1584    9.4%  |  +0.190    +0.180  | 58.5% +- 2.2     71.8% +- 5.9     +0.808 +- 0.253  | +7.9% +- 3.0
ETHUSDT   30s    1584    0.6%  |  +0.168    +0.297  | 61.4% +- 2.5     86.2% +- 4.5     +2.543 +- 0.280  | +7.4% +- 4.2
ETHUSDT   60s    1584    0.6%  |  +0.142    +0.196  | 56.4% +- 3.9     51.2% +- 13.3     +0.519 +- 1.304  | -3.0% +- 10.2
```

- The next second is called right 69% (BTC) and 74% (ETH) of the time, counting
  only the roughly 30% of seconds in which the price moved.
- The strongest 5% of calls are worth 0.2 to 0.3 bps at one second.
- Everything from 30 seconds up is too uncertain to use: only about 13 separate
  2-minute blocks were measured. The +2.5 bps for ETH at 30 seconds is one of ten
  numbers and has to be confirmed on the 24-hour recording.

**What this means.** Taking liquidity at a 0.1% fee cannot work on signals of this
size; they are one to two orders of magnitude too small. More tuning on the same
data would only find luck.

**Added after the first run:** the "better than one-way guess" column, to check
that the hit rates are not just market drift. It changed no other number.

## Scoreboard rules, fixed before the real live run

- One model, frozen from the 24-hour recording that started on 23 December. It is not
  changed or retrained during the run. A new model gets a new file and starts at zero.
- Four scores: BTC and ETH, 1 and 5 seconds ahead. All four are always reported.
- The run lasts until each of the four has at least 15,000 scored calls. It is not stopped
  early because the numbers look good or bad.
- A score passes if it is above 51% and above the one-way guess, each by more than two
  standard errors.
- A pass means the direction was predictable. It does not mean it can be traded: the
  average move is compared with the 20 bps cost separately.

**Preview, not the real run.** `models/preview.model` was fitted on the 24 minutes from
22 December and scored on a replay of the first 78 minutes or so of 23 December:

```
symbol   ahead  predicted  no move  lost |  scored   right            vs one-way guess | strong calls right     avg move, strong
BTCUSDT   1s       4588     3246     0 |    1341   69.80% +- 1.61   +17.90% +- 1.79  | 86.73% of 226          +0.202 bps
BTCUSDT   5s       4588     1205     0 |    3378   58.73% +- 1.27   +8.56% +- 2.38  | 66.13% of 620          +0.242 bps
ETHUSDT   1s       4578     3130     0 |    1447   76.64% +- 1.60   +25.50% +- 2.22  | 89.06% of 64           +0.223 bps
ETHUSDT   5s       4578     1186     0 |    3387   64.13% +- 1.69   +12.28% +- 2.08  | 70.65% of 276          +0.384 bps
```

The first half hour or so of this was also the test data of the order book study above, so
the two are not fully independent.

### 24 December 2026, the preview model on more data

The same frozen `preview.model`, replayed on the first 19.5 hours of the recording that
started on 23 December. It contains the 78 minutes shown above.

```
symbol   ahead  predicted  no move  lost |  scored   right            vs one-way guess | strong calls right     avg move, strong
BTCUSDT   1s      36349    22161     3 |   14184   66.77% +- 0.63   +16.74% +- 0.91  | 73.59% of 2378         +0.198 bps
BTCUSDT   5s      36349     7218    14 |   29113   58.22% +- 0.48   +8.10% +- 0.84  | 58.55% of 4787         +0.180 bps
ETHUSDT   1s      36287    21389     3 |   14894   70.40% +- 0.64   +19.33% +- 0.82  | 75.56% of 990          +0.278 bps
ETHUSDT   5s      36287     6393    15 |   29874   60.07% +- 0.52   +9.15% +- 0.76  | 62.93% of 3512         +0.279 bps
```

- The accuracy held up, but is a few points lower than in the first 78 minutes. The
  strongest calls were worth no more than before, far below the cost.
- The recording has holes: the laptop slept for about 8.7 of the 19.5 hours, mostly at
  night. The program reconnected 46 times and every later audit matched.

### 24 December 2026, the real model is frozen

**Recording.** The session from 23 December ended after 22.4 hours instead of 24, when the
computer restarted. It slept for part of that time, so 13.0 hours of data remain. A replay
gives the same hash as the live run (`d88ec8c332085673`).

**Held-back test.** A trial model was fitted on the first 70% of the session's time span and
scored on the rest:

```
symbol   ahead  predicted  no move  lost |  scored   right            vs one-way guess | strong calls right     avg move, strong
BTCUSDT   1s       8215     5623     2 |    2588   72.49% +- 1.34   +21.91% +- 1.81  | 83.57% of 207          +0.170 bps
BTCUSDT   5s       8215     2349    10 |    5851   62.04% +- 1.03   +11.93% +- 1.90  | 74.40% of 414          +0.400 bps
ETHUSDT   1s       8199     5433     3 |    2761   71.89% +- 1.34   +21.70% +- 1.90  | 84.56% of 136          +0.273 bps
ETHUSDT   5s       8199     1949    10 |    6235   62.42% +- 1.02   +10.54% +- 2.03  | 65.25% of 236          +0.325 bps
```

On the same hours the preview model, trained on only 24 minutes, was as good: 72.1%, 62.0%,
71.9% and 63.8%. More training data did not help; the relationship is simple and stable.

**Model.** `models/v1.model`, fitted on the whole session as planned, id `fad9405516bb9680`.
SHA-256 `fad9405516bb9680154ddd5aa6f7f833e99699400226037384344c9c243614b9`.

**Live run.** Started 24 December 2026, 09:52:59 UTC, under the rules above. If it is
interrupted, it is continued with the same model and all sessions are scored together.

### 25 December 2026, result of the live run

**Verdict: all four scores pass.** The run was planned for 24 hours and ended on schedule.

```
symbol   ahead  predicted  no move  lost |  scored   right            vs one-way guess | strong calls right     avg move, strong
BTCUSDT   1s      44471    21687     4 |   22778   64.61% +- 0.46   +14.59% +- 0.60  | 69.54% of 1031         +0.280 bps
BTCUSDT   5s      44471     4596    15 |   39854   57.14% +- 0.40   +7.02% +- 0.67  | 58.68% of 1752         +0.465 bps
ETHUSDT   1s      44471    21475     2 |   22992   66.30% +- 0.47   +15.65% +- 0.67  | 73.55% of 1607         +0.352 bps
ETHUSDT   5s      44471     4666    10 |   39789   58.12% +- 0.38   +7.73% +- 0.61  | 65.08% of 2368         +0.798 bps
```

- `replay --verify`: the same 355,753 journal lines and book hash `2a5e2ce6df24f1cd`.
- All four are lower than on the held-back data (72%, 62%, 72%, 62%). The live numbers
  are the ones that count.
- Not tradable at a 20 bps cost, as before.
- The computer slept for much of the run. Predictions cover 12.4 hours. No calls were made
  while it slept, so the missing hours were not chosen by their results.
- The model was committed publicly at 10:14:51 UTC, about 22 minutes after the start.

**One failed audit.** On 24 December at 15:14:59 UTC the BTC book lacked three sell orders
about 20 dollars above the best price. BTC had risen past the highest level of the last full
snapshot, and orders beyond it that never changed were never sent. The audit caught it, the
book was rebuilt and the kill switch was pulled (which stops orders, not predictions). The
effect on the scores was not measured. The recorder now renews the full book every 5 minutes.

## Market making, rules written before looking at any result (25 December 2026)

Question: can resting orders, which pay low or no fees, turn the short-term signal into a
profit where instant orders cannot? This is a research tool on recorded data. It is not
connected to the live recorder or the risk gate.

**How resting orders are simulated**

- An order joins the back of the queue: everything displayed at its price is ahead of it.
- Only trades move the queue forward. Quantity that is cancelled is assumed to have been
  behind us, unless less is displayed than we thought was ahead.
- A trade at a worse price, or a book that crosses our price, fills the order completely.
- Placing and cancelling take the full latency. A new order also waits for the next book. Until a cancel arrives the order can be hit.
- An order that would trade immediately on arrival is rejected (post-only).
- When data is lost, orders are dropped and the position is closed at the last bid or ask.
- Buying and selling start from a stock of coins, so the position can go up or down from it.
  Price changes of that stock itself are not counted.

**What is varied**: distance from the fair price (0, 0.5, 1, 2, 4 bps); plain quotes, quotes
shifted against the position, and those also shifted by the frozen model `v1`; latency 10, 50
and 200 ms. Order size 100, position limit 1,000 (USDT).

**Main number: the break-even fee**, profit before fees divided by traded value. The strategy
makes money only if the maker fee is lower. Errors come from 10-minute blocks.

**Selection and test**

- For each coin, take the variant with the highest break-even fee at 200 ms on the recording
  of 23 December, among those with at least 1,000 fills.
- Only that variant is judged, once, on the recording of 24 December. It passes if its
  break-even fee is above zero by more than two standard errors.
- Model `v1` was trained on the first recording, so model results there are too good. The
  second recording is new to the model.
- All variants are reported for the test recording afterwards, but cannot replace the choice.

**Also measured**: whether adding Bitcoin's features improves the prediction of Ether, and the
reverse (lead-lag). Fitted on the first recording, tested on the second.

### 25 December 2026, result: market making fails

Break-even maker fee of the chosen variants (both: 1 bps from the fair price, plain quotes,
200 ms). Negative means a loss even without any fee.

| | Recording 1 (choice) | Recording 2 (test) | Fills in the test | |
|---|---|---|---|---|
| BTC | -0.91 ± 0.20 bps | **-0.94 ± 0.16 bps** | 13,187 | fails |
| ETH | -0.83 ± 0.20 bps | **-1.18 ± 0.17 bps** | 18,494 | fails |

- **No variant works.** Of all 90 in the test, none with at least 100 fills is above zero by
  two standard errors.
- **Why: adverse selection.** The chosen quotes were filled about 0.6 to 0.7 bps better than
  the middle price, but five seconds later the price had moved about 0.9 to 1.0 bps past
  the fill. The gap between best bid and ask is only one or a few ticks (0.002 bps for BTC),
  so there is almost no spread to earn.
- **The whole market looks the same.** Five seconds after a trade, the resting side of all
  trades was down 0.7 (BTC) and 0.9 bps (ETH) on recording 1, and 1.3 and 0.5 on recording 2.
  This does not use our simulation.
- **Speed did not rescue it.** 10 ms instead of 200 ms changed little. Book data in 100 ms
  steps hides most of what real speed would give, so this does not show that speed is useless.
- **Leaning against the position** made results steadier (smaller errors), not profitable.
- **The model did not help clearly.** Its forecasts come once per second and are smaller than
  the adverse move.
- **Lead-lag:** adding the other coin's order book changed accuracy by -0.03 to -0.19 points,
  all within two standard errors. No benefit.
- **Fees needed.** This market maker would have to be *paid* about 1 bps per trade to break even.

Two corrections made on recording 1, before recording 2 was opened: new orders now wait for
the next book, because they could be placed on an outdated one and be hit at once; and the
market-wide check was added. The first version had chosen a different BTC variant (leaning).

Limits: queue positions are estimates and pessimistic; only two recordings, one day apart; fills
in the moments before a lost connection are not known.

## Mixture of models, rules written before looking at any result (25 December 2026)

Question: does a mixture of models find larger moves than the linear model, and at what cost
per round trip would it make money?

- **Models**: the linear model (ridge); boosted decision trees (200 trees of depth 3, learning
  rate 0.05, at least 200 samples per leaf), which can use combinations of features; and the
  mixture, the plain average of the two. All use both coins' order books, 24 features.
  These settings are fixed in advance and not tuned.
- **Main number**: the average move in the predicted direction for the strongest 1% of calls,
  before costs. It is what a round trip may cost at most. The spread is not yet deducted.
- **Perfect prediction** is shown next to it: the average size of all moves, and of the largest 1%.
- **Choice**: fit on the first 70% of recording 1, and take the holding time (1 to 60 seconds)
  with the largest main number for the mixture on the remaining 30%.
- **Test**: fit again on all of recording 1 and measure on recording 2. The mixture is better
  if its main number at the chosen time beats the linear model's by two standard errors.
- Recording 2 has been used for earlier tests, so a good result needs a new recording to count.

### 25 December 2026, result: the mixture is not better, and the moves are too small

The rule chose a holding time of 5 seconds for both coins. On recording 2, before costs:

| 5 seconds | Linear | Trees | Mixture | Mixture minus linear | Perfect prediction, all moves |
|---|---|---|---|---|---|
| BTC, right | 57.1% | 56.2% | 56.8% | | 100% |
| BTC, strongest 1% | +0.50 ± 0.32 bps | +0.61 ± 0.16 | **+0.73 ± 0.18** | +0.23 ± 0.32 | 1.9 bps |
| ETH, right | 58.0% | 57.8% | 57.8% | | 100% |
| ETH, strongest 1% | +0.43 ± 0.27 bps | +0.38 ± 0.21 | **+0.31 ± 0.26** | -0.12 ± 0.23 | 1.9 bps |

- **The mixture fails the test**: it is not better than the linear model by two standard
  errors for either coin. Trees find little that the linear model misses in these features.
- **Even perfect prediction would lose at normal fees.** Always knowing the direction five
  seconds ahead earns 1.9 bps per trade on average, against a cost of about 20 bps. At 60
  seconds it is 7.2 bps. Only the rare large moves (largest 1%: 16 to 17 bps at 5 seconds, 48 to
  49 at 60) come near or exceed the cost, and beyond 10 seconds the models had no clear skill.
- **Fees needed**: buying and selling together must cost less than about 0.7 (BTC) or 0.3 bps
  (ETH, not clearly above zero), spread included. That is 0.004% and 0.002% per side.
- Results for the other holding times were seen too. None is above zero by two standard
  errors beyond 5 seconds, for any of the three models.

## Note on the sealed days (27 December 2026)

The days 2026-10-23 to 2026-12-22 stay sealed: no rule of this project has been scored on them. They are no longer
blind, for two reasons. A market report of this project has printed prices from those days and the results of buy and
hold up to 26 December 2026. And at the start of the trend rule's forward test their closes will feed its trend models
and volatility. No return, value or trade of the trend rule for those days will be calculated as a result or printed.
