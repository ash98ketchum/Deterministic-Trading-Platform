# Quant research: which slow strategies could survive a 20 bps round trip?

Research date: 26 December 2026. Literature only: no strategy was backtested for this file.

## 1. Conclusion

**No candidate is convincing as a way to earn more than buy-and-hold.** The best-supported claim is
smaller: a slow long/cash trend rule on Bitcoin has reduced the largest losses, at a cost it can afford.

| Rank | Candidate | P(higher net return than buy-and-hold) | P(higher net Sharpe) | P(smaller maximum drawdown) |
|---|---|---|---|---|
| 1 | Multi-horizon trend, long or cash, BTC and ETH | 35% | 50% | 85% |
| 2 | Volatility targeting alone, exposure capped at 100% | 25% | 50% | 85% |
| 3 | Cross-sectional momentum, liquid coins, long-only | 30% | 35% | 35% |

These are my judgements, not computed values. They refer to an unseen period of about three years,
after 10 bps per side, against holding the same coins (for rank 3, an equal-weight basket of the same
eligible coins). The probability that any of them beats buy-and-hold *by a statistically clear margin*
in three years is below 10%, because the test has little power (section 5.6).

Why return and Sharpe differ: a spot account cannot hold more than 100%. A rule that is often in
cash gives up part of the market's average gain. It can only win on return if it avoids enough loss.

### How claims are marked

- **[V]** verified: I read the statement or table in the source's own text (paper, or the author's page).
- **[A]** read only in the abstract or a publisher/index page, not in the full paper.
- **[P]** read through an automated page extraction of the source; numbers not compared with the page by eye.
- **[2]** second-hand: a different site or a search result describes the source.
- **[J]** my own inference, arithmetic or judgement.

## 2. Candidates

### 2.1 Time-series trend, long or cash (rank 1)

**Exact rule in the most relevant paper.** Zarattini, Pagani and Barbon (2025),
[author page](https://abarbon.com/papers/catching-crypto-trends),
[rule as summarised by CXO Advisory](https://www.cxoadvisory.com/technical-trading/crypto-asset-trend-following-strategies/) **[2]**:

- Nine models, with lookbacks N = 5, 10, 20, 30, 60, 90, 150, 250 and 360 days, averaged equally.
- Enter when the daily close is above the highest close of the lookback.
- Exit on a trailing stop: the higher of yesterday's stop and the midpoint of the highest and lowest
  close of the lookback.
- Size each position for 25% annual volatility from a 90-day standard deviation, leverage up to 200%.

The leverage is not available on spot. A 100% cap changes the strategy, so the published results do
not carry over **[J]**.

**Why it might exist.** Slow learning about an asset without clear fundamentals
([Detzel et al. 2021](https://ideas.repec.org/a/bla/finmgt/v50y2021i1p107-137.html) **[A]**), herding, forced
selling. It may also be only a time-varying risk exposure, with no prediction in it.

**Holding time and turnover.** Days to months. Turnover of the nine-model version: not found.

**Evidence for**

| Source | Sample | Costs | Result | Mark |
|---|---|---|---|---|
| Zarattini et al. 2025 | All coins since 2015, "survivorship bias-free", top 20 by liquidity | Net of fees (0.10% to 0.50% tested **[2]**) | Sharpe above 1.5, alpha 10.8% a year against BTC | [P]; full paper not readable (403) |
| [CoinPaprika 200-day rule](https://coinpaprika.com/education/bitcoin-200-day-moving-average-backtest) | BTC, July 2014 to 22 Oct 2026 | 0.1% per switch | $1 became about $217, against $131 for holding. Largest fall 65%, against 83% | [P]; not peer reviewed |
| Detzel et al. 2021 | BTC | not seen | Price/moving-average ratios predict daily returns in and out of sample; higher Sharpe than holding | [A] |
| [Quantpedia update](https://quantpedia.com/revisiting-trend-following-and-mean-reversion-strategies-in-bitcoin/) | New data Feb 2022 to Aug 2024 | none mentioned | Buying at a new high still worked; the best lookback moved from 10 to 20 days | [P]; tables are images |
| [Han, Kang and Ryu](https://acfr.aut.ac.nz/__data/assets/pdf_file/0009/918729/Time_Series_and_Cross_Sectional_Momentum_in_the_Cryptocurrency_Market_with_IA.pdf) | not seen | yes | Time-series momentum strong, cross-sectional weak; many portfolios fail once costs and daily price moves count | [2]; the PDF refused access (403) |

The CoinPaprika numbers equal about 55.1% a year against 48.8% **[J]**. That gap is 4.2% a year over only
three market cycles, and the test uses daily *average* prices, which its author warns can create false momentum **[P]**.

**Evidence against**

- In the same CoinPaprika test the rule did **worse than holding in every full year of 2019 to 2021 and
  2023 to 2025** **[P]**. Its gain came from 2014, 2015, 2018 and 2022. The advantage is avoiding bear markets.
- [Wei et al. 2023](https://eprints.gla.ac.uk/302711/1/302711.pdf): 7,846 technical rules, 12 coins,
  2015 to 2022, multiple-testing controls. Of the 15 best technical rules, only one kept genuine
  forecasting ability out of sample: price against its 1-week average. The authors conclude that
  traditional momentum rules are not robust. Costs were only 0.044% **[V]**.
- [Walk-forward EMA crossover, 2026](https://arxiv.org/html/2602.10785v1): BTC, unseen period Nov 2019 to Aug
  2021, 0.1% per trade. Sharpe 0.83 and 1.11 for the two selected versions, against 1.13 for holding **[P]**.
  It is intraday and long/short, so only partly comparable.
- An Annals of Operations Research study found no out-of-sample predictability for Bitcoin, though some for
  other coins ([source](https://link.springer.com/article/10.1007/s10479-019-03357-1)) **[2]**; the site was down.
- Outside crypto: [Huang et al. 2020](https://ideas.repec.org/a/eee/jfinec/v135y2020i3p774-794.html) find the
  evidence for time-series momentum weak once bootstrap critical values are used **[A]**.
  [Kim, Tse and Wald 2016](https://econpapers.repec.org/RePEc:eee:finmar:v:30:y:2016:i:c:p:103-124) find that without
  volatility scaling it performs like buy-and-hold **[A]**.

**How it fails.** Sideways markets (repeated small losses), sharp V-shaped recoveries, gaps through the stop,
long bull markets in which it lags. It also depends on a few events: about four bear markets.

**Data.** Daily or hourly bars, from data.binance.vision. BTCUSDT starts in August 2017 (checked).
**Long-only spot:** yes.

### 2.2 Volatility targeting alone (rank 2, and a necessary control)

**Rule.** Weight = min(1, target volatility / estimated volatility), using only past data, changed only when
the difference exceeds a band. Published targets: 30% ([Man Group](https://www.man.com/insights/crypto-too-hot-to-handle) **[P]**).

**Why it might exist.** Volatility is persistent, and the average return does not rise in proportion to it.
In equities, falling prices raise volatility, so scaling acts partly as trend following.

**Holding time and turnover.** Always partly invested. In Harvey et al., five round trips of the mean
exposure a year for the fastest estimate, fewer for the others **[V]**.

**Evidence for**

- Man Group, BTC, Sept 2012 to Dec 2024: about +0.40 Sharpe ("40 Sharpe points"). No costs given, and written by
  a firm that sells such products **[P]**.
- [Harvey et al. 2018](https://people.duke.edu/~charvey/Research/Published_Papers/P135_The_impact_of.pdf), US equities 1927 to 2017:
  Sharpe rises from 0.40 to between 0.48 and 0.51, the same net of costs to two decimals. The assumed cost
  is 1 bp, a tenth of ours. For bonds, currencies and commodities the effect is negligible **[V]**.

**Evidence against**

- [Cederburg et al. 2020](https://www.lehigh.edu/~xuy219/research/COWY.pdf), 103 equity strategies: no systematic
  improvement in direct comparison. Combining managed and original versions in real time gave lower investor utility
  in 72 of 103 cases. For the market, Sharpe 0.42 against 0.46 **[V]**.
- Those studies allow leverage in calm periods. With a 100% cap, most of the change is simply lower exposure **[J]**.
- In Bitcoin, volatility has at times risen more after gains than after losses, the opposite of equities
  ([Takaishi](https://arxiv.org/pdf/2102.07425)) **[2]**. Scaling would then cut exposure during rallies.

**How it fails.** Volatility rises in rallies as well as crashes; slow estimates cut after the loss.
**Data.** Bars only. **Long-only spot:** yes.

**Why test it.** Without it, a trend rule with volatility sizing may take credit for sizing alone (Kim et al.).

### 2.3 Cross-sectional momentum, liquid coins, long-only (rank 3)

**Rule (one published version).** Every 14 days, rank coins by 14-day return. Among the most liquid 30%, hold the top
30% by return at equal weight ([Begusic and Kostanjcar 2019](https://arxiv.org/pdf/1904.00890) **[V]**).

**Why it might exist.** Investor herding and attention.
**Holding time and turnover.** Two weeks. A weekly multi-indicator version (CTREND, largest 100 coins) replaces about 67% of its winners portfolio each week **[V]**.

**Evidence for**

- Begusic and Kostanjcar: liquid winners had an information ratio against the market of 1.59 before costs and 1.43 at
  50 bps. Period: about 2014 to 2018 **[V]**.
- [Liu, Tsyvinski and Wu](https://cowles.yale.edu/sites/default/files/2022-10/LiuTsyvinskiWu2019%20COMMON%20RISK%20FACTORS.pdf),
  2014 to 2018: long-short momentum earned 4.2% a week among larger coins, and 0.6% (not significant) among smaller ones **[V]**.
- [Fieberg et al. (CTREND)](https://www.cambridge.org/core/services/aop-cambridge-core/content/view/S0022109024000747), April 2015 to May 2022:
  the long side among the 100 largest coins earned 3.38% a week after 30 bps **[V]**. This is an absolute return, not an excess
  over the coin market. The rule combines many indicators with a fitted model.

**Evidence against (heavy)**

- [Pang and Wang 2026](https://arxiv.org/pdf/2611.01951) audited the CTREND code. After full correction the long-short Sharpe
  falls from 2.08 to 0.01, and the lowest-cost net return to -0.87% a week. Removing one abnormal coin, chosen afterwards,
  brings Sharpe back to 1.21 and lowest-cost net return to 1.77% a week. The result depends on data handling **[V]**.
- [Survivorship study](https://alexandria.unisg.ch/handle/20.500.14171/108037), 3,904 coins, 2014 to 2021: ignoring dead coins adds 0.93% a year
  to value-weighted and **62.19% a year to equal-weighted** portfolios. No positive link between return and one-week momentum **[A]**.
- In Liu et al., when the short side is Bitcoin instead of the losing coins, the one-, two- and four-week momentum
  returns are no longer significant **[V]**. So much of the profit came from shorting losers, which we cannot do.
- [A 2025 study of large coins](https://link.springer.com/article/10.1007/s11408-025-00474-9) reports severe momentum crashes **[2]**.

**How it fails.** Crashes, delistings, one coin dominating the result, higher spreads than BTC.

**Data.** Bars for every coin ever listed. **Delisted pairs are available** on data.binance.vision: I checked that files
exist for BCCUSDT, LUNAUSDT, FTTUSDT and WAVESUSDT. Two traps **[J]**: tickers can be reused after a collapse (LUNA),
and Binance's own list is still a selection. **Long-only spot:** yes, but the evidence is mostly long-short.

## 3. Rejected

| Strategy | Reason |
|---|---|
| **Carry (spot long, perpetual short)** | Historically the strongest numbers, but it needs a short futures position, so it cannot run here. [Borri et al.](https://arxiv.org/pdf/2510.14435): Sharpe 6.45 for 2020 to 2025, 4.06 from 2024, **negative in 2025** **[V]**. [He et al.](https://arxiv.org/pdf/2212.06888): BTC Sharpe 3.27 after fees and spread, but data end in March 2024 and spot fees are maker fees of 6.75 bps **[V]**. Exchange failure and liquidation are not in the Sharpe. Funding as a *signal* for spot is a new idea without evidence found here. |
| **Pairs and cointegration** | Needs a short leg. [An independent 2023 to 2026 test](https://bryanvine.github.io/alpha-research/paper3.html), 30 coins, daily: Sharpe -0.87 before costs, out of sample **[P]**, not refereed. [Fil and Kristoufek 2020](https://ieeexplore.ieee.org/document/9200323): daily distance method -0.07% a month **[2]**. |
| **Hour-of-day effect (buy 21:00, sell 23:00 UTC)** | Quantpedia reports 40.6% a year for 2015 to June 2023, with [no costs mentioned](https://quantpedia.com/the-seasonality-of-bitcoin/) **[P]**. One round trip a day at 20 bps costs about 52% of capital a year **[J]**, more than the reported gain. |
| **Day/night session rules** | [2026 study](https://www.mdpi.com/1911-8074/19/9/692), BTC and ETH, 2016 to 2025: over 300 combinations, the test for superior ability gives p = 0.90 to 1.00 (BTC) and 0.66 to 0.77 (ETH) **[P]**. The BTC edge is almost gone at 2 bps per trade. |
| **AdaptiveTrend, "Sharpe 2.41"** | [Preprint](https://arxiv.org/pdf/2602.11708): long/short futures, 4 bps fees, retuned monthly **[V]**. I do not trust it. It lists Bitcoin buy-and-hold at 12.6% a year for 2022 to 2024. Binance daily prices (46,217 to 93,576) give 26.5% **[J]**. |
| **2026 EMA comparison (Gbadebo)** | [Paper](https://www.journals.vu.lt/BATP/lt/article/download/44540/42590/138419): 31.96% a year, but gross, long/short, and eight coins that all survived **[V]**. |

## 4. What to test

Recommendation for the team: test rank 1, with rank 2 as the control. Do rank 3 only if delisted coins are included.

1. **Fix one rule in writing before any run.** Use the nine published lookbacks and the 25% / 90-day sizing unchanged.
   Do not search for better ones. Cap total exposure at 100%. Choose the no-trade band in advance.
2. **Timing.** Decide on the completed daily close (00:00 UTC), trade at a later price. Never use that same close as the fill.
3. **Benchmarks, all with the same costs:** buy-and-hold; volatility targeting alone; and **a constant mix with the same average
   exposure as the strategy**. The last one is essential: any rule that is 50% in cash has a smaller drawdown.
4. **Costs.** 10 bps per side plus slippage; repeat at 20 and 30 bps. Yearly cost = traded value / capital x cost per side.
   Example: 20 full round trips a year cost 4%.
5. **Periods.** The paper's data end in mid-March 2025 **[2]**. Data from April 2025 onward are after its sample, so that is the
   natural final test. It is only about 20 months, and not truly blind: people and language models already know how
   Bitcoin moved, and section 2.1 reports that a similar rule lagged in 2025. **Only forward paper trading is really unseen.**
6. **Report whatever happens**, including the number of variants tried by every agent.

Success should be stated as "smaller drawdown and no worse Sharpe than the constant mix", not "beats Bitcoin".

## 5. Avoiding false discoveries

### 5.1 Walk-forward testing
Fit on past data only, test on the next block, move forward, join the test blocks. Leave a gap at least as long as
the longest holding period used in the labels. It does not protect you if you repeat it until it looks good.

### 5.2 Deflated Sharpe ratio
Bailey and Lopez de Prado (2014), [original](https://papers.ssrn.com/abstract=2460551) (not readable, 403).
Formula checked against [this restatement](https://arxiv.org/pdf/2608.27734):

    PSR(SR*) = Phi( (SR - SR*) * sqrt(T - 1) / sqrt(1 - g3*SR + (g4 - 1)/4 * SR^2) )
    SR0      = sqrt(V) * [ (1 - g) * Phi^-1(1 - 1/N) + g * Phi^-1(1 - 1/(N*e)) ]
    DSR      = PSR(SR0)

- SR: Sharpe **per observation** (not annualised). T: number of observations. g3: skewness. g4: ordinary kurtosis (normal = 3).
- V: variance of the Sharpe ratios of all trials, in the same units. N: number of independent trials. g = 0.5772.
- The expected-maximum formula is verified in the authors' [False Strategy Theorem paper](https://escholarship.org/content/qt95t7k79q/qt95t7k79q.pdf) **[V]**.
- Expected best result with **no skill**, in units of sqrt(V) **[J]**: N=5: 1.19; N=10: 1.57; N=24: 1.98; N=50: 2.28; N=100: 2.53.
- Pass mark: DSR above 0.95. To compare with buy-and-hold, apply it to the return *difference*.
- It assumes independent observations. Use it with a bootstrap, not alone.

### 5.3 Multiple-testing corrections
- **Holm.** Sort p-values, p(1) <= ... <= p(m). Reject p(k) while p(k) <= a / (m - k + 1); stop at the first failure. (Standard result, no source opened.)
- **[White's Reality Check (2000)](https://users.ssc.wisc.edu/~bhansen/718/White2000.pdf)** **[V]**. f_k is the mean gain of rule k over the benchmark:
  V = max_k sqrt(n) * f_k, compared with bootstrap values V* = max_k sqrt(n) * (f*_k - f_k). The p-value is the share of V* above V.
- **Hansen's SPA (2005)** divides by each rule's standard error and limits the effect of very poor rules. **[2]**, original not read.
- **Harvey, Liu and Zhu (2016)**: a new factor should reach t > 3.0, not 2.0 ([abstract](https://ideas.repec.org/a/oup/rfinst/v29y2016i1p5-68..html)) **[A]**.

### 5.4 Block bootstrap
Stationary bootstrap of Politis and Romano, as given in White (2000) **[V]**: start at a random day. For each next day, with
probability q jump to a new random day, otherwise take the following day. Mean block length = 1/q.

- Resample strategy and benchmark **on the same days**, then compute the difference in Sharpe or log return.
- Try mean blocks of 10, 20 and 60 days; report the widest interval. (My suggestion, because trend positions last for weeks.)
- For Sharpe differences, Ledoit and Wolf (2008) recommend a studentised version **[2]**; the site did not respond.

### 5.5 Probability of backtest overfitting
[Bailey, Borwein, Lopez de Prado and Zhu](https://escholarship.org/content/qt4w1110bb/qt4w1110bb.pdf) **[V]**:

1. Put the returns of all N variants in a table. Cut time into S equal blocks (S even).
2. For each choice of S/2 blocks, pick the best variant there. Find its rank r (N = best) on the other blocks.
3. w = r / (N + 1), and L = ln(w / (1 - w)).
4. PBO = share of choices with L <= 0: how often the chosen variant is no better than the median out of sample.

S = 16 gives 12,870 choices (the preprint prints 12,780, a typing error). This is useful only when several variants are compared.

### 5.6 Power: the main limit
For two strategies with return correlation r, the standard error of the difference in annual Sharpe is about
sqrt((2 - 2r) / years), for small Sharpe ratios and independent normal returns **[J]**.

- With r = 0.7: 0.25 for all data since August 2017, and 0.59 for the 20 months since April 2025.
- A true advantage of 0.3 needs about **27 years** to reach t = 2.

So a "pass" on one split is weak evidence and a "fail" is weak evidence too. Nobody should claim proof either way.

## 6. Not verified

- Full text of Zarattini et al., the main source for rank 1. Its rule is second-hand, and its cost handling and turnover are unknown to me.
- Full text of Han et al., Detzel et al., Hudson and Urquhart, the Springer 2025 momentum study, Hansen (2005), and the original DSR paper.
- Whether Binance's archive holds *every* delisted pair. I checked four.
- Current fees and spreads for a small account; I used the project's 20 bps.
- Whether the results above survive on this project's own data.

This is research about a simulator, not investment advice.
