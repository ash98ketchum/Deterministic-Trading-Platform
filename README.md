# Deterministic Trading Platform (C++20)

[![tests](https://github.com/ash98ketchum/Deterministic-Trading-Platform/actions/workflows/tests.yml/badge.svg)](https://github.com/ash98ketchum/Deterministic-Trading-Platform/actions/workflows/tests.yml)

**[Project page](https://ash98ketchum.github.io/Deterministic-Trading-Platform/)** · [Scoreboard](https://ash98ketchum.github.io/Deterministic-Trading-Platform/scoreboard.html) · [Research log](RESEARCH.md)

A real-time trading simulator for crypto. It records live Binance trades and order-book
updates, maintains and audits its own order book, predicts short-term price direction, and
paper-trades strategies with fees, delay, partial fills, risk limits and a kill switch.
Live runs and replays produce identical results.

## Results

Live prediction run, 24 to 25 December 2026. The model was frozen before the run and
published about 22 minutes into it, and every call was logged before its outcome:

| | Right | Scored calls | Better than always guessing one way |
|---|---|---|---|
| BTC, 1 second ahead | 64.6% ± 0.5 | 22,778 | +14.6 points |
| BTC, 5 seconds ahead | 57.1% ± 0.4 | 39,854 | +7.0 points |
| ETH, 1 second ahead | 66.3% ± 0.5 | 22,992 | +15.7 points |
| ETH, 5 seconds ahead | 58.1% ± 0.4 | 39,789 | +7.7 points |

**This is not a profitable strategy.** The strongest calls are worth 0.3 to 0.8 bps on
average, and a round trip costs about 20 bps in fees. Calls where the price did not move
(about half at one second, a tenth at five) are not scored. The laptop slept for part of
the 24 hours, so predictions cover 12.4 of them. Rules, details and failures:
[RESEARCH.md](RESEARCH.md).

**Market making was tested too, and also loses.** Resting orders avoid most fees, but in 90
simulated variants the price kept moving against them after a fill: about 1 bps of loss per
trade before any fee.

**A slow trend rule failed its historical test.** Its rules were public before the test, which ran
once. It returned 2.92% in 570 days, against 4.35% for a constant mix with the same average
exposure and 14.17% for buy and hold. [Details](#slow-trend-rule-backtest-and-forward-test).

| | |
|---|---|
| Reproducibility | A replay of the live run gave the same 355,753 log lines and order-book hash |
| Order-book accuracy | 1 mismatch in 3,118 audits over two long runs, explained and since fixed |
| Replay speed | 4.5 million recorded events in about 8 seconds, on a laptop |
| Manual kill switch | 13 ms from request to stop, in one live test |
| Automated checks | 1,431, including strategies that send random orders to break the risk limits |

It uses Binance's public market-data hosts. There is no account, no API key and
no code that can place an order. The websocket client, JSON reader and order
book are written from scratch; the only libraries are OpenSSL (TLS) and zstd
(compression).

## Build and run

On macOS: the Xcode command line tools, plus `brew install openssl@3 zstd`.
On Linux: `apt install make clang libssl-dev libzstd-dev`. Every push is built and tested on
Linux; the live runs and speed figures here are from macOS.

```bash
make -j6 && make test
```

```bash
./build/recorder --symbols BTCUSDT,ETHUSDT
```

Ctrl-C stops it cleanly and prints a report. Then replay what was recorded:

```bash
./build/replay data/<session>
```

The `hash` line must match the one the recorder printed.

Paper-trade a strategy live. All fills are simulated; no orders are sent:

```bash
./build/recorder --strategy imbalance:levels=5,threshold_ppm=600000
```

Then prove that a replay produces the same orders, fills and fees:

```bash
./build/replay data/<session> --verify
```

Backtest over any session recorded earlier:

```bash
./build/replay data/<session> --strategy imbalance --sim fee_ppm=1000,latency_ms=200 --journal out.csv
```

For long recordings, use the detached launcher. It keeps going after the terminal
or app is closed, as long as the Mac has power and its lid is open:

```bash
scripts/record_detached.sh --seconds 86400
```

| Option | Default | Meaning |
|---|---|---|
| `--symbols` | `BTCUSDT,ETHUSDT` | Comma-separated symbols |
| `--out` | `data` | Where session folders are created |
| `--strategy` | none | Strategy to run, as `name:key=value,...` |
| `--sim` | see below | Simulated exchange settings, as `key=value,...` |
| `--risk` | see below | Risk limits, as `key=value,...` |
| `--seconds` | `0` | Stop after N seconds (0: until Ctrl-C) |
| `--check-every` | `60` | Seconds between order-book audits (0: off) |
| `--refresh-every` | `300` | Seconds between audits that also renew the whole book (0: off) |
| `--test-drop-every` | `0` | Fault injection: lose one depth message every N seconds |
| `--test-cut-every` | `0` | Fault injection: cut the connection every N seconds |

| `--sim` key | Default | Meaning |
|---|---|---|
| `fee_ppm` | `1000` | Fee in millionths of the trade value (1000 = 0.1%) |
| `latency_ms` | `200` | Round trip: order out plus market data back |
| `cash` | `10000` | Starting cash, shared by all symbols |
| `min_notional` | `5` | Smallest order value accepted |

## How it works

```
websocket --+
            +--> Record --> event log (disk)
REST -------+       |
kill file --+       +-----> Engine --> Strategy --> Risk gate --> Simulator --> journal.csv
                              ^
event log --> replay ---------+   (same code)
```

**Building the book.** The exchange sends changes, not the whole book. The
engine buffers changes, asks for a full snapshot, drops changes the snapshot
already contains, and applies the rest in order. Every change carries an id
range that must continue the previous one. If it does not, something was missed,
so the book is thrown away and rebuilt instead of being silently wrong.

**Auditing the book.** Every `--check-every` seconds an independent snapshot is
downloaded, brought to the same update id, and compared with our book: the top
100 levels on both sides must match exactly. A mismatch is counted and forces a
rebuild.

**Determinism.** The engine does no I/O, never reads a clock and uses integer
prices. Every input is recorded before it is processed, in processing order, so
a replay sees exactly what the live run saw. `--verify` compares every order, fill
and fee, and also a hash of every order-book change.

**Strategies.** A strategy ([strategy.hpp](src/strategy.hpp)) gets callbacks for
book changes, trades, a lost book and finished orders, and returns orders. The only time it can
see is the recorded receive time. All settings are written at the top of
`journal.csv`, so `--verify` always rebuilds exactly what ran.

**Simulated fills.** ([simulator.hpp](src/simulator.hpp)) An order meets the first
book received at least `latency_ms` after it was sent. It takes displayed quantity
from the best price up to its limit, and the rest is cancelled. Quantity already
taken is not available again until the exchange changes that price level. Buys need
cash, sells need the asset, and rounding always goes against us. P&L values open
positions at the best bid, less the fee to sell them.

**No look-ahead.** The tests cut sessions at many points and require every
decision before the cut to be unchanged. A strategy that used future data would
fail.

**Files.** One folder per session, one file per UTC hour. Each file is a series
of checksummed zstd frames, flushed about every 5 seconds, so a crash loses only
the last few seconds. Replay a session as a whole: later files continue the book
from earlier ones.

## Risk limits and kill switch

Every order passes the risk gate ([risk.hpp](src/risk.hpp)). A strategy cannot go around
it or change it. To stop all trading by hand:

```bash
touch data/KILL
```

Running strategies stop within a fraction of a second, and none can start until the file is
deleted. Recording and predictions continue. The kill is recorded like market data, so
replays stop at the same point.

| `--risk` key | Default | What happens at the limit |
|---|---|---|
| `max_order` | `1000` | A buy worth more is refused |
| `max_position` | `2000` | Refused if one symbol would be worth more, counting buys on their way |
| `max_exposure` | `5000` | The same for all symbols together |
| `collar_ppm` | `5000` | Refused if the limit price is more than 0.5% past the best price |
| `max_orders` | `60` | Refused beyond this many orders in any 60 seconds |
| `max_age_ms` | `2000` | Refused if the market data is older, or the clock is off by more |
| `max_blocked` | `20` | **Kill** if more orders than this are refused in 60 seconds |
| `max_loss` | `100` | **Kill** at this loss since the start, after fees |
| `max_drawdown` | `200` | **Kill** at this fall from the highest account value |
| `flatten` | `1` | After a kill, sell everything held (0: keep it) |

A failed book audit also pulls the kill switch. Refusals caused by old or missing data do
not count towards `max_blocked`. A kill lasts for the rest of the run.

Only buys have size and position limits, because a sell can only reduce the position and
must always be possible. The tests run strategies that send random nonsense and check the
limits from the journal alone.

## Signal research

Rules, results and failures are in [RESEARCH.md](RESEARCH.md). In short: short-term
direction is predictable on unseen data, but the moves are far smaller than a 0.1%
fee. To reproduce:

```bash
./build/history BTCUSDT 2025-12-23 365 data/history/BTCUSDT_1m.csv
```

```bash
./build/history ETHUSDT 2025-12-23 365 data/history/ETHUSDT_1m.csv
```

```bash
./build/research_bars
```

```bash
./build/research_ticks data/<training session> data/<test session>
./build/research_maker data/<session> models/v1.model
./build/research_mix data/<training session> data/<test session>
```

## Prediction scoreboard

A frozen model predicts once per second, live, whether each price will be higher or
lower after 1 and 5 seconds. It never trades. Every call is logged before its outcome.

Freeze a model. The file is never overwritten, and its id is the start of its SHA-256:

```bash
./build/train models/v1.model data/<session>
```

Predict live:

```bash
scripts/record_detached.sh --seconds 86400 --strategy predict:models/v1.model
```

Score it, refreshing `scoreboard.html` every 30 seconds:

```bash
./build/scoreboard data/<session>/journal.csv --html scoreboard.html --every 30
```

Several journals of the same model can be scored together.

What stops the score from being flattering:

- The model id is in the journal. A changed model file is refused.
- Calls made up to the end of the training data are left out.
- Outcomes are recomputed from the logged prices. A wrong label, a missing or repeated
  prediction, or a score that came too early stops the program.
- `replay --verify` recomputes every call and price from the recording, so prices
  that were forged consistently are caught there. The scoreboard alone cannot see that.
- The page says whether it shows a live run or a replay.
- Calls lost to a data gap and calls with no price change are counted and shown.

None of this proves to an outsider *when* the model was frozen. For that, publish the
model file or its id (for example in a public Git commit) before the live run starts.

## Slow trend rule: backtest and forward test

A separate program for daily decisions on BTC and ETH, long or cash, from hourly candles. Simulated
money only: it sends no orders and needs no account. Rules, tests, limits and the exact wording of every
result are in [research/03_specification.md](research/03_specification.md). Nothing here is a claim that
the rule works.

**Historical test, 2025-04-01 to 2026-10-22: FAIL.** Simulated money, costs included:

| | Net return | Largest fall | Sharpe ratio |
|---|---|---|---|
| Trend rule | 2.92% | 14.93% | 0.24 |
| Constant mix, same average exposure | 4.35% | 12.87% | 0.36 |
| Buy and hold, half BTC and half ETH | 14.17% | 61.61% | 0.43 |

The result in the wording that was fixed in advance:

> On past prices, the trend rule did not meet our conditions: the risk-adjusted result was not better than that of the constant mix; the largest fall was not smaller than that of the constant mix. This gives no support for using it. The test is weak, so it does not prove that the rule is useless. The trend rule returned less than buy and hold: 2.92% against 14.17%. [D -0.124, 90% interval -1.080 to +0.834, p = 0.5642 with limit 0.0125; largest fall 14.93% for the rule and 12.87% for the mix; net return 2.92% for the rule and 14.17% for buy and hold; average exposure 17.47% (BTC 11.40%, ETH 6.08%) for the rule and 17.48% (BTC 11.40%, ETH 6.08%) for the mix.]

- The rule also failed to beat the mix in this period in all 19 variants of the fixed robustness list.
- It did beat the mix from 2018-09-01 to 2025-03-31 (197% against 86%). That is not evidence: the
  period was already known when the rule was chosen.
- The rules, code and prices were published as [`freeze-1`](https://github.com/ash98ketchum/Deterministic-Trading-Platform/tree/freeze-1) on 27 December 2026,
  before the historical test ran. The prices themselves were past and known, so only the forward test is clean.
- All output, including every variant: [`forward-run` branch](https://github.com/ash98ketchum/Deterministic-Trading-Platform/tree/forward-run/research).
- In the plan, the forward test starts on 4 January 2027. It has no result yet.

```bash
make -j4 build/history build/trend build/trend_tests && ./build/trend_tests
```

Prices are scored only after a freeze. First download the past candles and check them:

```bash
./build/history BTCUSDT 2017-08-18 3353 research/history/BTCUSDT_1h.csv 1h
./build/history ETHUSDT 2017-08-18 3353 research/history/ETHUSDT_1h.csv 1h
make trend-data-check
```

Then commit the code, the documents and both candle files. Only after that commit, set the annotated tag:

```bash
git add Makefile README.md RESEARCH.md src tests research
git commit -m "Add slow trend rule"
git tag -a freeze-1 -m "first version"
```

The commit time of `freeze-1` plus 8 days is the start of the forward test. From then on every command
refuses if a guarded file differs from the tag, or if the program was built from other sources. So run the
test in its own copy, and go on working in this folder:

```bash
git worktree add -b forward-run <folder> freeze-1
cd <folder> && make build/trend
```

Run all commands below in that copy, with the program that was built there.

| Command | What it does |
|---|---|
| `./build/trend dev` | Development period, no verdict |
| `./build/trend historical` | Historical test. A stored result is printed, never overwritten |
| `./build/trend whole`, `./build/trend robustness` | Whole period; fixed list of 19 variants. Only after `historical` |
| `./build/trend paper` | One update of the forward test. Run it once a day between 00:05 and 00:55 UTC |
| `./build/trend report` | Status of the forward test, and its verdict after 730 days |
| `./build/trend verify` | Recomputes the forward journal and compares every byte |

Results go to `research/`, the forward test to `research/forward/`, and each run adds a line to
`research/run_log.csv`. The program writes these files; you commit them. It installs no schedule.

To stop the forward test for good, create `data/trend/KILL_FORWARD` **in the copy where the test runs**, with the
reason in its first line. In any other folder the file has no effect, and nothing warns you. It works at the next
`trend paper`: the UTC day of that run is the last day of the test, which then counts as failed. `data/KILL` belongs to the recorder and has no effect here.

After an error in the program: correct it, add a test, commit, set `freeze-2` with the reason as its message, build
again, and repeat the runs. The least favourable verdict of all freezes counts. After day 730, the program of each
earlier freeze must also write its report; section 6.4 of the specification says how.

## Known limits

- The `imbalance` strategy is an example that exercises the framework. It has not
  been shown to predict anything or to make money.
- Fills are simulated. Real orders would also move the market, and other traders
  would react to them; neither is modelled. This matters more for larger orders.
- Long only, and only orders that trade immediately: no short selling and no
  resting orders, so no maker fees or queue position. Market making exists only as a
  study on recordings (`research_maker`), outside the risk gate.
- Loss limits are triggers, not guarantees. Selling takes time and costs fees and spread, so
  the final loss is somewhat larger than the limit, and much larger if the price jumps.
- After a kill, nothing can be sold while market data is missing. If the program itself dies,
  its simulated positions die with it; a real account would need protection on the exchange.
- A restart begins with a fresh account and fresh limits, unless `data/KILL` exists.
- `latency_ms` is an assumption, not a measurement of this connection. Fees are
  charged in quote currency; Binance normally takes them from the asset bought.
- A snapshot covers 5,000 levels per side, about 2% of the price for BTC, and is renewed
  every 5 minutes. If the price moves further than that in between, untouched levels can
  be missing until the next audit or renewal.
- Trades that happen while disconnected are counted as missing, not downloaded
  afterwards.
- Book changes arrive in 100 ms batches, so faster dynamics are not visible.
- Binance closes every connection after 24 hours. The recorder reconnects, which
  leaves a short hole that is counted.
