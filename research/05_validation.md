# Validation

Agent 5, validator. I report problems; I do not fix them.

## Round 1: specification

26 December 2026. Reviewed: `03_specification.md` version 1, the two reports, `RESEARCH.md` and the existing code it
describes. The new `trend` files were not looked at.

**Verdict: NOT APPROVED.** 1 BLOCKER, 8 MAJOR, 8 MINOR.

All simulations below use artificial prices: two coins, correlation 0.8, volatility 45% and 65% that changes over time, 1,500 to
2,000 samples per case. They show what *can* happen. They are not forecasts for BTC or ETH.

### BLOCKER

**1. The main opponent M often does not have "the same average exposure", and can hold nothing at all.** (Sections 0, 2.4, 5, 7.6)

- Text: "a constant mix with the same average exposure (M)"; "M uses the same decision, band and fill rules"; the band trades only if `|w - cur| > 20000`.
- M starts with no coins. If S's average weight in a coin is 20,000 ppm (2%) or less, then `|w - 0| > 20000` is never true and M **never buys that coin**.
- My calculation, both coins falling 1% a day, constant weight per coin:

| M's weight | Fills in 99 days | Exposure M really had |
|---|---|---|
| 20,000 | 0 | 0 |
| 20,001 | 2 | 12,763 |
| 30,000 | 2 | 19,267 |
| 60,000 | 6 | 49,833 |

- This matters most in a falling market, which section 6.1 says the historical period was. Whole runs of S and M, 570 days, no real trend skill, yearly drift equal to minus one times volatility:

| Volatility | Samples where at least one coin has an average of 2% or less | Median exposure of M compared with S |
|---|---|---|
| 45% / 65% | 15% | 17% lower |
| 72% / 104% | 69% | 52% lower |

- **Consequence.** A smaller M has a smaller largest fall, so `MDD(S) >= MDD(M)` becomes true too easily. If M holds nothing, MDD(M) = 0 and the verdict is always FAIL, and D is just Sharpe(S).
  Giving M no band changed the fail result or the drawdown condition in 4% to 21% of samples in the falling cases. The sentence "a constant mix with the same average exposure" would then be false in the published claim.
- **A fix must achieve:** M's *realised* average exposure per coin matches S's within a small stated tolerance in every case, also for tiny weights; both numbers are printed; a run outside the tolerance cannot get a verdict.
  The expected numbers in 10.6 must be renewed if M changes.

### MAJOR

**2. The source paper is readable, and the specification differs from it in ways it does not say.** (Sections 2.1, 2.4, 12.2)

- Text: "Its full text was not readable"; band: "I found no usable published value."
- The authors' site offers the [full PDF](https://concretumgroup.com/wp-content/uploads/2026/02/Catching-Crypto-Trends.pdf). I read sections 4 and 5. It confirms that the window includes today, and entry when the close equals the highest close. But:
  - **Stop, timing:** the stop used on day t is built from the channel up to day t-1. The specification first updates it with today's channel, then tests today's close.
  - **Stop, equality:** the formula exits when the close is *at or below* the stop. The specification keeps the position at equality. (The paper's own sentence says "below", so the paper is not consistent.)
  - **Band:** the paper uses 20%, only for changes caused by volatility. A new entry or exit trades at once. The specification's band can suppress an entry or exit: it says itself that above 69.4% volatility "a single vote may not trade".
- Random prices at 50% volatility: with the specification's stop the 5-day model is in a different state on 2.5% of days and exits 6% more often; the 10-day model differs on 1.2%; from 60 days up, 0.15% or less.
- **Consequence.** Different trades. A label "[E]" is given to a rule that is not the published one. Correcting this *after* a result has been seen would be a new strategy.
- **A fix must achieve:** the paper is read; each rule either follows it or is listed as a deliberate deviation with a reason, *before* the freeze. The two false statements are removed.

**3. The stated expected outcome is wrong. FAIL is the most likely result, not "inconclusive".** (Sections 0, 7.4, 7.5)

- Text: "Most likely 'inconclusive'."
- Verdict rules applied to complete simulated runs (artificial trend strength):

| Case | Mean D | FAIL | PASS | Inconclusive |
|---|---|---|---|---|
| 730 days, no skill, no drift | -0.22 | 92% | 0.5% | 7% |
| 730 days, no skill, rising market | -0.19 | 86% | 1.4% | 13% |
| 730 days, weak trends | 0.11 | 71% | 5% | 24% |
| 730 days, clear trends | 0.47 | 53% | 12% | 36% |
| 570 days, falling market, weak trends | 0.32 | 88% | 1.1% | 11% |

- Section 7.5 gives only the chance of D <= 0 (29% to 31%) and says a rule "can fail more often". It does not say how much more. Section 12.7 contradicts section 0.
- **Consequence.** The expectation written in advance is misleading, and a rule with real skill will usually be reported as "did not meet our conditions".
- **A fix must achieve:** section 0 agrees with the rules, and the chance of each of the three verdicts, with all conditions applied, is stated for no skill and for realistic skill. If FAIL is not meant to be the usual result for a useful rule, the conditions need to change before the freeze.

**4. The one-time historical run can be made with changed code.** (Sections 6.4, 9.1)

- Text: `trend historical` "Refuses if that file, or an entry for this freeze in the run log, exists"; the log only *notes* `"modified files: yes/no"`. `trend dev` has no condition.
- Scenario: change a lookback, do not commit, run `trend historical`. The text allows it, and the result file carries the name of a freeze whose code did not produce it. Nothing says that a commit without a freeze tag must be refused.
- **A fix must achieve:** all commands that score real data refuse unless the working files are clean and the commit is exactly the tagged freeze. Section 9.5 tests this.

**5. "Bug fix" gives more historical looks, without a price and without saying which verdict counts.** (Sections 6.4, 7.3)

- Text: "fix it, freeze again, rerun everything, and publish the old and new results side by side." The refusal is per freeze, and only additional *rules* raise the 4.
- Scenario: freeze-1 gives FAIL. That motivates a search for bugs; a real but small one is found. freeze-2 gives PASS at p = 0.012. After a PASS nobody would have searched. Both are published, but the text does not say which is *the* verdict, and the limit stays 0.0125.
- **A fix must achieve:** one rule, fixed now, for which historical verdict stands after a rerun and how the p limit or the wording changes. A rerun must be visible in the claim itself.

**6. The kill file belongs to another program that uses it differently.** (Section 9.3)

- Text: "if `data/KILL` exists when `trend paper` runs ... all targets are 0, for good ... counts as FAIL".
- The same file is the switch of the existing recorder (`recorder.cpp` line 237, default folder `data`). There it is temporary: the message says "Delete it to allow trading again", and README.md tells the user to `touch data/KILL`.
- Scenario: in month 14 the user stops an unrelated order-book run with it. The daily `trend paper` then ends the forward test for good, as FAIL. The next attempt has a limit of 0.005 instead of 0.04.
- **A fix must achieve:** no action meant for another program can end the forward test.

**7. A kill cannot be reproduced after a restart, and it acts in the past.** (Sections 9.3, 9.4)

- Text: "store the server time"; "From the first decision that is not yet in the journal, all targets are 0"; "recomputes everything".
- Scenario: the journal ends with day 10. The computer sleeps. On day 17 the user creates the file and runs. Decisions 11 to 17 become 0. The stored time says day 17. The next run recomputes from F0: with only the stored time, days 11 to 16 trade normally, so the journal no longer begins with the old one, and step 6 stops with an error for ever.
- Also, the user knows the prices of days 11 to 17 when these decisions are set to zero. The verdict is FAIL anyway, but the published "result up to the stop" can avoid a loss that had already happened.
- **A fix must achieve:** the first affected decision is stored and is enough to rebuild identical trades after a crash at any step; a kill never changes a decision whose time had already passed.

**8. The forward claims state 730 days when there may be far fewer.** (Sections 7.6, 9.3)

- Text: Forward FAIL = "**On 730 days of new data**, the trend rule did not meet our conditions". But "The attempt ends and counts as FAIL" as soon as it is killed, for example on day 100. The rule "p is computed only after day 730" also leaves open which conditions are then listed.
- There is no sentence for "aborted by data loss", and no place for the attempt number.
- **A fix must achieve:** true wording for each way an attempt can end: number of days, attempt number and reason.

**9. A losing forward test, or an unwanted freeze, can disappear.** (Sections 6.3, 7.3, 9.1, 9.4)

- Text: "only publication (a public push) proves it to outsiders", but no rule *requires* a push. "Every start is published" has no date. The program is only a daily command; nothing says what happens if nobody runs it again.
- `.gitignore` excludes `data/`. If the journal, kill events or run log are stored there, they never reach Git, although the text says "Commit the log". The specification gives no paths.
- Scenario: four local freezes with slightly different rules; after a year only the best one is pushed. Or: the test loses, nobody runs it again, and the status stays "No conclusion yet" for ever.
- **A fix must achieve:** the tag must be public before F0, otherwise the attempt is not valid as a forward test; fixed tracked paths and a publication schedule; a defined outcome for an abandoned attempt.

### MINOR

**10. The sealed-days rule forbids what it needs.** (6.2) "No return ... for those days may be calculated", yet the volatility at F0 needs the returns r(u) of those days. Fix: allow exactly the internal volatility and trend state, and forbid storing or printing them.

**11. The risk limit forbids benchmark B.** (5, 9.3) B has a weight of 1,000,000, but "at most 50% per coin. A violated limit stops the program", and controls must use the same functions. Fix: say to which portfolios the limit applies.

**12. Test 8 is impossible as written.** (9.5) "S and M with a constant-weight S give the same trades." M gets S's *realised* average, not its target. With targets 250,000 and 150,000 on the prices of 10.6, M gets 252,185 and 150,719, and the final values differ (11,101.83 and 11,110.91). Fix: a test that a correct program can pass.

**13. The rounding limit in test 6 can be broken by a correct program.** (9.5) "at most 4 units of 1e-8 per fill". Rounding the *price* up by nearly 1 unit costs up to 1 unit per coin held in the order: 25 units for 25 ETH. Fix: define slippage from the rounded price, or let the limit grow with quantity.

**14. "A week of sleep cannot change the trades" is not always true, and a phrase is ambiguous.** (9.4) An on-time run sees a missing 23:00 candle and uses the 22:00 close. If the exchange fills the gap later, a run that slept through it uses the 23:00 close. The same holds for corrected candles.
Also, "a candle that appears later for a day already decided is ... not used": the decision *for* day d is made at d 00:05, so read literally this rejects all normal candles of day d, including the fill. Fix: limit the promise, and define the phrase by the data day.

**15. A refrozen program has two values of F0.** (6.3, 6.4) F0 is defined by the freeze commit, so `freeze-2` always moves it. But 6.4 restarts the test only "if the bug changes a forward trade". Fix: say that otherwise the old F0 stays.

**16. The "Fragile" label can miss the claim it should qualify.** (8) It looks at D "in the whole period". If the historical test passes but D <= 0 over the whole period, or if the variants fail only in the historical test, no label appears. Fix: a rule for each period on which a claim is made.

**17. No command produces the forward report.** (9.1) M, the controls, D, p and the verdict after day 730 are required, but the table has only `paper` (one update) and `verify` (compares the journal). Fix: name the command and its refusal before day 730.

### Checked and found sound

- **Worked examples.** I wrote a separate program from the text. Every number I recalculated in 10.2 to 10.6 matches, including the bootstrap counts 1,506, 1,095 and 453. I checked 10.1 by hand. I did not recalculate the drawdown in 10.4 by program; by hand it is 0.02.
- **Dates.** 2,404 and 570 days; first 360-day value 2018-08-12; seal 2026-10-23 to 2026-12-22.
- **Power table.** All values reproduced: 0.62 and 0.55; 1.39 and 0.96; 4%, 8%, 11%, 20%; 31% and 29%; 45 years. The assumed correlation of 0.7 fits my simulations (0.65 to 0.74 in most cases, about 0.5 with high volatility and a falling market, where the error of D is larger, 0.9 instead of 0.62).
- **Bootstrap.** Resampling both series on the same days is valid for a Sharpe difference, and the p-value is centred correctly. False alarms in the case with mean D closest to zero (-0.04, 570 days): 1.2% at the 1.25% limit and 4.3% at 4%. Not studentised, but I found no practical error.
- **Limits for repeated attempts.** 0.04 + 0.005 + 0.0025 + ... never exceeds 0.05.
- **Verdict logic.** No gap and no contradiction: FAIL first, then PASS, then the rest. Every verdict is reachable. Equal drawdowns of zero give FAIL.
- **Look-ahead.** None in the signal, volatility, decision or fill. M's use of future exposure is declared. The normal day boundary and the shifted ones stay outside the sealed hours.
- **Costs.** 22, 40 and 60 bps are correct. Fees, rounding direction, minimum order, cash limit and the final sale are consistent, and the same for all portfolios.
- **Data claims.** I counted hourly candles up to 2026-10-22 23:00 only, without computing any performance: 28 gaps, 128 hours, longest 33 hours, 14 early closes, for both coins. No day is without data. 01:00 is missing on three days since 2017. The "2x" check does not stop on this history; the closest case is ETH on 2017-08-22 (0.515).
- **Existing code.** The statements about `Runner`, `Simulator`, `RiskGate`, `Bars` and `history` are true.
- **Sources.** The paper's end date (19 March 2025), lookbacks, 25%, 90 days, 200%, "Sharpe above 1.5" and alpha of 10.8% are confirmed. Wei et al.: 7,846 rules and 12 coins confirmed. The count of 19 variants is correct.

### Not checked

- Real spreads and slippage in crashes. No source was found by anyone.
- Whether Binance changes or adds old hourly candles later (issue 14 is a possible case, not an observed one).
- The other sources of the two reports, beyond those named above. The CoinPaprika page confirmed the 65% and 83% falls, but my reading did not show the $217 and $131 values.
- The false-alarm rate on real market data. That would need performance on real prices.
- The new code.

My test programs were in a temporary folder outside the project.

## Round 2: specification version 2

26 December 2026. Reviewed: `03_specification.md` version 2, against its text and not its resolution table. The trend code was ignored.
Artificial prices only, 2,000 samples per case.

**Verdict: NOT APPROVED.** Of the 17 issues, 15 are RESOLVED and 2 PARTLY. New: 0 BLOCKER, 3 MAJOR, 7 MINOR.
The strategy, the opponent, the statistics and the worked examples are sound. What remains is about the freeze file and how attempts end.

### Status of the 17 issues

| Issue | Status | Evidence |
|---|---|---|
| 1 Exposure of M | RESOLVED | Tolerance never exceeded in 14,000 of my runs; largest relative difference 1.7%. Weights of 100 to 60,000 ppm now give the right exposure |
| 2 Paper | RESOLVED | Compared again with sections 4 and 5 of the paper, see below |
| 3 Expected verdict | RESOLVED | Section 0 says FAIL. Table reproduced, see below |
| 4 Changed code | **PARTLY** | Code: closed. The analyst is right that HEAD may be later: only the guarded files decide the result. But the freeze file is not protected: issue 18 |
| 5 Bug fix gives looks | RESOLVED | The least favourable verdict counts, so a repeat cannot improve it |
| 6 Kill file | RESOLVED | Own path, with attempt number |
| 7 Kill in the past | RESOLVED | K-1 is today, stored first. I followed a crash after each write: the trades are the same |
| 8 "730 days" | RESOLVED | One sentence per ending |
| 9 Disappearing tests | **PARTLY** | Paths, publication and a deadline exist. The deadline cannot be applied (19) and a loss can drop out of later claims (20) |
| 10 to 13 | RESOLVED | Text checked. The new limit in test 6 holds: at most 1 unit per fill and 2 per day |
| 14 Pause, phrase | RESOLVED | Promise limited, phrase exact. A new edge case is issue 21 |
| 15 Two F0 | RESOLVED | The rule is clear. How to carry it out is part of issue 18 |
| 16 Fragile, 17 Report | RESOLVED | |

### New MAJOR issues

**18. The freeze file decides hashes, attempt number and F0, but nothing protects it, and one step needs it before its content can be known.** (6.3, 6.4, 9.1)

- Text: `research/freeze-N.txt` holds the candle hashes, `f0` and `attempt <k>`. "It is committed after the tag." It is not a guarded file. The programs require only that tag and file "agree"; the text does not say on which fields. The tag was made first, so it cannot contain them.
- Scenario A: after a historical result, delete the result file, change a candle file and its hash in `freeze-1.txt`, and run again. All checks pass. So "a crash or a deleted file gives no new look" is not true. An honest version: the exchange corrects old candles, and the user downloads again and updates the hash.
- Scenario B: changing `attempt 2` to `attempt 1` moves the p limit from 0.005 to 0.04.
- Scenario C, honest user: an error is found after F0. Whether the attempt continues (old k, old F0) or a new one starts (k+1, new F0) depends on recomputing the journal. That reads real prices, so it needs a finished `freeze-2.txt`, which must already contain k and F0. The text gives no order of steps.
- **A fix must achieve:** candle hashes that cannot change after the tag; k and F0 that the program checks against the tag and the earlier attempts; a stated procedure for scenario C.

**19. `trend report` cannot apply the calendar rules.** (7.6, 9.1)

- Text: "No final report by F0 + 760 days: FAIL". "'Still running' may only be used if the last update is at most 31 days old." But `trend report` works "from stored files only, no download", and the local clock "is never used".
- Scenario: day 730 is stored on time, `report` is first run on day F0+800. The stored files look the same as on day F0+731. The program writes PASS; the rule says FAIL. Two developers would decide this differently.
- **A fix must achieve:** a defined source for today's date, or a deadline that stored evidence can prove; and a test for both rules.

**20. "Replaced" removes a losing attempt from later claims.** (6.4, 7.3, 7.6)

- Text: if the corrected journal is not "identical ... in every byte", the attempt "ends as 'replaced'", with "no verdict". Later claims list earlier attempts "with status". Version 1 required "its result up to the stop".
- Scenario: on day 700 S has lost 20%, which would be a FAIL. Someone finds an error that changes one line, perhaps only its format. The attempt is replaced. Every later claim says "attempt 1: replaced", without the days or the loss. For the historical test the same situation is judged by the least favourable verdict.
- The lower p limit for attempt 2 is a price, but it does not make the loss visible. The same rule also punishes an honest user, who loses 700 days because of a harmless format change.
- **A fix must achieve:** every later claim shows days, net return of S and reason for each earlier attempt; and a change that alters no decision, fill or value does not end an attempt.

### New MINOR issues

**21. A valid candle can be lost at the change of the hour.** (9.4) Server time is read first (step 2), candles later (step 4). Example: server time 01:59:59.5, answer at 02:00:00.3. The 01:00 candle closes at 01:59:59.999, which is not before the stored server time, so it is not stored.
But `seen` is 02:00. At the next run the 01:00 candle is not stored and older than `seen`, so it is "too late" and never used. The fill moves to 02:00. Runs inside the recommended 00:05 to 00:55 are safe; a run after waking up, or one started exactly on the hour, is not. Fix: an answer may not mark a candle as passed that it did not have the chance to store.

**22. The disadvantage of M is slightly larger than stated and can flip a verdict.** (5) Measured below: 0.005 to 0.036, and 0.086 with strong trends. Text: 0.00 to 0.03 and 0.08. In single runs it reached 0.35. Fix: correct the range and say that a verdict close to a limit can depend on it. I do not ask for another M.

**23. "Published" cannot be filled in before the push that it describes.** (6.3) `freeze-N.txt` must be public before F0 and must contain the date and address of its own publication. Fix: say whether a second push is needed, and by when.

**24. Two sentences about errors after the end disagree.** (6.4) "The first final status stays" and "the least favourable one counts." If PASS is followed by a corrected FAIL, both cannot be true.

**25. Missing cases before F0.** (6.4, 9.3) A kill before F0 gives FAIL with x = 0, but a new freeze before F0 keeps the "same attempt number". A change of rules before F0 has no stated attempt number.

**26. A false price has no exit.** (4) A jump of more than 2x can only be *accepted*. If it is a false print, the user must trade on it or stop, which ends as "abandoned", FAIL. `price_exceptions.txt` is also not guarded, and its format is not given. It never happened in the BTC and ETH data so far (closest 0.515).

**27. Guarding the whole `Makefile` blocks unrelated work.** (6.3) Adding any new program to it during two years stops `trend paper` until a new freeze is made and steps 4 to 6 are repeated. Shared headers have the same effect. Fix: a way to work on the rest of the project, for example a separate copy, is stated.

### The new M, measured

M as specified, compared with the same weights traded with a 20% band:

| Days | Market, trends | M's Sharpe lower by (mean) | Verdict differs | PASS only with daily M | PASS with daily M |
|---|---|---|---|---|---|
| 730 | no drift, none | 0.005 | 1.0% | 0.2% | 1.1% |
| 730 | rising, clear | 0.030 | 2.0% | 0.5% | 4.8% |
| 730 | no drift, strong | 0.086 | 4.8% | 2.5% | 19.9% |
| 730 | rising, strong | 0.085 | 4.1% | 1.8% | 18.9% |
| 570 | falling, none | 0.016 | 0.8% | 0.1% | 0.5% |
| 570 | falling, clear | 0.036 | 1.2% | 0.4% | 1.5% |
| 570 | falling, clear, high volatility | 0.035 | 1.5% | 0.5% | 2.1% |

So it can flip a verdict, usually in favour of S, in 1% to 2% of realistic cases. Compared with a daily mix *without any cost*, the difference is only about 0.015 and 0.05% to 0.7% of verdicts change.
The rest is not a cost but the nature of a true constant mix: it buys into falls and sells into rises. That is the opponent the question asks for. I accept it.

### Checked and found sound

- **Worked examples.** My own program for version 2 gives every number in 10.6 and 10.7, and 10.1, including the pessimistic rows, H, B and A200. In 10.3 I checked the band limits by hand. The unchanged 10.2, 10.4 and 10.5 matched in round 1.
- **Verdict table.** Seven cases run, six of them in the table. FAIL / INCONCLUSIVE / PASS in percent:

| Row | Mine | Specification |
|---|---|---|
| 730, no drift, none | 91 / 8 / 1.1 | 91 / 8 / 0.7 |
| 730, rising, clear | 72 / 24 / 4.8 | 72 / 24 / 4 |
| 730, no drift, strong | 45 / 35 / 20 | 46 / 34 / 20 |
| 730, rising, strong | 39 / 42 / 19 | 39 / 41 / 21 |
| 570, falling, none | 95 / 4 / 0.5 | 96 / 4 / 0.3 |
| 570, falling, clear | 88 / 11 / 1.5 | 90 / 9 / 1.1 |

  Small differences are within sampling error or close to it.
- **Paper.** Entry, channel with today's close, stop from the day before, sale at or below the stop, start value of the stop, and a band only for volatility changes: all follow the paper. It is true that the paper does not say what its 20% is relative to. The deviations are listed.
- **NOT VALID.** No way found to use it to avoid a FAIL: conditions without M are tested first, it needs a real failure of the tolerance, and it ranks below INCONCLUSIVE.
- **Least favourable verdict.** No way found to improve a verdict by repeating. The price is that a FAIL caused only by a program error stays for good. The text says so openly.
- **`seen.csv` and late candles.** Apart from issue 21, a crash after any single write, one halted coin, both halted, and a long pause gave the same trades or a defined ending when I followed the steps by hand.
- **Data loss, source closed.** Not running the program cannot trigger them.
- **F0.** The example is right (28 December 2026 gives 5 January 2027).

### Not checked

- Paper mode in operation: these rules were followed by hand, not run.
- The false-alarm rate was not measured again on its own for the new M. The PASS rates without skill (0.5% and 1.1%) show no problem.
- Whether a given server record is good proof of a publication time.
- The new code.

## Round 3: specification version 2.1

26 December 2026. Reviewed: only the edits listed in section 13.1, and issues 4, 9 and 18 to 27. Standard used: cheating must be visible in the
published record. A person who forges local Git history cannot be stopped, and the text only has to say so.

**Verdict: APPROVED.** 0 BLOCKER, 0 MAJOR, 4 MINOR. The four should be corrected before `freeze-1`, because this file is guarded afterwards.
This approves the specification, not the code.

### Status

| Issue | Status | Evidence in the text |
|---|---|---|
| 4 Changed code | RESOLVED | Candle files are in the tagged commit and guarded. HEAD may be later, as accepted in round 2 |
| 9 Disappearing tests | RESOLVED | Deadlines use server time; all program versions are listed with result; the limit is stated in 12.8 (one addition: issue 31) |
| 18 Freeze file | RESOLVED | Removed. Hashes, attempt number and circular step no longer exist. F0 comes only from `freeze-1` |
| 19 Calendar rules | RESOLVED | `report` reads the server time. Ordered table, tests on days 759/760 and 31/32. One special case: issue 28 |
| 20 "Replaced" | RESOLVED | Nothing is replaced. The least favourable verdict counts, and each version is listed with net return and reason |
| 21 Change of the hour | RESOLVED | I ran the storing rule for server times from 1.5 s before to 0.5 s after the hour: no candle was lost |
| 22 M's disadvantage | RESOLVED | Range and effect on verdicts stated |
| 23 "Published" | RESOLVED | Nothing has to be stored before the push |
| 24 Two sentences | RESOLVED | One rule |
| 25 Before F0 | RESOLVED | Kill refused; new freeze keeps F0; changed rules mean that the test never began |
| 26 False price | RESOLVED | Used as received, with a warning, and named in every claim |
| 27 `Makefile` | RESOLVED | Separate working copy |

### Cases followed step by step

| Case | Where it ends |
|---|---|
| Honest user, no errors | Day 730 complete at F0+730, 00:05. One report, verdict by 7.4. 30 days to write it |
| Harmless bug, day 300 | `freeze-2`, same F0 and candles, `paper` continues. After day 730 both programs report the same verdict. Nothing lost |
| Bug that changes trades, day 300 | Same path. Both verdicts are listed; the worse one counts. A losing version stays visible. Exception: issue 30 |
| Bug after a historical FAIL | FAIL stands. The new run is listed next to it. If the new freeze is made before F0, the old one does not count for the forward test |
| Program not run after day 200 | After 31 days "no update since". Running again before F0+760 catches up, with late decisions counted. From F0+760: "abandoned", FAIL |
| First report on day 800 | "Abandoned", FAIL, also with all 730 days stored. Exception: issue 31 |
| Kill on day 100 | FAIL after the close of that day, with days, reason, net return and largest fall. The past is unchanged |
| Data ends on day 400 | One or both coins without data for more than 168 hours, with proof that the source still answers: "data loss", no verdict, result of S shown. Source closed for good: issue 28 |
| Stored files deleted or edited | Historical result: the same bytes come back. Forward candles: the new journal differs from the old one, and the program stops. Deleting journal, candles and events together works locally, but shows in the pushed history |

I found no dead end without an exit, and no way to hide a loss from a reader of the published files.

### New MINOR issues

**28. If the source closes, `trend report` may not run at all.** (7.6, 9.4) "'Today' is the server time ... without it there is no report." The server time comes from `/api/v3/time` of the same source.
If the source is gone, so is its clock, and the ending "source closed" can never be written. An exit exists, but is not stated: correct the program to use another clock (6.4) and mark the old version "could not finish". Fix: say where "today" comes from in this case. The first two rows of the table do not need it.

**29. A known FAIL can still be worded "No conclusion yet".** (7.6) "As long as a counted freeze has no verdict file, there is no final claim. The only wording is then: ... No conclusion yet."
Example: `freeze-2` says FAIL and the user never runs the report of `freeze-1`. No missing verdict can improve a FAIL, but the prescribed sentence stays forever. It is not hidden, because the list of versions must show the FAIL. But the two sentences contradict each other. Fix: one FAIL is final at once, and missing verdicts have a deadline.

**30. An error in stored forward data cannot be corrected.** (6.4, 9.4) "The new program recomputes ... from the same stored candles", and "a stored candle is never changed". For historical candles there is an exception if they "were themselves the error"; for forward candles there is none.
Example: a download error stores wrong values on day 290. The corrected program must use them until day 730. Fix: state either a visible repair (old file kept, reason, both results listed) or that such an error stays and is named in the claim.

**31. The honest limit in 12.8 is incomplete, and a placeholder switches off the 760-day rule.** (6.4, 7.6, 12)
12.8 does not name editing or deleting stored forward files and results before they are pushed, for example `events.csv` with a kill. Also, the FAIL on day 760 needs that "no freeze has a verdict file", but a person may write `could not finish` into such a file.
With that placeholder, a first real report on day 800 can say PASS. The server time in the file shows it. Fix: name the first point in 12.8, and count only verdicts written by the program.

### Not checked

- The new code, and `git worktree` in practice. The cases were followed by hand; only the rule of issue 21 was run.
- Sections without changes since round 2.

## Round 4: code

27 December 2026. Reviewed: `src/trend.hpp`, `src/trend.cpp`, `src/klines.hpp`, `src/history.cpp`, `tests/trend_tests.cpp`, the `Makefile` and `README.md`
changes, and the 2.2 edits (section 13.3). Artificial prices only. No performance on real prices was calculated or printed. All experiments ran in a separate copy.

**Verdict: NOT APPROVED.** 0 BLOCKER, 2 MAJOR, 8 MINOR.
The trading rules, the account and the statistics are correct in every case I compared. Both MAJOR issues are rare. They are in the reports and in the ending of the forward test.

### MAJOR

**32. If S holds more than 50% of a coin on average, every report stops with an error, and a killed test never gets its FAIL.** (5, 7.6, 9.3; `simulate`, `evaluate`, `progress`)

- Cause: section 5 gives M the average weight that S *had*. S aims at up to 500,000 ppm, and the weight rises further when the price rises. Section 9.3 allows M at most 500,000 ppm. The program then stops with "target weight outside the limit".
- Input: calm, slowly rising prices (volatility below 25%, 9 votes), one update a day from F0. A kill on day 4, last day complete on day 6.
- Expected: a progress report every day (9.1, 9.4). After the kill, `trend report` writes FAIL (7.6, first row).
- Actual: from day 1 on, `trend paper` ends with exit code 1 and writes no new report. Candles, journal, decisions and the kill are stored correctly. `trend report` fails on day 6 and also on day 760: no FAIL, no "abandoned", no verdict file.
- How likely: it needs days at nearly full weight, so mainly the first days or weeks of the forward test in a calm rise. Over 570 or 730 days it is very unlikely. In my random tests 103 of 3,346 runs stopped this way.
- The specification contradicts itself here (5 against 9.3), so both texts need the correction.

**33. A crash between `seen.csv` and `events.csv` can change how the test ends.** (9.4, 9.5 test 7; `paper`, `find_loss`)

- Cause: the proof of a data loss is stored first, the event second. After a crash or a failed write in between, the next run first handles the kill file and adds new candles, and only then looks for the loss again.
- Input 1: ETH has no candles from day 3, 02:00. Update on day 11, stopped right after `seen.csv` is renamed. The user writes a kill file. Update on day 12.
  Expected, as without the crash: `data_loss,...`, NO VERDICT. Actual: `kill,...`, **FAIL**.
- Input 2: the same, without a kill, but the exchange adds the missing ETH hours before the next update. Expected: `data_loss`, 3 days with a value. Actual: no event, the test goes on, 12 days with a value.
- The comment in the code, "it uses the first run that proves it, so a crash in between changes nothing", is therefore not true.
- How likely: the time between the two writes is very short. A full disk at that moment has the same effect.

### MINOR

**34. The "full claim" in `historical-freeze-N.txt` can lack the "fragile" sentence.** (8) Section 8 says to add it to a claim about a period. Input: 8 artificial histories, random before 2025. In 5 of them `robustness` says "fragile: yes" and adds the sentence,
but the line `full claim:` in the historical file does not have it and does not say that the check is still open. A reader who quotes that line leaves out a required warning.

**35. A closed source can produce a false reason.** (7.6, 9.4) Input: last update on day 10, source closed on day 10, notice accepted, report the same day. Actual: "ended after 10 of 730 days because market data was missing for more than 7 days". Data was missing for one hour.
The specification prescribes this sentence, so the text there needs a wording for a closed source.

**36. A missing historical result of an earlier freeze is not treated as missing.** (6.4, 9.1) Input: run `historical` for `freeze-1`, delete its file, run it for `freeze-2`. The run log still shows the first run. Actual: "counting verdict: INCONCLUSIVE (freeze-2)", with "freeze-1, no result" in the list.
A FAIL could disappear this way, for example if the correction is made in another working copy than the results. In the forward test a missing verdict blocks the final claim; here it does not. Deleting on purpose is covered by 12.8; the program could still notice it from `run_log.csv`.

**37. Forward reports do not count days without data.** (1.3, 4) Input: no BTC candle on day 2. Expected: the day is "counted and printed as no data". Actual: the report prints only the counts of the historical files.

**38. A decision can be marked late although it was written on time.** (9.4 step 8) Input: update at 00:10, crash after the journal is renamed, next update at 01:10. Expected: on time, because the journal held the decision at 00:10. Actual: `late`. The error is on the cautious side, but it lowers the on-time share.

**39. The tests miss many errors.** (9.5) I made 63 single changes to the code; 27 were caught, 36 survived. Two or three of the survivors have practically no effect or cannot be tested. The present code is right in all these points (my own program or reading confirms it), but a later correction could break them unnoticed:

| Part | Changes that no test notices |
|---|---|
| Rule S | drawdown stop never switched on for S; `done` not set when no order is needed; `done` = -1 after a cancelled next-day fill; buys before sells; A200 with >= |
| Verdict | smallest or last p instead of the largest; pessimistic costs equal to base costs; tolerance of M with pessimistic costs ignored; positions 500 and 9,501 of the interval |
| Variants | wrong value for "30%" or "stress"; fill hour not moved with the day; "BTC only" ignored; votes divided by 9 with 7 models; "fragile" ignoring the whole period, or never set in the forward test |
| Forward | "too late" ignoring `seen`; answers that do not join, or are out of order, accepted; first proof of a data loss; a later line in `events.csv`; on-time limit of 90%; closing date in the future |
| Seal | sealed prices written to `differences.log`; historical file with sealed days accepted; forward file that overlaps the historical one |

**40. README.** (6.3, 9.3) The kill file must be in the working copy in which the test runs, and it works only at the next `trend paper`, whose day is the last one. The README says neither; in the normal folder the file has no effect and gives no message.
It also does not say that the program must be built in the new copy. The table at the top still says 420 automated checks.

**41. Version 2.2 does not say what counts if data loss and a missing verdict meet.** (6.4, 7.6) The order of verdicts has no "no verdict", and the only sentence allowed for a missing file begins "The 730 days are complete", which would be false.
Input: `freeze-2` after F0, data loss on day 3, no file for `freeze-1`. The program prints the data-loss sentence and names the missing version. That is sensible, but it is not what the text says. The other edits in 13.3 are consistent and are implemented, except where 13.3 says "Code: no".

### The changed test expectation

Legitimate for what it checks. After a crash between `seen.csv` and the data-loss event, one more download happens. The extra candles lie after the last day; journal, event and days are the same, and nothing reads them. Only the candle file is longer.
But the test repeats the crash with an exchange that never fills the hole and without a kill. These are exactly the two cases of issue 33.

### What I tested

| Test | Amount | Result |
|---|---|---|
| Own program in Python, written from sections 1 to 5, 7 and 8, against the C++ program: decisions, orders, fills, cash, daily values, final sale, average weights, slippage, metrics, all 7 portfolios, base rules and all 19 variants | 3,346 random runs: calm, wild, trends, crashes, gaps, zero volume, candles off the hour, very low prices, jumps, drawdown stops (316 in a special set), tiny weights | 3,233 equal. 103: issue 32. 10: the program stopped with "overflow" at extreme artificial prices, as it should. A last-digit difference in 5 runs came from my program (accounts above 90 million USDT) and vanished after its correction |
| Bootstrap with 10,000 repetitions, all three K, three opponents, and the verdict | 268 of these runs | counts, p, intervals and verdicts equal; all four verdicts occurred |
| Random forward tests with a crash at a random write, gaps, halts, kills, irregular times | 400 sequences, about 13,300 updates, 3,281 crashes | Restarted at once (about half of 240 sequences): no difference. Restarted at the next update: equal to a test in which a run without stored proof never happened |
| Damaged answers: cut, bytes removed or changed, candles removed, empty | 1,500 | 947 refused, and no file changed. The rest was valid JSON with other values, which nobody can detect |
| Disk limits, failed rename, two copies at once, server clock going back | 8 | Old files intact; second copy refused; next run correct |
| Real program in a temporary repository | full sequence | Refuses without tag, in a subfolder, in another folder, with a missing file or broken link. A link to the same content passes, which is harmless. A repeated historical run gives the same bytes, also with another language and time zone |
| `history` 1m, old against new program | 4,320 bars | same bytes. The 1h mode and the limits work |
| Project tests | 851 | all pass, 66 to 70 s; the mutant is caught |

### Checked and found sound

- No look-ahead found. Day boundaries, shifted days, order of fills, cash limit, `done`, band, stop, final sale, seal and F0 follow the text.
- The program includes no source outside the guarded list.
- No D, p, Sharpe or volatility is shown before the end of the forward test. Sealed prices do not appear in logs.
- The README section and the output texts claim nothing about profit. The sentences of 7.6 are used as written.
- The CI limit of 20 minutes should be enough.

### Not checked

- A build on Linux: read only. I found nothing that depends on macOS, and the calculations use only operations that are exact by standard.
- The data check against 1d candles was not repeated. Only the first and last time in the two candle files were read.
- A real forward run over days, and real power loss. Crashes were simulated by stopping the program.
- Issue 32 on real prices, because of the limits of this task.

## Round 5: code after the fixes for 32 to 41

27 December 2026. Reviewed: the changed code and tests, the README changes, and the 2.3 edits (section 13.4). Artificial prices only. No performance on real prices was calculated or printed. All experiments ran in a separate copy.

**Verdict: APPROVED.** 0 BLOCKER, 0 MAJOR, 3 MINOR (42 to 44).
I found nothing serious. I recommend to correct 43 before `freeze-1`, because later each correction of the guarded files needs a new freeze.

### Status of issues 32 to 41

I ran my own programs from Round 4 against the new code. Where the output format changed, I changed only the text that they look for.

| Issue | Status | Evidence |
|---|---|---|
| 32 M above 50% | RESOLVED | Calm rise, S at 500,758 ppm BTC: a report on every day. After a kill on day 4, `report` works. 167 random runs with an average of S above 50% in one coin; those that finished equal my program |
| 33 Crash before the event | RESOLVED | Crash after `seen.csv`, then a kill file: `data_loss`, NO VERDICT. The same with candles added later: `data_loss`, 3 days with a value. Both as without the crash |
| 34 Fragile sentence | RESOLVED for one freeze | 8 of 8 artificial histories: `historical` prints "claim so far" and says that the check is open. `robustness` adds the sentence in the 5 fragile cases. With two freezes see 43 |
| 35 Closed source | RESOLVED | "ended after 10 of 730 days because the data source closed" |
| 36 Missing historical result | RESOLVED | "There is no final claim: the historical result of freeze-1 is in the run log, but its file is missing." After the file is back, `robustness` gives the final claim |
| 37 Days without data | RESOLVED | "no data on evaluated days (close carried forward): 1 days BTC, 0 days ETH" |
| 38 Late instead of on time | RESOLVED | Crash after the journal at 00:10, next run after 01:00: both rows have the first time and `on_time`. A side effect is 42 |
| 39 Test gaps | RESOLVED for the listed changes | The developer's result (63 of 63 caught) is his; I did not repeat that list. A fresh set found other gaps, see 44 |
| 40 README | RESOLVED | Read: place of the kill file, when it works, build in the new copy, number of checks |
| 41 Data loss and missing verdict | RESOLVED | Data loss, no file for `freeze-1`: the data-loss sentence, and the missing version is named. The text of 7.6 now says this |

### MINOR

**42. After two crashes, `decisions` can show a time at which the decision was not yet written.** (9.4 step 8; `paper`, the new call of `add_decisions`)

- Cause: the new code gives the time of the last `seen.csv` row to decisions that the journal holds, but that have no row. When the test has already ended, a run writes the journal without a new `seen.csv` row. Then that time belongs to an older run.
- Input 1: ETH stops on day 3. Run t1 = 1800058200000 crashes after `seen.csv`. Run t2 = 1800403800000 writes the journal and crashes. Then a normal run.
  Expected for the decision of 2027-01-07: t2. Actual: t1, four days too early.
- Input 2: the test ended by a kill. `freeze-2` is made at 1799971200000. Its first run crashes after its journal. The next run writes 8 rows with the time 1799453400000, before `freeze-2` existed.
- Effect: in all cases I found, the status was `late` as it should be, because the last `seen.csv` row of an ended test is later than the deadlines. Trades, verdict and on-time share do not change. In 360 random crash sequences it happened in 2.

**43. With two freezes, the final historical claim can lack the "fragile" sentence or carry a wrong one.** (6.4, 8; `robustness`)

- Cause: the claim comes from the version with the least favourable verdict. The "fragile" check comes from the version that is running.
- Input 1: `freeze-1` INCONCLUSIVE, its robustness file says "fragile: yes". `freeze-2` PASS, not fragile. Expected: the claim of `freeze-1` with the sentence. Actual: the claim of `freeze-1` without it, and no hint.
- Input 2: `freeze-1` FAIL with D not above 0. `freeze-2` INCONCLUSIVE and fragile. Expected: no sentence, because section 8 asks for D above 0. Actual: the FAIL claim ends with "The result is fragile: it disappears under small changes or in the longer period."
- The files of `freeze-1` were written by hand for this test, because the same code always gives the same result. It needs a correction that changes the historical result. The counting verdict stays correct.
- The forward test does not have this problem: there the sentence is stored inside the claim of each version. Section 8 does not say which version is meant; one sentence there would help.

**44. A fresh set of changes still finds gaps in the tests.** (9.5) 60 new single changes that neither of us had used: 45 caught, 15 survived. Three of the 15 have no real effect (`ready_early`, `start_not_peak`, and one unit of rounding in `waiting_cash_round`). The other 12:

| Part | Changes that no test notices |
|---|---|
| Rule S | a new high sets the stop again, also to a lower value (rare: 1 of 20,000 random series) |
| Data | invalid candle used in the jump warning; candle without volume counted as data in the 168-hour rule; the limit itself moved by one hour (two changes) |
| Endings | closed source not final when another version has a verdict; "abandoned" although another version has a verdict |
| Reports | time of an earlier *late* row taken over; jump not named in the forward claim; order warning at 1% instead of 0.1% |
| Variants | last day of a shifted variant; a variant that is not comparable counted as D > 0 |

The present code is right in the points that I checked: rule S by my own program; the 168-hour limit with 168 and 169 hours, without candles and with zero volume; both endings; the late row; both jump cases. The order warning and the two variant points I only read.

### Specification 2.3

- The edits agree with each other and with the code. I found no contradiction between 5 and 9.3 any more, and no dead end.
- The sum for M cannot pass 1,000,000 ppm: the weights of S add up to at most that on each day, and all values are rounded down.
- "Data loss is final for all versions" hides no FAIL, and its text gives the returns of S and of buy and hold. It cannot replace a verdict after 730 complete days, because a data loss on or after the last day is ignored.
- One way to hide a bad historical result remains: delete the file and write a `could-not-finish-historical` file. The program cannot detect it. The claim then names the version and the written reason, and git history shows the deletion. This is the limit already described in 12.8.
- The time of "the last `seen.csv` row" in 9.4 step 3 and the first run that proves the loss in the code are the same run after a crash.

### If M cannot be calculated after 730 complete days

The developer's reading is acceptable. The user is not stuck:

1. `report` stops with an error and writes no verdict. The user can correct the program and make a new freeze within 30 days (6.4).
2. If nobody does this, the row "abandoned" applies from F0 + 760 and does not need M. I ran it with M switched off: FAIL, with 730 of 730 days and a note that the mix could not be calculated.
3. If another version already has a verdict, `report` works in the copy of that version, together with a `could-not-finish` file for the version that fails.

It should not happen with real prices. The weight limit can no longer stop M. What remains is an overflow. In the 5 random runs that I examined, it came from other portfolios (mostly buy and hold and A200), at coin prices of 0.00000001 to 0.0003 USDT or at accounts of about 92 billion USDT. M was calculated in all five. "Abandoned" would be an unfriendly word for a complete test, but it is on the cautious side.

### Tests I ran

| Test | Amount | Result |
|---|---|---|
| Own Python program against the C++ program, as in Round 4, with the limits of 2.3 | 3,601 random runs, 167 with an average of S above 50% in one coin | 3,595 equal. 6 stopped with "overflow" or "negative number"; I examined 5 of them: accounts of billions of USDT, or prices far below 0.001 USDT. No difference in the others |
| Bootstrap and verdict | 320 of these runs | all equal; all four verdicts occurred |
| Random forward tests with crashes, gaps, halts, kills | 840 sequences, 27,583 updates, 6,897 crashes | Compared with a test in which a crashed run without stored proof never happened (600 sequences, other random cases): no difference in journal and events. Compared with a test without any crash (240): 9 differ. This is expected, because there a crashed run that had stored nothing counts as a missed update; I did not trace each of the 9 at that time; see "The 9 different crash sequences" below. Times in `decisions`: issue 42 |
| Damaged state: missing files, clock going back | 5 | as in Round 4 |
| Project tests | 975 | all pass, 72 s; the mutant is caught |
| Fresh mutations | 60 | 45 caught, 15 survived (3 without real effect) |

### Not checked

- A build on Linux, a real forward run over days, and real power loss.
- The real program from start to end in a temporary repository, damaged answers and disk limits were not repeated. That code did not change, except the order of writes in `paper`, which the crash test covers.
- The data check against 1d candles, and any result on real prices.

### The 9 different crash sequences

Added later on 27 December 2026. I repeated the same random sequences with the code of Round 5 (copy, checksum compared) and traced all 9. **None is a bug.** The first comparison used a wrong reference: a test without any crash, in which the crashed update counts as done. In the tested program that update had stored no `seen.csv` row and no event, so by 9.4 it is a missed update.
Prices at the exchange were fixed before each sequence. So no difference comes from a candle that was added between two runs.

| Seed, sequence | Difference to the test without a crash | Exact cause | Allowed by |
|---|---|---|---|
| 31, 48; 32, 7; 34, 10 | Same loss and last day; later server time in `events.csv` | The update that first proved the loss crashed after a candle file, before `seen.csv`. The next one proved it | 9.4: the proof is the `seen` value |
| 34, 13 | The same | The proving update crashed before its first candle file was renamed | 9.4 |
| 31, 40 | Later server time, and last day 13 January instead of 12 January | The proving update crashed before `seen.csv`. The next one came two days later, when 13 January was complete and still not after T | 9.4: last day = the earlier of the date of T and the newest complete day |
| 32, 21; 34, 46 | Same event; the test without a crash has two more decision lines for the day after the last day | Only the test without a crash had an update that decided this day before the loss was proved. In the other test it crashed before `seen.csv` | 9.4: such a decision stays, without effect |
| 31, 53 | Kill on 19 January against 26 January | The update on 19 January crashed before the new `events.csv` was renamed, so no kill was stored. The next update was on 26 January and stored it at once | 9.3: K comes from the update that stores the kill |
| 31, 35 | One day less in the journal | My harness: after the last random update, on 5 February, its closing updates set the server clock back by up to about 3 days. With one more update at a later time the journals are equal | Not a case of the program |

In 31, 53 the user must see the error of the crashed update and start it again. Otherwise the test continues until the next update. A kill is safe only when `events.csv` contains it. This is the rule of 9.3, not a new issue.

**Correct reference.** For each sequence I built a second test without crashes that has only the updates whose `seen.csv` row or kill was really stored. After that, all tests got three more updates with a clock that goes forward.

- Of the 240 sequences, 119 were started again directly after each crash; they had no difference before. The other 121 were compared again, including the 9.
- 121 of 121: journal, `events.csv` and both candle files are equal, byte for byte.
- `decisions` differs from the reference in 76 of the 121, because a crash between `seen.csv` and the journal moves the first writing to a later update. I therefore checked each row against the update in which the decision first appeared in the journal: 4,312 rows, no wrong time and no wrong status. (Issue 42 did not occur in these sequences.)
- For the 8 sequences with an event I also checked the stored events of both tests: 14 data-loss lines, calculated again by a separate Python script from the stored candles and `seen.csv` with the text of 9.4, and the date K of 2 kills. All equal.

**The approval stands** for the code of Round 5. The fixes for 42 to 44 that are now being made are not covered by it.

## Round 6: last check before the freeze

27 December 2026. Reviewed: the changes since Round 5 in `src/trend.cpp`, the tests, the notes, the README and version 2.4 of the specification. Artificial prices only. All experiments and all commits, tags and working copies were made in a throwaway copy.
`src/trend.hpp`, `src/klines.hpp`, `src/history.cpp` and the `Makefile` are byte-identical to my Round 5 copy.

**Verdict: APPROVED for the freeze.** 0 BLOCKER, 0 MAJOR, 3 MINOR (45 to 47). All three are in texts, none in the program.
Two things should be done before the tag: follow the corrected order in 45, and decide about the sentence in 46, because the specification is a guarded file.

### Status of issues 42 to 44

| Issue | Status | Evidence |
|---|---|---|
| 42 Time of a decision after two crashes | RESOLVED | My two inputs from Round 5 again. Loss: the decision of 2027-01-07 now has the time of run t2 (1800403800000). `freeze-2` after a kill: all 8 rows have the time of its first run (1800835800000), after it was made. 160 new random crash sequences: 3,146 rows compared in the 92 sequences without an immediate restart, no wrong time and no wrong status; journal, events and candles equal the correct reference |
| 43 Fragile sentence with two freezes | RESOLVED | `freeze-1` INCONCLUSIVE and fragile, `freeze-2` PASS: the sentence is there. `freeze-1` FAIL and not fragile: no sentence. Robustness file of `freeze-1` missing: "It is not known whether this result is fragile" |
| 44 Test gaps | RESOLVED for the listed changes | Read: each of the 12 gaps now has a check. I did not repeat the developer's run of my 60 changes. 8 new changes of the new code: 8 caught |

Project tests: 420 older and 1,011 trend checks, all pass. The sum 1,431 in the README is correct. The look-ahead mutant is caught.

### Specification 2.4

The new sentence in section 8 and section 13.5 agree with the code. One case is not in the text: if the robustness file of the counting freeze is missing, the program says so. That is on the cautious side.

### Rehearsal of the complete freeze

In the throwaway copy I replaced only the download function in `src/net.hpp` by an artificial exchange with its own clock. This change was part of the rehearsed freeze, so all freeze checks were active. The folder names contained a colon and a space, as in the project.

| Step | Result |
|---|---|
| Build, tests, download of both candle files, `make trend-data-check` | Works, except `build/history` (45) |
| Block of the README exactly as printed | **Fails**: the tag goes to the old commit (45). The program refuses; nothing is scored |
| Commit, tag, working copy, build | Works |
| `whole` and `robustness` before `historical` | Refused, as specified |
| `dev`, `historical`, `whole`, `robustness` | Work. A second `historical` prints the same bytes |
| `paper`, `report`, `verify` before F0 | Work: day 0, no result |
| F0 to F0 + 3, one update a day at 00:20 | F0 = date of the commit + 8 days. 8 of 8 decisions on time, `verify` identical, also after the results were committed |
| Correction after F0 | A changed file, a missing tag and an old build are each refused, with a clear reason. After `freeze-2` and a new build all commands work; F0, trades and times of `freeze-1` are kept |
| Update every 9 days, up to day 730 | Works. "Many decisions were calculated afterwards" is printed |
| `report` on F0 + 730 | "The verdict of freeze-1 is still missing", as specified. After the run of the old program in its own copy (6.4), the final claim appears with both versions |
| Kill three days before the end | FAIL after the last day was complete |
| Normal folder after `freeze-2` | `paper` refuses there, as specified |

### MINOR

**45. The README does not give all steps of the freeze.** (6.3, 6.4)

- The text says "commit them with the code", but the commands go from the data check directly to `git tag`. Input: the block as printed. Actual: `freeze-1` marks the commit before the program existed; every command refuses ("not those of any annotated freeze tag").
  The user must delete this tag. If the user makes `freeze-2` instead, F0 is counted from the old commit and is too early.
- `./build/history` is used, but the build command of this section does not make it. It exists only after `make`.
- After a correction, the program must be built again. The README does not say so; the error message does.
- The run of the old programs after day 730 is only in 6.4.

**46. Three texts say too little or too much about the sealed days.** (6.1, 6.2)

- Section 6.2 says "no strategy was scored on them". The proposed note for `RESEARCH.md` says the same. But section 7 of the market report gives growth, worst fall and Sharpe of buy and hold up to 26 December 2026, for BTC and for ETH. Buy and hold is one of the controls in this test.
- The rule S was not scored, so no verdict changes. A correct sentence is: "no rule of this project was scored on them, but buy and hold was".
- `RESEARCH.md` still says only that the period "stays sealed". The dated note that 6.2 asks for is written, but not added.

**47. Small errors in the notes and in one message.**

- `04_developer_notes.md` says that it implements version 2.3, with fixes for 32 to 41. Point 12 says that section 8 does not name the version for "fragile"; since 2.4 it does.
- `verify` in the copy of an old freeze says: run "trend paper" again. There `paper` always refuses. The `report` of that copy works, so nothing is blocked.
- My own report contained a local path in Round 1. I removed it.

### Claims in README, outputs and research files

- I found no claim of profit or of a proven advantage for the trend rule. The README says "Nothing here is a claim that the rule works."
- The output texts are those of 7.6. On artificial prices, PASS said "one period of simulated trading" and "no guarantee"; FAIL said that the test is weak.
- The research report marks second-hand and unverified sources. The market report marks measured facts and judgements. The only statement that the evidence contradicts is the one in 46.
- I found no local path or user name in the files for this freeze. The README has the public address of the repository.

### Not checked

- The real download code in the rehearsal, a build on Linux, and any result on real prices.
- The README figures of the older studies (predictions, market making, speed). They are not part of this change.
- The quoted papers were not opened again.
