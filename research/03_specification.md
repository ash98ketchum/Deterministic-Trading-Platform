# Specification: slow trend rule on BTC and ETH, long or cash

Agent 3, quant analyst. Version 2.4, 27 December 2026. Replaces versions 1, 2, 2.1, 2.2 and 2.3 after the validator's reports
(`research/05_validation.md`). Section 13 lists every change. Written before any performance of these rules was
computed on real prices. The worked examples use made-up prices. Simulated money only; not investment advice.

**Words.** MUST = required. "ppm" = millionths. "Day d" = 00:00 to 24:00 UTC. "Close" = section 1.3.
**[E]** = from published evidence. **[J]** = my judgement, fixed in advance.

## 0. Summary

- **Strategy S.** Nine trend models per coin vote "hold" or "cash". The share of "hold" votes, scaled down
  when the coin is volatile, sets the position. Half of the capital is reserved for each coin.
- **Question.** Does the *timing* of S add anything beyond simply holding less? The opponent is a constant mix
  with the same average exposure (M).
- **Primary metric.** D = Sharpe(S) - Sharpe(M), after costs.
- **Expected outcome.** Most likely FAIL, even if the rule has some skill. PASS is unlikely in every case (section 7.5).
- **Nobody may claim that S beats Bitcoin** from this work, whatever the result.

## 1. Universe, data and time

### 1.1 Universe
BTCUSDT and ETHUSDT, Binance spot. Cash is USDT and earns 0%. USDT is treated as one dollar.
Both coins were picked today because they survived. That is survivorship bias. It favours holding as well as S.

### 1.2 Source
- 1-hour candles, `https://data-api.binance.vision/api/v3/klines`, `interval=1h`, times in milliseconds UTC.
- History starts at 2017-08-17 04:00 UTC. **The first day used is 2017-08-18**, the first full day.
- The historical download MUST end before 2026-10-23 00:00 UTC (section 6.2).
- Save the SHA-256 of each data file. Print it with every result.

### 1.3 Valid candles and the daily close
- A candle is **valid** if its volume is above zero, its open and close are above zero, its open time is a whole hour,
  and its close time is earlier than the exchange's server time.
- **Close C(d)** = the close of the last valid candle with open time in [d 00:00, d 24:00).
- If a day has no valid candle, C(d) = C(d-1), and the day is counted and printed as "no data".
- Key every candle on its open time. Never use row numbers. Two rows with one open time are an error.

C(d) is known at d+1 00:00 UTC. Nothing else from day d+1 or later may enter a decision made on C(d).

### 1.4 Number formats
- Prices, quantities and money: 64-bit integers scaled by 10^8 (`fixed.hpp`). Use 128-bit products.
- Weights: integer ppm. `floor` and `ceil` mean rounding down and up; `trunc` drops the fraction.
- Floating point (`double`, compiled with `-ffp-contract=off`) only for volatility and final statistics. Use
  only + - * / and `sqrt`, and add from the oldest value to the newest, starting at 0.0. This keeps results
  identical on every computer. No logarithms.

## 2. Signal and position size

### 2.1 Trend models [E]
Lookbacks N = 5, 10, 20, 30, 60, 90, 150, 250, 360 days. Each coin has nine independent models. Each model is
in "cash" at first. On each day t, in date order, starting on the first day with N closes (today included):

    H = highest close, L = lowest close of days t-N+1 ... t     (N closes, today included)
    if C(t) == H:                                  if in cash: stop2 = H + L ;  if holding: stop2 = max(stop2, H + L)
                                                   -> hold
    else if holding and 2*C(t) <= stop2:           -> cash
    else if holding:                               stop2 = max(stop2, H + L)
    else:                                          stay in cash

The branches are tested in this order. `stop2` is twice the stop price, so that no division is needed. The test on day t uses the stop
built up to day t-1. A close exactly at the stop sells. The state runs from 2017-08-18 without any reset,
whatever period is evaluated. votes(t) = number of models holding, 0 to 9.

Source: [Zarattini, Pagani and Barbon (2025)](https://concretumgroup.com/wp-content/uploads/2026/02/Catching-Crypto-Trends.pdf), sections 4 and 5, which I have now read.
The models follow its formulas exactly: channel with today's close, entry at the highest close, stop from the previous day,
sale at or below the stop. Its sentence says "below" the stop, but its formula says "at or below". I follow the formula.

**Deliberate deviations from the paper, all for the reasons given**

| Paper | Here | Reason |
|---|---|---|
| Up to 200% exposure | At most 100%, half per coin | Spot, no borrowing |
| Bitcoin alone, or up to 20 coins chosen monthly | BTC and ETH, fixed halves | A changing coin list needs delisted coins and higher costs |
| Return counted from the signal's close | Fill at 01:00, one hour later | A close cannot be traded after it is known |
| 10 bps cost | 11 bps (base), 20 bps (pessimistic) per side | Includes slippage |
| "Difference ... exceeds 20%", not said relative to what | 20% of the target weight | An absolute 20 points could never be reached by most positions here [J] |
| Volatility window "3-month" and "90-day", formula not given | 90 returns, divisor 89, times 365 | Must be exact |

### 2.2 Volatility scale [E: 25% and 90 days; J: cap]

    r(u) = C(u)/C(u-1) - 1                       for the 90 days u = t-89 ... t
    m = sum(r)/90 ;  sigma = sqrt( sum((r-m)*(r-m))/89*365 )     (left to right)
    scale = 1,000,000 ppm if sigma <= 0.25, otherwise trunc(0.25/sigma*1e6)

The paper allows 200% exposure. Spot has no borrowing, so the scale is capped at 100%. This changes the strategy.

### 2.3 Target weight

    w = floor( 500000 * scale * votes / 9,000,000 )   ppm of the account, per coin

One coin can never exceed 50%, so both together never exceed 100% at the decision.

### 2.4 Decision, no-trade band and order size
One decision per day d, using data up to s = d-1. For each coin, with q = quantity held:

    A    = cash + floor(q_BTC*C_BTC(s)/1e8) + floor(q_ETH*C_ETH(s)/1e8)
    cur  = floor( floor(q*C(s)/1e8) * 1e6 / A )
    full = floor( floor(floor(A*w/1e6)*1e8/C(s)) / step ) * step - q          (order that reaches the target)
    if w == 0:                          order = -q
    else if votes(s) != done:           order = full        (a vote changed: trade at once, no band)
    else if 5*|w - cur| > w:            order = full        (more than 20% away from the target)
    else:                               order = 0

- step: 0.00001 BTC (1,000 units), 0.0001 ETH (10,000 units). Confirmed from the exchange today; assumed for the past.
- Drop the order (order = 0) if floor(|order|*C(s)/1e8) is below 10 USDT. This includes the order that sells all.
- **done** = votes at the last decision that was carried out. It is 0 at the start of each evaluation. If the order is 0, set done = votes(s) at once. If there is an order, set
  done = votes(s) when it fills, also if cash reduced it. If it is cancelled, done stays. So a cancelled entry or exit is tried again the next day.
- **Band [E].** The paper uses 20% and applies it only to changes of volatility. New votes always trade. The band never blocks an entry or an exit.

### 2.5 Warm-up
The 360-day model has its first value on 2018-08-12, and all sizes exist by then. Evaluation never starts before 2018-09-01.

## 3. Execution and costs

- **Price.** An order decided at d 00:00 fills at the **open of the first valid candle with open time from
  d 01:00 up to and including d 23:00**. Normally this is 01:00, one hour after the signal. If there is none, the
  order is cancelled and `done` stays unchanged. The coins fill separately.
- **Order of fills on a day.** Earlier fill time first. At the same time: sells before buys, then BTC before ETH.
- **Slippage.** Buy price = ceil(open*(1e6+slip)/1e6). Sell price = floor(open*(1e6-slip)/1e6).
- **Value and fee.** Buy value = ceil(price*qty/1e8); sell value = floor(price*qty/1e8). Fee = ceil(value*fee/1e6), in USDT.
- **Too little cash.** Reduce the buy to the largest multiple of step for which value + fee <= cash. If its value is
  below 10 USDT, cancel it. Sells are always filled completely.

| Case | fee | slip | Round trip |
|---|---|---|---|
| Base | 1000 ppm | 100 ppm | 22 bps |
| Pessimistic | 1000 ppm | 1000 ppm | 40 bps |
| Stress | 1000 ppm | 2000 ppm | 60 bps |

Base comes from the market report. The pessimistic case uses that report's value for the years before 2020 (40 bps) everywhere,
because the measured spreads came from one calm Saturday.

- Starting cash: 10,000 USDT for every run. Print the largest order as a share of its candle's (volume * open).
  Above 0.1%, print a warning. Partial fills are not modelled.

**Account value.** E(d) = cash + quantities at C(d), each value rounded down, no selling cost. On the **last day** of
an evaluation, E = cash + what remains if all is sold at C(d) with slip and fee. All portfolios are treated this way.
This final sale is part of the result, but **not** of the fills, turnover, fees plus slippage, or average weights. Print its value and its cost (fee plus slippage) on a separate line.

## 4. Bad data

| Situation | Rule |
|---|---|
| Missing hour, zero-volume candle | Not valid. Close: last valid candle of the day. Fill: next valid candle of the day |
| No valid candle all day | Carry the close forward. No fill |
| Outage at the fill hour | Fill later the same day, or cancel. Never fill at a frozen price |
| Current, unfinished candle | Not valid. Rejected by comparing close time with server time |
| Candle closing early | Valid if it has volume |
| Open or close more than 2x or less than half of the previous valid close | Use the price as received, never repair or remove it. Print a warning with coin and time, and name the jump in every claim. It has not happened in the historical data |
| Different hours for BTC and ETH | Allowed. Each coin uses its own candles; the calendar is common |
| Stale data (paper mode) | See section 9.4: no decision until day d-1 is complete according to server time |

The market report found 28 gaps (128 hours) in this data, the longest 33 hours. The program MUST print the number it finds.

## 5. Benchmarks and controls

All use section 3 with the same dates, starting cash, costs and end-of-period sale.

| Name | Weights | Purpose |
|---|---|---|
| **M: constant mix (primary opponent)** | Per coin, the average weight that S had; own trading rule below | Separates timing from holding less |
| **V: volatility scaling alone** | floor(500000*scale/1e6), votes = 1 always | Separates trend from sizing |
| H: buy and hold | 500000 each on the first day, then never trades | Context |
| B: Bitcoin only | 1000000 BTC on the first day, then never trades | Context |
| A200: known simple rule | 500000 if 200*C(t) > sum of the last 200 closes (today included), otherwise 0; votes = 1 or 0 | Context |
| Cash | 0 | Context |

V and A200 use section 2.4 with the "votes" shown, which stand for a change of signal. H and B place one order per coin on the first day, with order = full. If it is cancelled, it is decided again each day until it fills once.

**M in detail.**
1. For each coin: take floor(floor(q*C(d)/1e8)*1e6/E(d)) of S at each close of the period, after fills and before
   the final sale; here E(d) is always the value *before* the final sale, also on the last day. Average over all days, round down. This is M's constant weight w.
   It can be above 500,000 ppm, because a coin of S can grow after it was bought. It is used as it is, never cut (limit: 9.3).
2. M trades **every day** with order = full (or -q if w = 0). It has **no band, no 10 USDT minimum and no quantity step** (step = 1 unit of 1e-8 for both coins), neither at the decision nor when cash is short. Everything else is the same as for S:
   01:00 fill, fee, slippage, cash limit, final sale. S and M use the same cost case.
3. Compute the average weight of M in the same way. **Tolerance:** for each coin, |average of M - average of S| <= max(floor(average of S/100), 500 ppm). Print all four numbers.
4. Outside the tolerance the comparison is **not valid** (section 7.4). A person must look for the cause. There is no other try with other settings. A robustness variant outside the tolerance is printed as "not comparable" and counted as D <= 0.

M is an accounting reference, not a strategy anyone could have followed: it needs the future average of S, and orders the exchange would refuse.
**Side effect:** daily trading puts M at a small disadvantage. On artificial data (measured by the validator) its Sharpe was on average 0.005 to 0.036 lower than that of a mix with a 20% band, 0.086 with strong trends, and up to 0.35 in single runs.
This usually favours S, and changed the verdict in 1% to 2% of realistic cases. So a verdict close to a limit can depend on it. I accept it, because a band cannot guarantee equal exposure.

V, H, B and A200 can never be promoted to "the strategy", even if they do better.

## 6. Periods and seal

### 6.1 Periods

| Name | First day | Last day | Days | Use |
|---|---|---|---|---|
| Development | 2018-09-01 | 2025-03-31 | 2,404 | Context only; no verdict and no tuning |
| **Historical test** | 2025-04-01 | 2026-10-22 | 570 | One run, historical verdict |
| Excluded | 2026-10-23 | day before F0 | | No performance is ever computed |
| **Forward test** | F0 | F0 + 729 days | 730 | The only clean verdict |

Each period starts with 10,000 USDT and no coins. The first decision uses the close of the day before. Also report 2018-09-01
to 2026-10-22 as one run, without a verdict.

**How contaminated they are**

- *Development: fully.* The paper's sample covers it, and rules like this became known because they worked there.
- *Historical test: heavily, in what we know.* It lies after the paper's sample (mid-March 2025), but the reports of this team
  print the market path: BTC -6% in 2025, a fall from October 2025, -44% in 2026. A trend rule can be expected to look good
  in a long fall. RESEARCH.md prints returns for August to October 2026. So a good result here is **not** a discovery.
- *Forward test: clean*, provided that nothing is changed after the freeze.

### 6.2 The existing seal
RESEARCH.md seals the last 61 days of its data, **2026-10-23 to 2026-12-22**, for the minute-bar study. No option qualified,
so they stay sealed. The market report has since printed prices from those days. They are no longer blind. No rule of this project was scored on them, but buy and hold was, up to 26 December 2026 (market report, section 7).

- The historical test therefore **ends on 2026-10-22**, chosen before any result. The program MUST refuse to evaluate a day from
  2026-10-23 up to the day before F0.
- **One limited use is allowed and declared:** at the start of the forward test, closes of those days feed the
  trend models, the volatility of section 2.2 (which needs the daily returns r of those days) and the 200-day average. These are
  internal values. Closes, returns and states of those days MUST NOT be printed or stored in results. The only exception is the decision for F0, which rests on day F0-1 and is written to the journal. No portfolio value or trade is calculated for them. The raw candles are stored, because verification needs them.
- The developer should propose a dated note for RESEARCH.md stating both facts.

### 6.3 Freeze, forward start and publication
- **Freeze** = the Git commit that holds this file, the code, the passing tests **and the two historical candle files**, marked with the annotated tag `freeze-1`. After an error: `freeze-2`, and so on, with the reason in the tag message.
- **Guarded files:** this file, `Makefile`, `src/trend.cpp`, `src/trend.hpp`, `src/klines.hpp`, `src/fixed.hpp`, `src/messages.hpp`, `src/order_book.hpp`, `src/net.hpp`, `src/history.cpp`,
  `research/history/BTCUSDT_1h.csv`, `research/history/ETHUSDT_1h.csv`.
- **F0** = the UTC date of the committer time of the **`freeze-1`** commit, plus 8 days. Example: a commit on 28 December 2026 at any hour gives F0 = 2027-01-05 00:00 UTC. A later freeze never moves F0.
  The week is for the historical runs, publication and scheduling.
- There is **no separate freeze file**. The program reads everything from the tags: data and code from the tagged commit, F0 from `freeze-1`, reasons from the tag messages.
- **Separate copy.** Run the test in its own working copy, on a branch that starts at the freeze (`git worktree add -b forward-run <folder> freeze-N`). Commit results and later corrections there. Work on other parts of the project continues in the normal folder and cannot disturb the test.

**Publication needs the user's permission.** No agent pushes anything without the user's clear yes. Without it the test still runs.

- **Normal sentence, added to every forward claim and printed by the program:** "The rules were not published before the test began. Outsiders cannot check the date, or whether other versions were tried."
- It may be replaced only if the server's own record, for example the automatic test run for that push, shows `freeze-1` before F0: "The rules were published on [date], before the test began: [address]."
  The person who writes the claim adds date and address. Nothing has to be stored before the push, and the program does not judge it.
- After such a publication, push `research/forward/`, the run log and new freeze tags at least every 31 days. After a longer gap, add: "Results were not published on schedule: longest gap [n] days."

### 6.4 Order of work
1. Write the code. Test it on made-up prices only. 2. Validator approves. 3. Download the historical candles, commit them with the code, tag `freeze-1`. 4. Run Development. 5. Run the historical test
once. 6. Run the whole period and the robustness list. 7. The forward test starts at F0; no result from steps 4 to 6 may change it.

**The forward test starts whatever the historical verdict is.**

**If a program error is found after step 3:** 1. correct it and add a test; 2. commit; 3. tag the next `freeze-N` with the reason; 4. repeat steps 4 to 6; 5. if F0 has passed, continue with `trend paper` of the new freeze.
The new program recomputes the forward test from the same F0 and the same stored candles. All result files of all freezes stay. The historical candles stay the same bytes, unless they were themselves the error; then the reason says so.

**One rule for repeated results, historical and forward: the least favourable verdict of all freezes counts**, in the order FAIL, NOT VALID, INCONCLUSIVE, PASS. If two are equal, the newest one counts.
If `run_log.csv` shows a historical run of a freeze whose result file is missing, there is no final historical claim without a FAIL. Run it again: it gives the same bytes. If it cannot finish, a person writes the error into `research/could-not-finish-historical-freeze-N.txt`, and the claim says so.

- So a correction can never improve a verdict, at any time, and the p limits need no change. A harmless correction costs nothing: the test continues, and both programs give the same verdict.
- If a true error caused a FAIL, FAIL still stands. The claim says so. This is the price of the rule.
- For the forward test, a freeze does not count if the next freeze was committed before F0. No forward data had been seen.
- After day 730, also run `trend report` with the program of each earlier freeze that counts: in a separate copy at its tag, with `research/forward/` copied into it. Add its verdict file to the others. If an old program cannot finish, a person writes the error into `could-not-finish-freeze-N.txt`; the claim says so. This file is **not** a verdict file.

**There is one forward test under this specification.** After it has ended in any way, or after a change of rules, a new test needs a new specification. That document must list this test with its days, result and reason (section 7.3).

## 7. Metrics and verdict

### 7.1 Definitions
R(d) = E(d)/E(d-1) - 1, with E before the first day = 10,000. n = number of days.

- Sharpe = mean(R)/sd(R)*sqrt(365), sd with n-1, no interest deducted. If sd = 0, Sharpe = 0.
- MDD = largest value of 1 - E(d)/peak, where peak starts at 10,000.
- **Primary: D = Sharpe(S) - Sharpe(M)**, base costs.
- Secondary, always all reported, for S and every row of section 5: net return, yearly growth, volatility, Sharpe, MDD, days in the longest
  drawdown, average exposure, turnover per year (traded value / average E), fills, fees plus slippage, worst day, result per calendar year;
  also Sharpe(S) - Sharpe(V) and Sharpe(S) - Sharpe(H) with intervals.

*Why not make drawdown the primary metric?* The largest fall is one event per period. Its uncertainty cannot be
estimated from so few events. It is therefore a required condition, not the statistical test.

### 7.2 Uncertainty: paired stationary bootstrap
S and M are resampled on the same days. For each mean block length K = 10, 20, 60 days:

    g = std::mt19937_64(20261226 + K);  10,000 repetitions, one after the other from the same g
    each repetition:  i = g() % n ;  repeat n times:  take day i ;
                      if (g() % K == 0)  i = g() % n   else  i = (i+1) % n        (also after the last day)
    D* = Sharpe(S*) - Sharpe(M*)
    p(K) = (1 + number of repetitions with D* - D >= D) / 10001

**p = the largest of the three p(K).** Also print, for each K, the sorted D* values number 500 and 9,501 (counted from 1): the 90% interval.

I checked the false-alarm rate on artificial data with changing volatility and a true D of about zero (2,000 samples, 499 repetitions each). At a
nominal 5% it was 3.9% (570 days) and 4.4% (730 days); at a nominal 1.25% it was 0.5% and 1.0%. So the test is about right, slightly cautious, on such data. Real markets can differ.

### 7.3 Correction for the number of tries

- **Historical test: p <= 0.0125** (0.05/4). Four rules were considered by this team: trend, volatility scaling,
  cross-sectional momentum, 200-day average. Every *additional* rule scored on this period raises the 4, also afterwards. Repeated runs: section 6.4.
- **Forward test: p <= 0.04.** One rule, one opponent, one look, on new data. The remaining 0.01 is for all later forward tests of this team together: the k-th test (k = 2, 3, ...) may use at most 0.01/2^(k-1).
  This removes the reward for stopping a bad run and trying again.
- Not corrected, because it cannot be: the thousands of rules tried in the literature, and our knowledge of prices. One source tested 7,846 rules.
  This is why a historical pass is only "promising".

### 7.4 Verdict rules (the same for both tests, only the p limit differs)

Check in this order. The first match is the verdict.

1. **FAIL** if a condition holds that does not need M: net return of S <= 0; Sharpe(S) - Sharpe(V) <= 0; the drawdown stop of section 9.3 was triggered.
2. **NOT VALID** (no verdict) if M is outside the tolerance of section 5, with base or with pessimistic costs.
3. **FAIL** if D <= 0, or MDD(S) >= MDD(M).
4. **PASS** if all of these hold: p <= limit; MDD(S) <= 0.80 * MDD(M); D > 0 with pessimistic costs for S and for M (weights of M computed again).
5. **INCONCLUSIVE** in every other case.

The limit of 0.80 (at least a fifth smaller) is a judgement [J]: a smaller gain would not justify the effort. Net return above 0 is required because cash is the alternative. V is there
to show that trend adds something to sizing. Report every failed condition, not only the first. How the forward test can end early: section 7.6.

**What the words mean.** PASS: every property we would want was seen, and chance is an unlikely explanation of the main one. FAIL: at least one property that a useful rule needs was
absent in this period: a better risk-adjusted result, a smaller fall, a gain, or a contribution from trend. INCONCLUSIVE: all four were present, but not strongly enough.
FAIL is therefore easy to reach. I keep it so on purpose: each condition stands for a sentence we would otherwise claim. The conditions are those of version 1. I did not loosen them after seeing the table in section 7.5.

### 7.5 Statistical power, honestly
Approximation: standard error of D = sqrt((2-2r)/years), with correlation r = 0.7 assumed. The program prints the bootstrap value.

| | Historical, 1.56 years | Forward, 2 years |
|---|---|---|
| Standard error of D | 0.62 | 0.55 |
| D needed for the p limit | about 1.4 | about 1.0 |
| Chance to reach it if the true D is 0.3 | 4% | 11% |
| Chance to reach it if the true D is 0.5 | 8% | 20% |
| Chance of D <= 0 although the true D is 0.3 | 31% | 29% |

- A true D of 0.3 needs about 45 years of forward data for 80% power.
- Random timing is not neutral: it lowers Sharpe, because time in cash wastes diversification over time. So D > 0 is a harder test than "better than random".

**Chance of each verdict, all conditions applied.** Complete runs of S, M and V on artificial prices, 4,000 samples per row, 999 bootstrap repetitions:

| Days, p limit | Market | Trends | Mean D | FAIL | INCONCLUSIVE | PASS |
|---|---|---|---|---|---|---|
| 730, 0.04 (forward) | no drift | none (no skill) | -0.23 | 91% | 8% | 0.7% |
| | rising | none (no skill) | -0.23 | 87% | 13% | 0.8% |
| | no drift | weak | -0.13 | 88% | 10% | 1.2% |
| | no drift | clear | 0.11 | 78% | 18% | 4% |
| | rising | clear | 0.07 | 72% | 24% | 4% |
| | no drift | strong | 0.82 | 46% | 34% | 20% |
| | rising | strong | 0.71 | 39% | 41% | 21% |
| 570, 0.0125 (historical) | no drift | none (no skill) | -0.26 | 92% | 7% | 0.3% |
| | falling | none (no skill) | 0.02 | 96% | 4% | 0.3% |
| | falling | weak | 0.10 | 95% | 5% | 0.5% |
| | falling | clear | 0.32 | 90% | 9% | 1.1% |
| | falling | strong | 1.03 | 64% | 27% | 8% |

Artificial prices: volatility 45% (BTC) and 65% (ETH) that changes over time, correlation 0.8, 500 warm-up days. "Rising" and "falling" mean a yearly drift of +0.7 and -1 times volatility. "Weak", "clear"
and "strong" trends add a slow common component (correlation 0.97 from day to day) of 0.05, 0.10 and 0.20 times the daily volatility. "Clear" is my upper guess for a realistic case; "strong" is there only to show that the test can succeed [J]. These are examples, not forecasts for real markets.

- FAIL is the most likely verdict in every realistic row, for a useless and for a useful rule. So FAIL says little about whether the rule works.
- PASS is rare: at most 4% in the realistic rows. A useless rule passes in less than 1% of cases.
- In a falling market the main cause of FAIL is a negative net return (77% to 88% of samples without strong trends). A rule that can only hold or not hold coins rarely earns money there.
- M was outside the tolerance of section 5 in 1 of these 48,000 runs. Its average weight differed from that of S by at most 1.5%.

### 7.6 Exact wording of the claims
Replace the brackets. Always add: D, its 90% interval, p, both MDD values, the net returns of S and H, and the average exposure of S and M.

**Historical**
- **PASS:** "On past prices whose general path we already knew, the trend rule had a better risk-adjusted result and a smaller
  largest fall than a constant mix with the same average exposure. This is promising, not proof. It does not show that the rule beats holding Bitcoin."
- **FAIL:** "On past prices, the trend rule did not meet our conditions: [failed conditions]. This gives no support for using it. The test is weak, so it does not prove that the rule is useless."
- **INCONCLUSIVE:** "On past prices, the trend rule looked better than a constant mix with the same exposure, but [the difference is within what chance can produce / unmet conditions]. No conclusion can be drawn."
- **NOT VALID:** "On past prices, no fair comparison was possible: the average exposure was [..] for the trend rule and [..] for the constant mix. There is no verdict."
- **More than one run, always add:** "This test was run [n] times because of program errors. The least favourable verdict counts. All verdicts: [freeze, verdict, net return of S, reason]."

**Forward, complete (730 days)**
- **PASS:** "On 730 days recorded after the rules were frozen, the trend rule had a better risk-adjusted result and a smaller largest fall than a constant mix with the same average exposure. This is one period of simulated trading. It is no guarantee for the future."
- **FAIL:** "On 730 days of new data, the trend rule did not meet our conditions: [failed conditions]. We do not recommend it. The test is weak, so it does not prove that the rule is useless."
- **INCONCLUSIVE:** "On 730 days of new data, the result is not distinguishable from chance or missed a condition: [conditions]. No conclusion can be drawn."
- **NOT VALID:** "On 730 days of new data, no fair comparison was possible: the average exposure was [..] for the trend rule and [..] for the constant mix. There is no verdict."

**Forward, not complete.** x = number of evaluated days. D and p are not computed. Give net return and MDD of S, M and H for the x days.

`trend report` uses the first row that applies. "Today" is the server time, which it must read first; without it there is no report. Only exception: a closed source (9.4).

| Case | Status | Wording |
|---|---|---|
| Stopped by hand (9.3) | FAIL | "The forward test was stopped by hand after [x] of 730 days. It counts as failed. Reason given: [reason]." |
| Data loss (9.4) | no verdict | "The forward test ended after [x] of 730 days because market data was missing for more than 7 days. It has no verdict." For a closed source: "... because the data source closed. It has no verdict." |
| Today is F0 + 760 days or later, and no freeze has a verdict file (`could-not-finish` files do not count) | FAIL | "The forward test was abandoned. Last update: day [x] of 730. It counts as failed." This also holds if all 730 days are stored |
| All 730 days are complete | verdict of 7.4 | the sentences above |
| The last row of `seen.csv` is more than 31 days old | none | "The forward test has had no update since [date]. Day [x] of 730. No conclusion." |
| Otherwise | none | "The forward test is running. Day [x] of 730. No conclusion yet." |

If the rules are changed after F0, the test ends as FAIL: "The forward test was ended after [x] of 730 days because the rules were changed. It counts as failed." If they are changed before F0, the test never began, and the new specification says so. A person
writes these two, because the program cannot see them.

**Always add to a forward statement:** the publication sentence (6.3), and, if a correction was made after F0: "The program was corrected [n] times after the start. The least favourable verdict counts. All versions: [freeze, date, reason, net return of S in its last report, verdict if any]."
**One FAIL is final at once**, also if the verdict of another version is missing; the claim names the missing ones.
**A data loss ends the test for all versions**, because they share `events.csv`. Without a FAIL, its sentence is the final statement, whatever other verdict files say or if they are missing; the claim names the missing ones.
In a test with 730 complete days and without a FAIL, there is **no final claim** as long as a counted freeze has neither a verdict file nor a `could-not-finish` file. The only wording is then: "The 730 days are complete, but the verdict of program version(s) [..] is still missing. No conclusion yet."

If nobody publishes anything, no rule can force it: outsiders can only see that a public freeze has no result.

If S returned less than H, the text MUST say so in the next sentence.

## 8. Robustness checks, fixed in advance
Change **one thing at a time**. Run each on Development, Historical test, and the whole 2018-09-01 to 2026-10-22. Print all rows, with D (against
an M computed for that variant), MDD of S and M, net return and fills.

| Group | Variants | Count |
|---|---|---|
| Lookbacks | without 5 and 10; without 250 and 360; all times 0.8 (4, 8, 16, 24, 48, 72, 120, 200, 288). Divide by the number of models | 3 |
| Volatility target | 20%; 30% | 2 |
| Volatility window | 60 days; 120 days (divisors 60/59 and 120/119) | 2 |
| Band, for unchanged votes | none (order = full every day); 40% (5*abs(w-cur) > 2*w) | 2 |
| Cost | pessimistic; stress | 2 |
| Fill, first allowed hour | d 00:00; d 02:00; d+1 01:00 (window then d+1 01:00 to 23:00) | 3 |
| Day boundary | all daily times moved by +8 h; by +16 h. The last day is then 2026-10-21, so that no sealed hour is used; in the forward test it is F0+728 | 2 |
| Coins | BTC only; ETH only (500000 cap stays, the rest is cash) | 2 |
| Bad data | a fill later than the first allowed hour costs an extra 5000 ppm slip | 1 |
| | **Total** | **19** |

- d+1 fill: the order keeps its quantity; the next decision (d+1 00:00) is made as if it had filled at C(d), without costs (buy value rounded up, sell value down), and with `done` = votes(s). If it is then cancelled, holdings are corrected and `done` = -1, so that the next decision trades.
  Sells are limited to what is held. If the last day's order would fill after the period, drop it.
- Start dates: S and M from 2019-09-01, 2020-09-01, 2021-09-01, 2022-09-01, 2023-09-01, to 2026-10-22, base costs.
- Subperiods, cut from the whole-period run: each calendar year, and the market report's regimes with these exact days. A turning day is the last day of the regime that it ends:

| First day | Last day | Regime |
|---|---|---|
| 2018-09-01 | 2018-12-15 | end of the long fall |
| 2018-12-16 | 2019-06-26 | recovery |
| 2019-06-27 | 2020-02-14 | false starts, sideways |
| 2020-02-15 | 2020-03-12 | crash |
| 2020-03-13 | 2021-04-13 | strong rise |
| 2021-04-14 | 2021-07-20 | deep fall |
| 2021-07-21 | 2021-11-08 | second peak |
| 2021-11-09 | 2022-11-21 | long fall |
| 2022-11-22 | 2025-10-06 | long, calmer rise |
| 2025-10-07 | 2026-10-22 | fall |

  The report writes only "2020-02" for the end of the third one. Its next row starts on 2020-02-14, so I use that as the turning day. Show 12 March 2020, 13 May 2022 and 10 October 2025 separately.
- **"Fragile" label.** For a claim about a period, look at that period and, for historical claims, also at the whole period. If D of S is above 0 in the period of the claim, but in at least one of these periods D of S is <= 0, or D <= 0 in 5 or more
  of the 19 variants (counted within that one period), add: "The result is fragile: it disappears under small changes or in the longer period."
  With more than one freeze, use the results of the freeze whose verdict counts (section 6.4).
- For the forward claim, run the 19 variants on the 730 forward days, once, after day 730. The historical list is not used for it.
- No variant may replace S, or be shown without the others. Variants do not raise the 4 in section 7.3, because none can be chosen.

## 9. Software requirements

### 9.1 Fit with the existing code
Checked: `Runner`, `Simulator` and `RiskGate` work on order-book records, with a latency in milliseconds. They cannot take hourly candles.
`RiskGate` defaults (1,000 per order, kill at a loss of 100) would stop S at once. `Bars` rejects gaps and one-hour steps. `history` downloads only 1m, at most 2,000 days.

- **Do not force candles through `Runner`, and do not weaken its limits.** Add a separate, small path:
  - `src/trend.hpp`: pure rules, candle account, statistics. No clock, no I/O, no global state.
  - `src/trend.cpp`: command line and files. `tests/trend_tests.cpp`. New Makefile targets, included in `make test`.
- Reuse `fixed.hpp`, `net.hpp` (`https_get`), `messages.hpp` (`Json`), and the rounding direction of `Simulator`.
- `history`: add an optional fifth argument `1m` (default) or `1h`, and a higher day limit. The behaviour for 1m MUST stay the same. All existing tests must pass.
- Backtest, controls and paper mode MUST call the same decision and fill functions.

| Command | Action |
|---|---|
| `trend dev` | Development, no verdict |
| `trend historical` | Historical test, writes `research/historical-freeze-N.txt`. Never overwrites: if the file exists, prints it |
| `trend whole` / `trend robustness` | Whole period / section 8. Refuse until the historical result of this freeze exists |
| `trend paper` | One update of the forward test and its progress report, then exits |
| `trend report` | Forward report from stored files; downloads only the server time (closed source: see 9.4). Applies the table in 7.6. A verdict or final status is written once to `verdict-freeze-N.txt`, with the server time, for 730 days with the 19 variants. Before that: progress, no D and no p |
| `trend verify` | Recomputes the forward journal from stored candles and compares each byte |

**Every command that scores real prices refuses unless** the guarded files (6.3) in the working copy are identical to those in one annotated tag `freeze-N` (the highest N that matches), and the program was built from exactly these sources.
For `trend paper` it must be the highest `freeze-N` that exists. HEAD may be a later commit, because results are committed after the tag. Other changed files do not matter.
There is no option to switch this off. So a repeated historical run of one freeze gives the same bytes, and a crash or a deleted file gives no new look.

**Paths.** All of these are tracked by Git, and none is in an ignored folder:

| Path | Content |
|---|---|
| `research/run_log.csv` | One line per command on real data, written **before** any performance is computed: UTC time, command, freeze, HEAD commit |
| `research/{development,historical,whole,robustness}-freeze-N.txt` | Results; if needed `could-not-finish-historical-freeze-N.txt`, written by a person |
| `research/history/BTCUSDT_1h.csv`, `ETHUSDT_1h.csv` | Historical candles, 2017-08-18 to 2026-10-22, about 8 MB each. Part of the freeze, because the exchange may correct old candles |
| `research/forward/`, shared by all freezes | `BTCUSDT_1h.csv`, `ETHUSDT_1h.csv` (from 2026-10-23), `seen.csv`, `events.csv`, `differences.log`; if needed `source_closed.txt` and `source_closed_notice.txt` |
| `research/forward/`, one per freeze | `journal-freeze-N.csv`, `decisions-freeze-N.csv`, `report-freeze-N.txt`, `verdict-freeze-N.txt`; if needed `could-not-finish-freeze-N.txt`, written by a person |

Not tracked: `data/trend/` with the lock file and the kill file. Use a lock of the operating system (`flock`), so that a crash releases it. The program writes files; a person commits them.

### 9.2 Determinism
Same candles and same code give byte-identical journals, on macOS and Linux. No random numbers except section 7.2. No `std::uniform_*` distributions,
because they differ between libraries. The journal starts with all parameters and F0. Freeze number and commit id are in the
file name, the report and the run log. The forward journal holds S only: decisions, fills, and E(d) **before** any final sale. The decision for day d is
written when d may be decided. The fills of day d and E(d) are written only when day d is complete (9.4), in the order of section 3, so that a late answer for one coin cannot change the order of lines. The final sale appears in the report only.

### 9.3 Risk limits (in the candle account, checked in code, not only in tests)
- Long only. Cash and quantities never below zero. No borrowing. At most one order per coin per day.
- Target weight per coin: at most 500,000 ppm for S, V, H and A200, also in all variants; at most 1,000,000 ppm for BTC and 0 for ETH in B; at most 1,000,000 ppm for M. The sum is at most 1,000,000 for each portfolio. A violated limit stops the program with an error.
  These limits apply to *targets*. The weight that a portfolio *has* may rise above them with the price. M always keeps the sum limit without borrowing: the weights of S add up to at most 1,000,000 on every day, so their averages do too.
- **M never blocks an ending.** If M still cannot be calculated, the progress report and the first three rows of the table in 7.6 are written without M's numbers, and say so.
- **Drawdown stop:** if E(d), before any final sale, is 50% or more below the highest E so far (start included), all later targets of S are 0, for good. It applies in backtest and paper mode, to S only.
  S aims at 25% volatility or less, so this would mean that something is badly wrong. A tighter stop would be an untested trading rule.
- **Manual kill of the forward test.** The file is **`data/trend/KILL_FORWARD`**. The recorder's `data/KILL` has **no effect** on this program, and the other way round. It is in the
  working copy in which the test runs. Its first line is the reason. `trend paper` refuses an empty file, and refuses a kill before F0, because nothing runs yet. In both cases it changes nothing.
  - When `trend paper` sees it: K = the UTC date of the server time, plus one day. Append `kill,<server_ms>,<K>,<reason>` to `events.csv`, **before** the journal is written. In `events.csv` only the **first** line of any kind counts (kill or data loss). Deleting the kill file later changes nothing.
  - The test ends with day **K-1**. All decisions up to and including K-1 are made as usual, also those not yet written. Nothing is set to zero in the past. The final sale of section 3 is made at the close of day K-1.
  - K alone rebuilds the same trades after a crash at any step. If K-1 is on or after day F0+729, the test is complete and the kill is ignored.

### 9.4 Paper mode and restart safety
The program keeps **no hidden state**. It stores candles and recomputes everything from them. So a crash or a restart cannot change the trades. A pause does not change them either, *as long as the exchange does
not add or correct candles later*. If it does, the version that we stored first counts.

Each run of `trend paper`:
1. Take a lock file; a second copy exits.
2. Get server time from `/api/v3/time`. The local clock is never used. If this fails, change nothing, exit with an error, and, if a kill file exists, print "KILL NOT RECORDED".
3. First, if the stored files already prove a data loss that is not in `events.csv` (a crash after `seen.csv`), append it now, with the server time of the last `seen.csv` row. Then, if a valid kill file exists and `events.csv` has no kill or data loss yet, append the kill to `events.csv` now (section 9.3). This needs only the server time, so a failed download cannot delay a kill.
4. Download candles for both coins, from the 48th-last stored one on. If any request fails or an answer is incomplete, store no candles and no `seen.csv` row, and exit with an error. A failed download must never look like an exchange outage: a
   gap counts as real only if a successful answer covers the hours before and after it.
5. Append the finished candles (close time < server time) that are not too late. A stored candle is never changed.
   If the exchange now gives other values for a stored one, keep ours and log the difference in `differences.log`.
   **Wrong values stored through a program error** also stay, and all versions use them. Correct the program (6.4) for later candles. The claim names each wrong candle with both values, and a PASS becomes INCONCLUSIVE; a person applies this.
   **Too late:** a candle that is not stored and whose open time is before max(newest stored open time, newest `seen` value from *earlier* runs) for that coin, whatever its day. It is logged and never used.
   A candle whose open time *equals* the earlier `seen` value was the unfinished one. It is used normally.
6. After the candle files, append one row to **`seen.csv`**: `server_ms,btc_seen_ms,eth_seen_ms`. `seen` = the earlier of (a) the newest open time in the answer for that coin, **finished or not**, and (b) server_ms rounded down to the full hour.
   Limit (b) prevents that a candle which was still unfinished at the server time, but passed during the download, is later called too late.
   This is the stored proof of how far each answer reached. **Day d-1 is complete, and day d may be decided,** only if one row has server_ms at or after d 00:05 and both seen values at or after d 00:00. During an exchange
   outage the decision waits and is marked late.
7. Recompute the forward test from F0, from the stored files only. The new journal MUST begin with the old journal of the same freeze; otherwise stop with an error.
8. Append to `decisions-freeze-N.csv` the server time at which each decision was first written: **on time** if before d 01:00, otherwise **late**. After a correction, a decision also counts as on time if an earlier freeze wrote the same
   decision (day, coin, order) on time.

Write every file to a temporary file, flush, rename. The order is: `events.csv` (kill), candles, `seen.csv`, `events.csv` (data loss), journal, decisions, report. A test with last day X is finished when day X+1 could be decided by the rule in step 6.

- Fills and prices are the same for late decisions, because the rules are frozen. But a late decision was not logged before its outcome. Report the on-time share.
  If it is below 90%, add to every forward claim: "Many decisions were calculated afterwards by the frozen program."
- Schedule: once a day between 00:05 and 00:55 UTC. Scheduling is the user's choice; the program does not install anything.
- Results of S and all controls may be shown at any time with the "no conclusion yet" sentence. D and p are computed only after day 730. The end date never moves.
- **Data loss.** For each coin, T = end hour of its last valid candle (open time + 1 h), or F0 if there is none since F0, plus 168 hours. The test ends if the coin's next valid candle does not start by T, and the newest `seen` value of **either** coin is later than T.
  Last day = the earlier of the UTC date of T and the newest complete day (step 6) in `seen.csv`. Append `data_loss,<server_ms>,<last day>,<symbol>` to `events.csv` before the journal. A decision already written for the next day stays in the journal without effect.
  If the last day is F0+729 or later, the test is complete and the event is ignored. Not running the program is not data loss.
- **Source closed.** The program cannot tell a closed source from a network fault. A person decides, with evidence: the file `research/forward/source_closed.txt` holds `closed <date>`, `evidence <address of the operator's public notice>` and
  `notice_sha256 <hash>`, with the saved notice next to it as `source_closed_notice.txt`. `trend report` accepts it only if the hash matches and no `seen.csv` row has a server time after the closing date. The test then ends as data loss; its last day is the last day
  that `seen.csv` proves complete. If the server time cannot be read and this file is accepted, `trend report` uses the later of the local clock and the last server time in `seen.csv`, and writes "time from local clock" into its output.
  Without a public notice there is no such exit: the test becomes "abandoned" at F0 + 760 days and counts as FAIL. If only the address of the source changed, correct the program (section 6.4).

### 9.5 Required tests
1. **No look-ahead, cut:** cut the data after each of at least 50 days; all earlier decisions and fills stay byte-identical.
2. **No look-ahead, change:** change every candle from d 00:00 on; the decision for d stays the same. Change only the 00:00 candle of d; the fill at 01:00 stays the same.
3. All worked examples of section 10, exact.
4. Data: missing hour, zero-volume candle at 23:00 and at 01:00, day without data, unfinished candle, duplicate, 3x price jump (warning, price used), different gaps per coin.
5. Seal: any evaluated hour from 2026-10-23 to F0-1 is refused; no output holds a close, return or state of those days.
   Freeze, in a temporary repository: each scoring command refuses with a changed guarded file (also a candle file), without a tag, with a lightweight tag, and with a program built from other sources. Changing an unrelated file is allowed. `historical` never overwrites.
   F0 stays the same after `freeze-2`.
6. Account: random weights and prices for 10,000 days; no negative cash or quantity; define the slippage cost of a fill as |price - open| * quantity,
   exact, with the *rounded* price. Then the change of E equals price gains minus fees minus slippage cost, up to 1 unit of 1e-8 per fill plus 2 units per day.
7. Restart: kill `paper` after each write step; run again; the journal equals an uninterrupted one. Late runs give the same fills if the answers are the same. A kill during a pause leaves all days up to K-1 unchanged
   and survives a crash after each write. `data/KILL` has no effect. An empty kill file and a kill before F0 are refused. Server time 01:59:59.5 with an answer that already
   contains the 02:00 candle: the 01:00 candle is stored by the next run and used.
   After a crash between `seen.csv` and the data-loss event, the event is the same, also with a new kill file or if the exchange adds the missing candles.
8. Controls: for target weights 0, 1,000, 20,000, 60,000 and 500,000 ppm and prices that fall 1% a day, M's average is within the tolerance (10.7). A result outside the tolerance gives NOT VALID, or FAIL if a condition without M fails.
   A vote change trades inside the band. A cancelled order is tried again. Several freezes, historical and forward: the least favourable verdict is reported, and all are listed. Each row of the table in 7.6 has a test,
   with server time F0+759 and F0+760 days, and 31 and 32 days after the last update. With all 730 days stored, the first report on F0+760 says "abandoned", never PASS, also if a `could-not-finish` file exists.
   Without server time, `report` works only with an accepted `source_closed.txt`, and says that it used the local clock. One FAIL and one missing verdict give FAIL; a data loss and one missing verdict give the data-loss sentence.
   An average weight of S of 600,000 ppm in one coin gives the same w for M, a progress report and, after a kill, FAIL. A missing historical result is reported as missing. Zero volatility gives scale 1,000,000. The verdict function: one case for each condition and each boundary, including equal drawdowns of zero.
9. A mutation check: shifting the decision to use C(d) instead of C(d-1) MUST make test 2 fail.
10. The close from 1h candles equals the 1d candle's close for days without gaps (at least 100 sampled days before 2026-10-23; this checks data, not performance).

## 10. Worked examples (made-up prices)

**10.1 One model, N = 3.** Closes 100, 102, 101, 105, 104, 103, 103, 106.

| Day | Close | H | L | State after the close |
|---|---|---|---|---|
| 1, 2 | 100, 102 | | | cash (fewer than 3 closes) |
| 3 | 101 | 102 | 100 | cash: 101 is not the highest |
| 4 | 105 | 105 | 101 | **hold**, stop2 = 206 for day 5 |
| 5 | 104 | 105 | 101 | 208 > 206: hold, stop2 = 206 |
| 6 | 103 | 105 | 103 | 206 <= 206: **cash** (exactly at the stop) |
| 7 | 103 | 104 | 103 | cash |
| 8 | 106 | 106 | 103 | **hold**, stop2 = 209 |

**10.2 Scale.** 90 returns that alternate +a, -a, given directly to the function:
a = 0.01: sigma 0.192120, scale 1,000,000. a = 0.02: 0.384240, 650,634. a = 0.04: 0.768480, 325,317.
With 6 of 9 votes and scale 650,634: w = floor(500000*650634*6/9000000) = 216,878 ppm.

**10.3 Orders and fills.** Cash 10,000, no coins. C(s): BTC 50,000, ETH 2,500. Targets 250,000 and 150,000 ppm, votes changed. Opens at 01:00: 50,100 and 2,490.
Base costs. C(d): 51,000 and 2,450.

| | BTC | ETH |
|---|---|---|
| Quantity | 2,500/50,000 = 0.05 | 1,500/2,500 = 0.6 |
| Price with slippage | 50,105.01 | 2,490.249 |
| Value | 2,505.2505 | 1,494.1494 |
| Fee | 2.5052505 | 1.4941494 |

Cash 5,996.6007001. E(d) = 5,996.6007001 + 2,550 + 1,470 = **10,016.6007001**. If d is the last day: **10,012.1791021**. Weights at the close: 254,577 and 146,756 ppm.

**Band.** w = 200,000, votes unchanged: cur = 160,000 or 240,000 gives no order (5*40,000 is not above 200,000); cur = 159,999 or 240,001 gives an order. With changed votes, every cur gives order = full.

**10.4 Statistics.** Returns 0.01, -0.02, 0.03: Sharpe 5.06103103, MDD 0.02 (tolerance 1e-8).

**10.5 Bootstrap.** a(i) = (((i*37) mod 101) - 48)/5000 and b(i) = (((i*53) mod 97) - 47)/5000, i = 0..199; a stands for S, b for M. D = 0.908530245 (tolerance 1e-9).
Repetitions with D*-D >= D: K=10: 1,506; K=20: 1,095; K=60: 453. So p = 0.150685.

**10.6 Complete run.** Artificial daily prices, integers scaled by 1e8. x = 20261226; prices p = 10000e8 (BTC) and 500e8 (ETH).
For t = 0..599, for BTC then ETH: x = x*48271 mod 2147483647; open = floor(p*(10000 + x mod 41 - 20)/10000), but open = p on t = 0 (x still advances).
Then x = x*48271 mod 2147483647; g = 25 if floor(t/100) is even, otherwise -20; close = floor(p*(10000 + x mod 601 - 300 + g)/10000); p = close.
Day t has one valid 01:00 candle with this open and close. Models start on t = 0. Evaluate days 400 to 599.

| Check | Expected |
|---|---|
| Closes on day 599, scaled | 1,665,539,174,213 and 19,663,613,653 |
| Day 399: votes; scale; w | BTC 5; 701,693; 194,914. ETH 0; 716,109; 0 |
| First fills | day 400, buy 0.16437 BTC at 11,880.69466986, cash 8,045.21738732; day 402, sell 0.03011 BTC at 11,654.95681703, cash 8,395.79720633; day 402, buy 2.0016 ETH at 194.66143251, cash 8,005.77324868 |
| S: fills; final cash; coins | 114; 10,511.81702501; 0.0597 BTC, 0 ETH |
| S: final E; Sharpe; MDD | 11,505.05025186; 2.6520361643; 0.0791186512 |
| Average weights of S (= w of M) | 231,573 and 113,176 |
| Average weights of M | 231,883 and 113,154: inside the tolerance (2,315 and 1,131) |
| M: fills; final E; Sharpe; MDD | 400; 10,919.18320916; 1.8314566436; 0.0991336605 |
| V: fills; final E; Sharpe; MDD | 4; 11,639.08503392; 1.6042287046; 0.2087658790 |
| H: fills; final E; Sharpe; MDD | 2; 12,114.21362998; 1.5082435033; 0.2905320099 |
| B: fills; final E; Sharpe; MDD | 1; 13,989.45784176; 2.0210576810; 0.2465402309 |
| A200: fills; final E; Sharpe; MDD | 17; 10,597.04523910; 0.6186918535; 0.2622427035 |
| S, slip 1000 ppm: fills; final E; Sharpe | 114; 11,444.95691727; 2.5544452417 |
| M, slip 1000 ppm (w = 231,597 and 113,187): final E; Sharpe | 10,904.13429289; 1.8028147116 |

These prices contain a built-in trend. The numbers test the code. They say nothing about real markets.

**10.7 M with small weights.** Day 0: open and close 50000e8 (BTC) and 2500e8 (ETH). Each later day: open = previous close, close = floor(previous close*99/100). Evaluate days 1 to 99, M's rules, both weights equal, base costs.

| w | Average weight BTC, ETH | Fills | Final E |
|---|---|---|---|
| 100 | 98, 98 | 198 | 9,998.01381911 |
| 1,000 | 989, 990 | 198 | 9,980.15438306 |
| 20,000 | 19,807, 19,807 | 198 | 9,610.42224866 |
| 60,000 | 59,471, 59,471 | 198 | 8,875.87276673 |

A second agent wrote its own program for version 2 from this text alone. All numbers in this section matched, except one printing error of mine (2.0016 ETH), which is corrected.

## 11. Out of scope
Real orders, accounts, API keys, logins, borrowing, short selling, futures, other coins, stop orders inside the day, order-book execution,
parameter search, machine learning, interest on cash, taxes, and any advice to buy or sell.

## 12. Known weaknesses

1. FAIL is the most likely verdict, and PASS is rare, even if the rule works moderately well (section 7.5).
2. The rule follows the paper's formulas, but the paper trades with up to 200% exposure and more coins. Its results do not carry over.
3. Four or five large market falls carry nearly all the historical evidence.
4. S is often mostly in cash. In a long rise it will earn much less than Bitcoin.
5. BTC and ETH move together. Two coins are not two independent tests.
6. The reading of "20%", the 0.80 drawdown limit, the 50% stop and the 01:00 fill are judgements, not evidence.
7. Slippage in a crash was not measured. Daily MDD misses falls inside a day.
8. The checks stop mistakes and simple self-deception. They cannot stop a person who changes the program that does the checking, deletes or replaces local tags, sets a false commit time, edits or deletes forward files or results that are not yet pushed (for example a kill in `events.csv`), or keeps a failed unpublished test secret.
9. A FAIL that was caused by a program error stays a FAIL.

## 13. Changes

### 13.1 From version 2 to 2.1

Not changed: strategy, M, band, stop, statistics, conditions, p limit 0.04, worked examples and their numbers.

| Section | Version 2 | Version 2.1 |
|---|---|---|
| 4, 9.1 | price jump stops the program; `price_exceptions.txt` | **removed**: warning only, price used as received |
| 5 | Sharpe disadvantage of M "0.00 to 0.03", 0.08 | 0.005 to 0.036, 0.086, single runs 0.35. Text only |
| 6.3, 9.1 | `research/freeze-N.txt` with commit, f0, attempt, hashes, published | **removed**. Everything comes from the annotated tags |
| 6.3 | candle files protected by hashes | candle files are in the freeze commit and are guarded files |
| 6.3 F0 | per freeze, or kept for a continued attempt | always from `freeze-1` |
| 6.4, 7.3 | attempts k, "replaced", byte-identical journal, limit per attempt | **removed**. One forward test, one F0, limit 0.04. A corrected program recomputes it. Least favourable verdict of all freezes counts |
| 6.3 | public or private attempt, verdict names with "(private)" | one normal sentence, replaced by a person who can show a server record |
| 6.3 | | separate working copy for the test |
| 7.6 | table of endings; two calendar rules without a clock | ordered table; server time decides 760 and 31 days |
| 9.1 `report` | no download | downloads the server time only; without it, no report |
| 9.1 guard | newest tag must match | highest matching tag; `paper` needs the newest one |
| 9.1 paths | `research/forward-<k>/`; one journal, decisions, report, verdict | **`research/forward/`**; these four files **per freeze**: `journal-freeze-N.csv`, `decisions-freeze-N.csv`, `report-freeze-N.txt`, `verdict-freeze-N.txt` |
| 9.1 run log | data hashes | no hashes |
| 9.2 journal header | parameters, F0, attempt | parameters, F0 |
| 9.3 kill file | `attempt <k>`, then the reason | reason only. Refused if empty or before F0 |
| 9.4 `seen` | newest open time in the answer | the earlier of that and the full hour of server_ms |
| 9.5 | tests 4, 5, 7, 8 | adapted |

### 13.2 From version 1 to 2

Where 13.1 names the same point, 13.1 counts.

Unchanged: hourly source, closes, scale, target weight, fill, slippage, fees, periods, seal dates, metrics, bootstrap, p limits, the single PASS and FAIL conditions, the 50% drawdown stop. New since version 1:

| Section | Version 1 | Version 2 |
|---|---|---|
| 2.1 stop | update `stop2` with today's channel, then sell if 2*C < stop2 | test first with yesterday's `stop2`, sell if 2*C **<=** stop2, then update. A close equal to H always holds |
| 2.4 band | order if abs(w - cur) > 20000 | order if votes changed since the last completed decision (`done`), or if **5*abs(w - cur) > w** |
| 2.4 state | none | `done` per coin: 0 at the start; set when no order is needed or when it fills; kept when cancelled |
| 5 M | band, minimum and steps as for S | trades every day; no band, no minimum, step = 1 unit; average weight checked: max(1% of S's, 500 ppm); outside: no verdict |
| 5 V, A200 | absolute band | the rule of 2.4 with votes = 1 (V), 1 or 0 (A200) |
| 6.2 | no return of sealed days may be calculated | needed internal values allowed; no output or storage except raw candles |
| 6.3 F0 | first midnight after the freeze commit | UTC date of the commit + **8 days** |
| 6.3 | freeze file: commit, f0, attempt | also `btc_sha256`, `eth_sha256`, `published`, optional `reason`. List of guarded files. Public and private attempts |
| 6.4 rerun, historical | new results stand | least favourable verdict of all runs |
| 6.4 rerun, forward | "if a trade changes" | byte-identical journal: same attempt and same F0. Otherwise attempt k+1 with a new F0 |
| 5 H, B | first day only | until the first fill |
| 7.4 order | FAIL first | FAIL without M; NOT VALID; FAIL with M; PASS; INCONCLUSIVE |
| 7.4 | KILL listed as a FAIL condition | moved to 7.6; status FAIL without D and p |
| 7.5 | power of the p condition only | also a table with the chance of each verdict |
| 6.4 after the end | not said | first final status stays; least favourable verdict counts |
| 9.1 historical candles | `data/trend/` | **`research/history/`**, tracked |
| 9.2 journal | not said when lines are written | fills and E(d) only when day d is complete |
| 12 | 8 points | rewritten; new point 8 |
| 7.6 | wording for complete attempts only | wording for each way to end; attempt number; publication sentence |
| 8 band variants | 0; 40000 ppm | none; 40% relative |
| 8 "fragile" | D > 0 in the whole period, 5 of 19 fail there | by the period of the claim; 19 variants on forward data at the end |
| 9.1 commands | `modified files: yes/no`; `historical` refuses a second run | real data refused unless guarded files, program and data match the freeze; `historical` prints the stored result; new `trend report` |
| 9.1 paths | not given (code: `data/trend/forward-N/`, N = freeze) | **`research/forward-<k>/`**, k = attempt. New `verdict.txt` |
| 9.1 run log | written with the run | written before anything is computed; no "modified" column |
| 9.2 journal header | parameters, freeze commit id, F0 | parameters, F0, attempt. E(d) always before the final sale |
| 9.3 weights | 50% for all | 100% BTC for B |
| 9.3 kill | `data/KILL`; targets 0 from the first unwritten decision | `data/trend/KILL_FORWARD` with `attempt <k>` and a reason; last day K-1; no zero targets |
| 9.4 late candle | "for a day already decided" | not stored, and open time before the newest one stored or seen by an earlier run, whatever its day |
| 9.4 data loss | more than 7 days | exact: more than 168 hours, last day defined and stored in `events.csv` |
| 9.4 evidence | not stored | **`seen.csv`**: `server_ms,btc_seen_ms,eth_seen_ms`, one row per successful update; decides which days are complete |
| 9.4 order | download, then kill | kill is stored right after the server time, before the download. Fixed order of files |
| 9.4 source closed | "ends as aborted" | needs `source_closed.txt` with a public notice; otherwise abandoned |
| 3 final sale | not said | in the result, not in fills, turnover, fees or average weights; own line |
| 8 regimes | by reference | exact days; 2020-02-14 ends the third one (the draft used it as the first day of the crash) |
| 9.5 | tests 5, 6, 7, 8 | rewritten |
| 10 | 10.1, 10.6 | new numbers; new band example in 10.3; new 10.7. **10.2, 10.4, 10.5 and the numbers of 10.3 are unchanged** |

### 13.3 Changes from version 2.1 to 2.2

These count before 13.1 and 13.2. Everything else is unchanged.

| Issue | Section | Change | Code |
|---|---|---|---|
| 28 | 7.6, 9.1, 9.4 | With an accepted `source_closed.txt` and no server time, `trend report` uses the later of the local clock and the last server time in `seen.csv`, and says so | yes |
| 29 | 7.6 | One FAIL is final at once; missing verdicts are named | yes, where `report` combines verdicts |
| 30 | 9.4 step 5 | Wrong stored forward candles stay and are named with both values; PASS becomes INCONCLUSIVE | no |
| 31 | 6.4, 7.6, 9.1 | "Could not finish" goes into `could-not-finish-freeze-N.txt`, never into a verdict file, and does not stop the 760-day rule | yes |
| 31 | 12.8 | Files that are not pushed can be edited locally | no |
| 28, 29, 31 | 9.5 test 8 | Cases added | tests |

### 13.4 Changes from version 2.2 to 2.3

These count before 13.1 to 13.3. Strategy, statistics, conditions, periods and all worked examples are unchanged.

| Issue | Section | Change |
|---|---|---|
| 32 | 5, 9.3 | M may have a target up to 1,000,000 ppm per coin, sum at most 1,000,000. S, V, H, A200: 500,000 as before. Limits apply to targets only. M never blocks a progress report or an ending |
| 33 | 9.4 step 3 | A data loss already proved by the stored files is written before a kill and before the download |
| 35 | 7.6 | Own sentence for a closed source |
| 36 | 6.4, 9.1 | A historical result that is in the run log but missing blocks the final claim, except a FAIL |
| 41 | 7.6 | Data loss ends the test for all versions; only a FAIL counts before it |
| 32, 33, 36, 41 | 9.5 tests 7, 8 | Cases added |

Text already clear, only the code is wrong: 37 (1.3) and 38 (9.4 step 8).

### 13.5 Change from version 2.3 to 2.4

Section 8, "Fragile" label: with more than one freeze, it uses the freeze whose verdict counts (issue 43). Section 6.2: the statement about the sealed days is corrected (issue 46). No rule changed.

## 14. Validator's issues and their resolution

| Issue | Resolution | Where |
|---|---|---|
| 1 M's exposure | M trades daily without band, minimum or step. Tolerance checked and printed. NOT VALID outside it, unless S fails without M | 5, 7.4, 7.5, 10.7 |
| 2 Paper | Read. Stop timing, equality and band now follow it. Six deviations listed with reasons | 2.1, 2.4 |
| 3 Expected verdict | FAIL named as most likely. Table with all conditions. Conditions kept, with their meaning | 0, 7.4, 7.5 |
| 4 Changed code | Guarded files, program and data must match the tag. HEAD itself may be later, because the results are committed after the tag | 6.3, 9.1, 9.5 |
| 5 Bug fix gives new looks | Least favourable verdict counts; number of runs in the claim | 6.4, 7.6 |
| 6 Kill file | Own file, in its own path | 9.3 |
| 7 Kill not reproducible | Last day K-1 stored first; the past is never changed | 9.3 |
| 8 "730 days" | One sentence for each ending | 7.6 |
| 9 Disappearing tests | Publication sentence, tracked paths, 31-day schedule, abandoned after F0 + 760. Remaining limit stated in 12.8 | 6.3, 7.6, 9.1, 12 |
| 10 Sealed days | Internal values allowed, output forbidden | 6.2 |
| 11 Limit forbids B | Limits per portfolio | 9.3 |
| 12 Impossible test 8 | Replaced by a tolerance test | 9.5 |
| 13 Rounding limit | Slippage cost defined from the rounded price | 9.5 |
| 14 Pause, ambiguous phrase | Promise limited; "too late" defined by open time | 9.4 |
| 15 Two values of F0 | F0 comes only from `freeze-1` | 6.3 |
| 16 "Fragile" | Tied to the period of the claim | 8 |
| 17 No report command | `trend report` | 9.1 |
| Developer 1 evidence | `seen.csv`, tracked | 9.4 step 6 |
| Developer 2 late candles | The draft's rule is right; now exact, and the same as for issue 14 | 9.4 step 5 |
| Developer 3 kill, failed download | Kill is stored if the server time is known, whatever the download does | 9.4 steps 2, 3 |
| Developer 4 closed source | Human step with a public notice and a hash; otherwise abandoned | 9.4 |
| Developer 5 final sale | In the result, not in the activity numbers | 3 |
| Developer 6 regimes | Exact days | 8 |
| Test 6 slippage | From the rounded price, as in the draft and issue 13 | 9.5 |
| 18, and open part of 4 | No freeze file any more. Data and code are in the tagged commit; F0 comes from `freeze-1`; there is no attempt number. Order after an error given | 6.3, 6.4, 9.1 |
| 19, and open part of 9 | Server time; ordered table; tests at the limits | 7.6, 9.1, 9.5 |
| 20, and open part of 9 | Nothing is replaced. All program versions are listed with result and reason, the least favourable verdict counts, and a harmless correction costs nothing | 6.4, 7.6 |
| 21 Change of the hour | `seen` limited by server time | 9.4 |
| 22 M's disadvantage | Range corrected, effect on verdicts stated | 5 |
| 23 "Published" | Nothing to store before the push | 6.3 |
| 24 Two sentences | One rule: least favourable | 6.4 |
| 25 Before F0 | A kill is refused; a new freeze keeps F0; a change of rules means that the test never began | 6.4, 7.6, 9.3 |
| 26 False price | No stop and no exception file; used as received and named in the claim | 4 |
| 27 `Makefile` | Separate working copy | 6.3 |
| 28 Closed source | Local clock, only with an accepted notice, and stated | 7.6, 9.1, 9.4 |
| 29 Known FAIL | Final at once | 7.6 |
| 30 Wrong stored candles | Stay, are named, and exclude a PASS | 9.4 |
| 31 Local edits, placeholder | Limit stated; separate file that is not a verdict | 6.4, 7.6, 9.1, 12 |
| 32 M above 50% | M's own limit is 100% per coin and in total; same average as S, no borrowing | 5, 9.3 |
| 33 Crash before the event | Stored proof is written first | 9.4 |
| 35 Closed source, false reason | Own sentence | 7.6 |
| 36 Missing historical result | Blocks the claim, except a FAIL | 6.4, 9.1 |
| 37 Days without data, 38 On time | Text was clear; code to be corrected | 1.3, 9.4 |
| 41 Data loss and missing verdict | Data loss is final for all versions, except a FAIL | 7.6 |

No issue was rejected. In one point the solution differs from the validator's words: issue 4 asked that the commit is *exactly* the tagged one. That would block every command after the first result is committed.

