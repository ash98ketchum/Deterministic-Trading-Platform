# Market facts for a longer-horizon strategy

Agent 2, market research. Checked 26 December 2026, 16:46 to 17:15 UTC. Research only: no strategy was
tested. This is not investment or legal advice.

**Labels.** [M] measured by us from a public endpoint on that date. [V] read on the primary source.
[S] secondary source only. [U] not verified. [J] our judgement, not a fact.

## 1. Recommended test assumptions

| Item | Base case | Pessimistic case | Basis |
|---|---|---|---|
| Fee, spot, per side | 10 bps | 10 bps | Binance regular user, no discount [V] |
| Spread + slippage, BTC and ETH, per side, orders up to $10,000 | 1 bp | 5 bps | Measured about 0.001 to 0.5 bp in a calm market; the margin is [J] |
| Spread + slippage, other large coins, per side | 4 bps | 15 bps | Measured about 1 to 7 bps; the margin is [J] |
| **Round trip, BTC and ETH** | **22 bps** | **30 bps** | Sum of the above |
| **Round trip, other large coins** | **28 bps** | **50 bps** | Sum of the above |
| Round trip before 2020 | not used | 40 bps BTC/ETH, 80 bps others | [J]: far lower volume then; old spreads were not measured |
| Expensive-venue check | | 160 bps (Kraken Pro), about 180 (Coinbase US) | Two taker fees, lowest tier, no spread |
| Signal and fill | Signal on a closed bar, fill at the next bar's open | One more bar of delay | [J] |
| Order size limit | At most 0.1% of that bar's quote volume | 0.01% | [J] |
| Data | Binance spot USDT pairs, 1h and 1d, UTC | Repeat with the day cut at another hour | Section 3 |
| Start of test | 2018-01-01 for BTC/ETH | Repeat from 2020-01-01 | 2017 is thin and has bad prints |
| Coin universe | Chosen at each date from past volume only, halted coins included | | Section 3.3 |
| Delisted coin | Sell at the last traded close | Also show a total loss | [J] |
| Missing bars | No signal and no fill; hold the position | Fill at the first bar after the gap, plus 50 bps | [J] |
| Minimum order | 10 USDT | | Exchange minimum is 5, or 1 for some coins [M] |
| Cash return | 0% | 0% | Conservative, simple |
| Perpetual futures, if studied | 12 bps round trip, plus actual funding | 20 bps, plus actual funding | Section 2.3 |
| Benchmarks | Cash; BTC buy-and-hold; exposure-matched BTC | Equal-weight universe | Section 7 |

A strategy that works at 22 bps but not at 30 has too thin a margin to trust [J].

**Warning about unseen data.** This file prints price levels up to 26 December 2026. That includes the
last 61 days, which RESEARCH.md describes as sealed for the earlier bar study. The team therefore
knows the broad path of those days: BTC fell to a new low on 5 December. They are not a clean blind
test any more. Only data recorded after the rules are frozen is.

## 2. Costs

### 2.1 Fees, lowest tier

| Venue | Spot maker / taker | Perpetual maker / taker | Status |
|---|---|---|---|
| [Binance spot](https://www.binance.com/en/fee/trading) | 0.10% / 0.10% | see next row | [V] page viewed 26 Dec 2026 |
| [Binance futures](https://www.binance.com/en/support/faq/360033544231) | | 0.02% / 0.05% | [V] page updated 1 May 2026 |
| [Bybit](https://www.bybit.com/en/help-center/article/Trading-Fee-Structure) | 0.10% / 0.10% | 0.02% / 0.055% | [V] page updated 7 Dec 2026; differs by region |
| [OKX](https://www.okx.com/fees) | 0.08% / 0.10% | 0.02% / 0.05% | Spot [V]; perpetual [S] |
| [Kraken Pro](https://www.kraken.com/pro/fees) | 0.40% / 0.80% | 0.02% / 0.05% | [V] 26 Dec 2026 |
| [Hyperliquid](https://hyperliquid.gitbook.io/hyperliquid-docs/trading/fees) | 0.04% / 0.07% | 0.015% / 0.045% | [V] 26 Dec 2026 |
| [Binance.US](https://www.binance.us/fees) | 0% / 0.019% | | [V] 26 Dec 2026; a separate exchange with its own order book |
| Coinbase Advanced, US | 0.50% / 0.90% | | [S] [report on the 16 Sep 2026 change](https://cryptodaily.co.uk/2026/09/coinbase-advanced-fees-usdc-vip-tiers); official page refused access |

- Paying Binance fees in BNB lowers 0.10% to 0.075%. USDC pairs have a 0.095% taker fee [V]. Do not use
  either as the base case: the first needs a BNB holding, which adds its own price risk.
- Do not assume maker fees on spot. Binance's maker fee equals its taker fee at this tier, and the
  project's own study found adverse selection.
- Binance charged **no** fee on BTC/USDT from 8 July 2022
  ([The Block](https://www.theblock.co/news/ecosystems/2022-07-06-binance-set-to-drop-bitcoin-trading-fees-to-zero-on-select-pairs-globally-156121) [S])
  until about 22 March 2023 (press reports in search results only [U]). Volume in that window is
  inflated. Charge today's fee anyway.

### 2.2 Spread and slippage, measured [M]

Binance spot, 12 order-book snapshots over about two minutes near 16:52 UTC, Saturday 26 December
2026. Cost of a market buy against the middle price, in bps. Median, with the worst of 12 in brackets.

| Pair | Full spread | $100 | $1,000 | $10,000 |
|---|---|---|---|---|
| BTCUSDT | 0.002 | 0.001 (0.001) | 0.001 (0.001) | 0.001 (0.001) |
| ETHUSDT | 0.06 | 0.03 (0.03) | 0.03 (0.03) | 0.03 (0.47) |
| SOLUSDT | 1.7 | 0.8 (0.8) | 0.8 (0.8) | 0.8 (2.3) |
| XRPUSDT | 1.2 | 0.6 (0.6) | 0.6 (0.6) | 0.6 (1.7) |
| BNBUSDT | 2.1 | 1.1 (1.1) | 1.1 (1.1) | 1.1 (2.1) |
| DOGEUSDT | 2.0 | 1.0 (1.0) | 1.0 (1.0) | 2.0 (2.5) |
| ADAUSDT | 7.9 | 3.9 (3.9) | 3.9 (3.9) | 3.9 (5.6) |
| LINKUSDT | 1.3 | 0.6 (0.6) | 0.6 (1.1) | 2.6 (3.1) |
| LTCUSDT | 2.4 | 1.2 (3.0) | 1.4 (3.5) | 4.7 (6.4) |
| AVAXUSDT | 1.8 | 0.9 (2.4) | 1.2 (3.2) | 5.7 (7.4) |

- This is one calm holiday weekend sample. It says nothing about a crash, so the pessimistic case is
  much larger. We found no free primary source for spreads during crashes or before 2020 [U].
- For most coins other than BTC and ETH the spread is one price tick. ADA costs more than SOL because
  its tick is large against its price: 0.0001 at $0.13 is about 8 bps. When a coin's price falls and
  its tick does not change, its cost in bps rises.
- For BTC and ETH, fees are nearly all of the cost. Delay and price moves between signal and fill
  matter more than the spread.

### 2.3 Funding on perpetual futures

[Binance rules](https://www.binance.com/en/support/faq/360033525031), page updated 6 March 2026 [V]:

- Payment = position value at the mark price x funding rate. If the rate is positive, longs pay
  shorts. If negative, shorts pay longs. Only positions open at the funding moment pay or receive.
- The default is every 8 hours: 00:00, 08:00 and 16:00 UTC. It can become more frequent in extreme markets.
- The rate includes interest of 0.01% per 8 hours, so in a quiet market longs pay about 11% a year.
- On 26 December 2026, 465 of 854 contracts with listed funding settings paid every 4 hours, 376
  every 8 and 13 every hour [M]. SOLUSDT has had periods of 2 and 4 hours. **Never assume 8 hours;
  use the timestamps.**

Total funding paid by a constant long position, from the public API [M]:

| | 2020 | 2021 | 2022 | 2023 | 2024 | 2025 | 2026 to 26 Dec |
|---|---|---|---|---|---|---|---|
| BTC | 17.2% | 30.6% | 4.2% | 7.9% | 12.0% | 5.1% | 3.4% |
| ETH | 27.5% | 37.5% | 0.8% | 8.3% | 13.0% | 4.9% | 2.3% |
| SOL | | 28.6% | -38.0% | 1.3% | 13.7% | 0.4% | 0.0% |

Funding income was much larger in 2020 and 2021 than recently, so a carry strategy tested mainly on
those years will look too good. For a long-only strategy, spot avoids this charge.

## 3. Free public data, no account or key

### 3.1 Sources that answered [M]

| Source | Content | First data |
|---|---|---|
| `data-api.binance.vision/api/v3/klines` | Spot candles, also for halted pairs | BTCUSDT and ETHUSDT: 2017-08-17 04:00 UTC |
| `data.binance.vision`, spot | Monthly and daily zip files with checksums; 1s to 1mo candles, trades | BTCUSDT from 2017-08, including 1s and 1h |
| `data.binance.vision`, `futures/um` | Perpetual candles, funding, mark, index and premium | BTCUSDT candles and funding from 2020-01 |
| `fapi.binance.com/fapi/v1/klines` | Perpetual candles | BTCUSDT from 2019-09-08 |
| `fapi.binance.com/fapi/v1/fundingRate` | Funding history | BTC 2019-09-10, ETH 2019-11-27, SOL 2020-09-13 |
| `api.exchange.coinbase.com/products/BTC-USD/candles` | Independent USD prices for cross-checks | Answered for July 2015 |
| Bitstamp, Kraken, Bybit, OKX, Hyperliquid | Public endpoints answer | Kraken's daily candles began 2025-01-05 when asked for all; Hyperliquid BTC funding began 2023-05-12 |

First daily candle on Binance spot, USDT pairs [M]: BNB 2017-11-06, LTC 2017-12-13, ADA 2018-04-17,
XRP 2018-05-04, TRX 2018-06-11, LINK 2019-01-16, DOGE 2019-07-05, SOL 2020-08-11, DOT 2020-08-18,
AVAX 2020-09-22. A basket of many coins therefore has little history before 2019.

**Best dataset [J]:** Binance spot 1h and 1d candles from data-api.binance.vision, which the project's
downloader already uses (1m only at present). Use the zip archive for large downloads and to list
halted coins. Archive format, files and checksums:
[Binance public data](https://github.com/binance/binance-public-data) [V].

### 3.2 Rate limits

- Spot: 6,000 weight per minute per IP address [M]. HTTP 429 means stop and wait for `Retry-After`.
  Continuing leads to HTTP 418, a ban of 2 minutes to 3 days
  ([rules](https://developers.binance.com/docs/binance-spot-api-docs/rest-api/limits) [V]).
- Futures: 2,400 weight per minute [M]. Funding history: at most 1,000 rows per call, and calls for
  more than 200 rows are limited to 100 per 5 minutes
  ([docs](https://developers.binance.com/docs/derivatives/usds-margined-futures/market-data/rest-api/Get-Funding-Rate-History) [V]).
- Nine years of 1h candles for one coin is about 82 calls.
- We found no published limit for the zip archive [U].

### 3.3 Delisted coins and survivorship bias

- The spot archive holds 794 USDT pairs; 541 USDT pairs trade today [M]. 263 archived pairs no longer
  trade: 50 leveraged tokens (names such as BTCUP, BTCDOWN, BULL, BEAR) and 213 others. The 213 include
  stablecoins, fiat currencies and renamed coins, so not all are failures.
- The candle API still serves halted pairs, for example MATICUSDT and BCCUSDT [M]. One archived pair,
  NBTUSDT, is not in `exchangeInfo`, so take the list from the archive, not from `exchangeInfo`.
- List the archive with
  `https://s3-ap-northeast-1.amazonaws.com/data.binance.vision?delimiter=/&prefix=data/spot/monthly/klines/`
  and follow `NextMarker`; each page has at most 1,000 entries [M].
- Size of the bias, 3,904 coins, 2014 to 2021: 0.93% a year for value-weighted portfolios but **62.19% a
  year for equal-weighted ones** ([Ammann, Burdorf, Liebi and Stöckl, 2022](https://alexandria.unisg.ch/handle/20.500.14171/108037),
  abstract [V]). Binance-listed coins are a narrower set, so the bias there may differ.
- Choosing "today's ten largest coins" and testing them on the past is also survivorship bias, even if
  every one of them traded at the time.

## 4. Data traps

All found in the real data [M] unless marked.

1. **The same symbol can become a different coin.** LUNAUSDT stops at 0.00005 on 2022-05-13 and starts
   again at 1.00 on 2022-05-31 as a new coin. Joined together, that is a false gain of 20,000 times.
   The old coin became LUNC ([Binance notice](https://www.binance.com/en/support/announcement/c52fa3c686be4b2b9d5df50de15847ec) [V]).
   Treat every gap in daily data as the end of a coin.
2. **Units change without a new symbol.** COCOS x1000 (2021-01-19 to 01-23), SUN 1/1000 (2021-06-14 to
   06-18), QUICK 1/1000 (2023-07-17 to 07-21), STRAX 1/10 (2024-03-20 to 03-28). Each has a gap of
   several days. Flag any gap, and any open more than 2 times or less than half the last close.
3. **Renames.** The old series ends and a new one starts, often at another scale: MATIC to POL (1:1,
   September 2024), FTM to S (1:1, January 2025), EOS to A (1:1, May 2025), RNDR to RENDER (1:1, July
   2024), MKR to SKY (about 1:24,000, September 2025), BTT to BTTC (January 2022; ratio not checked). Ratios are
   inferred from prices. An untreated rename looks like a delisting plus a new coin.
4. **False last prices.** VENUSDT ends with one candle at 0.0001 on 2018-10-19, after a last real close
   of 1.8319. BCCUSDT ends with an empty candle, five days after trading stopped. Ignore candles with zero volume.
5. **Coins that vanish and return.** FTTUSDT has no data from 2022-11-16 to 2023-09-21. A holder could
   not sell on this market in between. BTCUSDC has none from 2022-09-30 to 2023-03-11.
6. **Missing hours.** BTCUSDT and ETHUSDT 1h each lack the same 128 hours in 28 gaps. The longest is 33
   hours (2018-02-08 01:00 to 02-09 10:00). The last is 2023-03-24. Never compute returns by row
   number; use timestamps.
7. **Daily candles hide outages.** The 1d series has no missing day, although some days are partly
   empty. On 2018-02-08 only the first half hour traded.
8. **Frozen candles during an outage.** On 2023-03-24, minutes 12:20 to 12:39 exist with zero volume,
   then nothing until 14:00. Binance says trading was disabled at 11:27 and resumed at 14:00
   ([its account](https://www.binance.com/en/square/post/344026) [V]). A simulator that fills at those
   candles invents trades.
9. **Bad or thin prints.** ETHUSDT opened the hour of 2017-08-22 04:00 at 144.21, between 280 and 287.
   Coinbase's low that hour was 292. Only 150 ETH traded. Stop orders tested on 2017 highs and lows are not reliable.
10. **Odd close times.** 14 hourly candles close early around outages, so close time is not always open
    time plus one hour. Key on open time.
11. **Timestamp units.** Spot archive files use microseconds from 1 January 2025, and milliseconds
    before (documented [V] and confirmed in the December 2024 and January 2025 files). The API still
    returns milliseconds by default, and the futures files we opened are in milliseconds.
12. **CSV headers.** The 2025 futures candle file has a header row; the 2021 file and the spot files we opened do not.
13. **The last candle is not finished.** The API returns the current candle with a close time in the
    future. Keep a candle only if its close time is before the server time.
14. **`startTime=0` differs.** On the spot API it returns the first candle. On the futures funding API it
    returned the newest rows. Use a real start date there.
15. **Funding times are not exact.** They can be some milliseconds late (…000001, …000016). Round before joining.
16. **Day boundary.** Daily candles run 00:00 to 24:00 UTC and weekly candles start on Monday 00:00 UTC.
    A daily close can be traded only from 00:00 UTC. Funding is also paid at that moment.
17. **Quote currency.** USDT is not a dollar. USDCUSDT closed at 0.9592 on 2023-03-11. USTUSDT, sold as a
    stable coin, ended at 0.2458. Exclude stablecoins and leveraged tokens from a coin universe.
18. **Archive corrections.** Binance may replace old files (its notes mention 2022) [V]. Save the
    checksum of every file used, so that a result can be reproduced.

## 5. Market regimes

From Binance daily closes, using reversals of at least 35% [M]. Causes are left out: we did not verify them.

| Period | BTC | What it tests |
|---|---|---|
| 2017-08 to 2017-12-16 | up to 19,103 | Bubble, thin data |
| 2017-12-16 to 2018-12-15 | down 83% to 3,212 | Long bear market |
| 2018-12-15 to 2019-06-26 | up to 13,094 | Fast recovery |
| 2019-06-26 to 2020-02 | down, then sideways to 10,344 | False starts |
| 2020-02-14 to 2020-03-12 | down 54% to 4,800; 39.5% in one day | Crash |
| 2020-03 to 2021-04-13 | up to 63,575 | Strong bull market |
| 2021-04-13 to 2021-07-20 | down 53% to 29,790 | Deep fall inside a bull market |
| 2021-07 to 2021-11-08 | up to 67,526 | Second peak |
| 2021-11-08 to 2022-11-21 | down 77% to 15,781 | Bear market, coin and exchange failures |
| 2022-11 to 2025-10-06 | up to 124,659 | Long, calmer rise |
| 2025-10-06 to 2026-12-26 | down to an intraday low of 40,833 on 2026-12-05 (68% below the intraday high); 49,335 at the time of checking | Current bear market |

- **ETH differed after 2022.** It fell 63% between December 2024 and April 2025 while BTC's rise was not
  broken by a 35% fall. A BTC-only test does not cover other coins.
- **10 October 2025:** BTC traded between 122,550 and 102,000 in one day, ETH between 4,394 and 3,435.
  Test that day explicitly. Binance paid about $283 million to users after some assets lost their peg
  there ([The Block](https://www.theblock.co/news/markets/2025-10-12-binance-pays-283-million-in-compensation-following-fridays-depegs-covering-user-losses-374295) [S]).

| BTC | 2017* | 2018 | 2019 | 2020 | 2021 | 2022 | 2023 | 2024 | 2025 | 2026* |
|---|---|---|---|---|---|---|---|---|---|---|
| Return | +220% | -73% | +94% | +302% | +60% | -64% | +156% | +121% | -6% | -44% |
| Volatility, yearly | 109% | 84% | 68% | 81% | 81% | 64% | 44% | 53% | 42% | 50% |
| Median daily volume, $M | 10 | 242 | 268 | 615 | 2,931 | 2,664 | 1,306 | 1,922 | 1,811 | 1,231 |

*Part of a year. Volume in 2022 and 2023 includes the zero-fee period.

**Why old data is less relevant**

- Volume in 2017 was about 1% of today's. Prices then could not have been traded in size.
- Yearly volatility fell from 84% in 2018 to 42 to 53% in 2023 to 2026. Fixed thresholds do not carry over; scale by past volatility.
- Perpetual futures start in September 2019 in this data, so earlier funding signals do not exist.
- US spot Bitcoin funds were approved on 10 January 2024 ([SEC](https://www.sec.gov/news/statement/gensler-statement-spot-bitcoin-011023) [V]).
  That adds large flows on US trading days. The size of the effect was not studied here [U].

**Suggested split [J]:** choose rules on 2018 to 2022, check on 2023 to 2024, report 2025 to 2026 once. Then
run on new data. There are only about four full cycles, so any result for slow strategies rests
on few independent events. Report results per regime, not only in total.

## 6. Trading rules that affect simulation

Binance spot, from `exchangeInfo` on 26 December 2026 [M]; meaning of each filter: [docs](https://developers.binance.com/docs/binance-spot-api-docs/filters) [V].

| Pair | Price tick | Quantity step | Minimum order value |
|---|---|---|---|
| BTCUSDT | 0.01 | 0.00001 | 5 |
| ETHUSDT | 0.01 | 0.0001 | 5 |
| SOLUSDT | 0.01 | 0.001 | 5 |
| BNBUSDT | 0.1 | 0.001 | 5 |
| XRPUSDT, ADAUSDT | 0.0001 | 0.1 | 5 |
| DOGEUSDT | 0.00001 | 1 | 1 |

- Of 541 trading USDT pairs, 512 need 5 USDT and 29 need 1. The minimum also applies to market orders.
- Round quantity down to the step. Skip rebalancing trades below the minimum, and do not count them as done.
- A buy limit price must be between 0.5 and 1.2 times the 5-minute average price; a sell between 0.8
  and 2 times. In a crash a far limit order can be refused.
- At most 200 open orders per symbol. The largest market order in BTC is about 205 BTC; not relevant here.
- Fees on a spot buy are taken from the coin bought (already noted in README.md), so slightly less can be sold later.
- Rules change with time. Today's ticks and steps are only an approximation for old data; we found no
  official history of them [U].
- Futures minimum order: 50 USDT for BTCUSDT, 20 for ETHUSDT. BTC tick 0.1, step 0.001 [M].
- **Access differs by country.** In the EU, firms need MiCA authorisation after 1 July 2026 at the latest
  ([ESMA statement](https://www.esma.europa.eu/sites/default/files/2026-04/ESMA75-113276571-1679_Statement_on_the_end_of_transitional_periods_under_MiCA.pdf);
  we could not extract the PDF text, so the date rests on search results [S]). Press reports say Binance
  had no such licence and had withdrawn its Greek application [S]. US users have separate venues. Taxes were
  not studied. Check local rules before any real use.

## 7. Fair benchmarks for a long-only strategy

Buy and hold on daily closes, before costs [M]. Sharpe ratio: yearly, no risk-free rate deducted.

| Period | BTC growth | BTC worst fall | BTC Sharpe | ETH growth | ETH worst fall | ETH Sharpe |
|---|---|---|---|---|---|---|
| 2018 to 2019 | x0.52 | -81% | -0.04 | x0.18 | -94% | -0.42 |
| 2020 to 2021 | x6.42 | -54% | 1.60 | x28.46 | -62% | 2.16 |
| 2022 to 2023 | x0.91 | -67% | 0.19 | x0.62 | -74% | 0.01 |
| 2024 to 26 Dec 2026 | x1.18 | -65% | 0.36 | x0.70 | -72% | 0.16 |
| 2018 to 26 Dec 2026 | x3.64 | -81% | 0.55 | x2.17 | -94% | 0.53 |

Use all of these [J]:

1. **Cash at 0%.** Losing less than BTC in a bear market is not a profit.
2. **Buy and hold BTC**, and of the traded coin, with one entry and one exit cost, over the same dates.
3. **Exposure-matched BTC.** If the strategy is invested 45% of the time, compare with a constant 45% BTC
   and 55% cash. This is the most important one: it shows whether timing adds anything beyond holding less.
4. **Random timing.** The same number and length of trades at random dates, many times, with the same
   costs. The strategy should beat at least 95% of them.
5. **For a basket:** an equal-weight basket of the same point-in-time universe, on the same rebalancing days and costs.
6. **A simple known rule**, such as holding BTC only above its 200-day average, fixed in advance. A
   complex strategy should beat it.

Report net return, volatility, worst fall, Sharpe with its uncertainty, time invested, turnover, number of
trades and result per regime. Crypto trades every day, so annualise with 365, not 252. Do not start
the comparison at a low such as December 2018 or March 2020.

## 8. Not verified

- Coinbase fees on its own site (access refused), and OKX perpetual fees on its own page.
- Spread and slippage in crashes, at other hours and in earlier years. The pessimistic numbers are judgement.
- The exact end of Binance's zero-fee period, and its official notice.
- History of tick sizes, steps and minimum order values.
- Causes of the market moves, and the effect of US funds on prices.
- Whether every halted pair has complete data. We checked about 40 pairs, not all 794.
- Archive files were checked by listing and eight small samples, not downloaded in full.
