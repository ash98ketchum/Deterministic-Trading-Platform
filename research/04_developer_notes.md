# Developer notes

Agent 4. 27 December 2026. Implements specification **version 2.4**, with the fixes for issues 32 to 44. No result of the rule or of a control was
calculated on real prices. Real candles were used for the data check only (test 10), up to 2026-10-22.
Written before the freeze.

## Files
`src/trend.hpp` rules, account, statistics (no clock, no files). `src/trend.cpp` freeze, files, commands.
`src/klines.hpp` reads exchange answers, shared with `history`. `tests/trend_tests.cpp`. Changed: `src/history.cpp`
(fifth argument `1h`), `Makefile`, `README.md`.

## Section 9 to code to test

| Requirement | Code | Test function |
|---|---|---|
| 9.1 separate path, `Runner` untouched | `trend.hpp`, `trend.cpp` | the 420 older checks |
| 9.1 `history` with `1h`, 1m unchanged | `history.cpp`, `parse_klines` | `bad_data`; 1m output compared by hand with the old program: same bytes |
| 9.1 one decision and one fill function | `decide`, `fill`, `simulate` | `forward_steps` (backtest journal = forward journal) |
| 9.1 dev, historical, whole, robustness; order; never overwritten | `run_past`, `robustness` | `past_commands` |
| 9.1 paper, report, verify | `paper`, `report`, `verify` | `forward_*` |
| 9.1 guarded files, tag, build, F0 | `load_freezes`, `kSources`, `TREND_IDS` | `freezes` |
| 9.1 run log before computing; paths | `log_run`, `result_path`, `Forward::own` | `past_commands`, `forward_*` |
| 9.1 lock | `Lock` | `files`, `forward_steps` |
| 9.2 determinism, journal content | `simulate`, `recompute`, `power`, `bootstrap` | `example_*`, `look_ahead_cut`, `forward_steps`, `past_commands` |
| 9.3 long only, weight limits, drawdown stop | `fill`, `simulate`, `Span`, `run_rule` | `account`, `controls`, `heavy_coin`, `rule_details` |
| 9.3 M never blocks an ending | `progress` | `heavy_coin` |
| 9.3 kill | `paper`, `read_event` | `forward_kill`, `forward_restart`, `forward_reports` |
| 9.4 steps 1 to 8, order of writes | `paper`, `download`, `merge`, `add_decisions`, `write_file` | `forward_steps`, `forward_restart`, `forward_data`, `forward_correction` |
| 9.4 data loss, source closed | `find_loss`, `load_forward`, `source_closed` | `forward_data`, `forward_reports`, `interrupted_ending`, `ending_details` |
| 1.3 days without data are counted | `daily_closes`, `progress` | `missing_days` |
| 6.4 missing historical results | `historical_claim` | `missing_results` |
| 7.4, 7.6, 8 verdict, wording, fragile | `judge`, `wording`, `final_verdict`, `variant_rows` | `verdicts`, `not_comparable`, `forward_reports`, `missing_results`, `fragile_claims` |

| 9.5 | Test functions |
|---|---|
| 1, 2 | `look_ahead_cut` (60 days), `look_ahead_change` (60 days) |
| 3 | `example_model`, `_scale`, `_orders`, `_statistics`, `_run`, `_small_weights` |
| 4 | `bad_data`, `forward_data` |
| 5 | `seal`, `freezes`, `past_commands`, `forward_data` (no sealed close in any output) |
| 6 | `account` |
| 7 | `forward_steps`, `forward_restart` (killed before and after each rename), `forward_kill`, `forward_data`, `interrupted_ending` |
| 8 | `controls`, `example_small_weights`, `example_scale`, `verdicts`, `not_comparable`, `forward_reports`, `past_commands`, `heavy_coin`, `missing_results` |
| 9 | `build/trend_mutant` and `trend_tests expect-mutant`, part of `make test` |
| 10 | `make trend-data-check` (network, not part of `make test`) |

## Results on 27 December 2026
`make -j4 all`: no warnings. `make test`: 420 older and 1,011 trend checks, 0 failed. The look-ahead mutant is caught.
Data check of 26 December (not repeated, that code is unchanged): 3,323 BTC and 3,321 ETH full days equal the 1d candles.
Not run: a build on Linux (no Linux here; the automatic test does it after a push).

## Issues 32 to 41
For 32 to 38 and 41 the tests were written first and failed on the old code.

| Issue | Fix | Test |
|---|---|---|
| 32 | `run_rule`: M may have 100% per coin. `progress`: without M if M cannot be calculated, and says so | `heavy_coin` |
| 33 | `load_forward` finds a data loss that the stored files prove; `paper` stores it before the kill and the download; `report` knows it too. The strict comparison in `crash_everywhere` is back | `interrupted_ending`, `forward_restart` |
| 34 | `historical` prints "claim so far" and says that the fragile check is open; `robustness` prints the full claim | `past_commands`, `fragile_claims` |
| 35 | Own sentence for a closed source | `forward_reports` |
| 36 | A result that is in the run log but missing blocks the final claim, except a FAIL | `missing_results` |
| 37 | Every forward report counts evaluated days without data, per coin | `missing_days` |
| 38 | `paper` first writes missing rows for decisions that the journal already holds, with the time of the last `seen.csv` row | `interrupted_ending` |
| 39 | See the table below | `*_details`, `fragile_claims`, `freezes` |
| 40 | README: where the kill file goes and when it works; build in the new copy | - |
| 41 | A data loss is the final statement for all versions, unless there is a FAIL | `missing_results` |

## Issues 42 to 44

| Issue | Fix | Test |
|---|---|---|
| 42 | `paper` takes the time for missing rows from the last `paper` line of this freeze in `run_log.csv` (new `last_run`). That line is written just before the journal, also when no `seen.csv` row is stored. It has whole seconds; the exact time comes from `seen.csv` if that run stored a row | `two_versions` |
| 43 | `robustness` takes the fragile result from the version whose verdict counts (new `robust_claim`). If the robustness file of that version is missing, the claim says so. "There is no final claim" gets no fragile sentence | `two_versions` |
| 44 | Tests only | `two_versions`, `other_details` |

The validator's 60 fresh changes, run again (the one for the recovery call adapted to its new form): 58 caught. Of the 15 that had survived, 13 are caught,
also `waiting_cash_round`, which does change a printed weight by one unit. Two have no effect:
- `ready_early`: the first ready day is set by the largest look-back or by 200 days. The window (90, or at most 120) never decides.
- `start_not_peak`: `simulate` always overwrites the default value of `Run::start`.

7 more changes of the new code: all caught. The changes that first survived were run again alone, after a test was added.

## Mutation check (issue 39)
The 63 changes of the validator, each in a scratch copy, tests stopped at the first failure: **63 caught, 0 not caught**
(before: 27 and 36). `no_fsync` was first missed again; it is caught since `files` counts the calls of `fsync`.

| Change | Before | Now |
|---|---|---|
| `sell_before_buy_removed` | not caught | caught |
| `fill_until_22h` | caught | caught |
| `slip_sell_roundup` | caught | caught |
| `fee_round_down` | caught | caught |
| `min_after_cash_removed` | caught | caught |
| `exact_min_enforced` | not caught | caught |
| `exact_min_decide` | caught | caught |
| `done_not_set_when_no_order` | not caught | caught |
| `done_kept_after_nextday_cancel` | not caught | caught |
| `waiting_limit_removed` | caught | caught |
| `late_slip_always` | caught | caught |
| `stop_all_rules` | caught | caught |
| `stop_never` | not caught | caught |
| `peak_from_first_day` | caught | caught |
| `window_divisor_n` | caught | caught |
| `a200_ge` | not caught | caught |
| `models_div9` | not caught | caught |
| `use_ignored` | not caught | caught |
| `shift_fill_ignored` | not caught | caught |
| `seal_shift_ignored` | caught | caught |
| `boot_lo_index` | not caught | caught |
| `boot_hi_index` | not caught | caught |
| `sale_cost_no_fee` | caught | caught |
| `share_zero` | not caught | caught |
| `weight_after_sale_day` | not caught | caught |
| `avg_skip_last` | caught | caught |
| `longest_dd_ge` | not caught | caught |
| `limit_hist` | caught | caught |
| `btc_max_slip_dir_buy` | caught | caught |
| `dl_join_check` | not caught | caught |
| `dl_order_check` | not caught | caught |
| `dl_one_page` | caught | caught |
| `dl_from_last` | caught | caught |
| `late_ignores_seen` | not caught | caught |
| `late_le` | caught | caught |
| `seen_no_server_limit` | caught | caught |
| `five_minutes_removed` | caught | caught |
| `pess_valid_ignored` | not caught | caught |
| `pess_same_costs` | not caught | caught |
| `p_smallest` | not caught | caught |
| `overV_wrong` | caught | caught |
| `variant_wrong_value` | not caught | caught |
| `variant_stress` | not caught | caught |
| `fragile_hist_ignores_whole` | not caught | caught |
| `no_fsync` | not caught | caught |
| `journal_check_report` | caught | caught |
| `seal_hist_file` | not caught | caught |
| `own_overlap` | not caught | caught |
| `loss_last_no_complete` | caught | caught |
| `loss_same_coin_seen` | caught | caught |
| `loss_uses_all_seen` | not caught | caught |
| `event_before_effect` | caught | caught |
| `data_loss_ignored_at_end` | not caught | caught |
| `closed_date_future` | not caught | caught |
| `event_first_line` | not caught | caught |
| `stop_reported_final_early` | caught | caught |
| `y_by_year` | not caught | caught |
| `ontime_90` | not caught | caught |
| `frag_forward` | not caught | caught |
| `sealed_values_logged` | not caught | caught |
| `whole_wrong_start` | caught | caught |
| `f0_seal_guard` | not caught | caught |
| `reason_required` | not caught | caught |

16 more changes of the new code (issues 32 to 41): 15 caught. Not caught: `kill_before_loss` (accept a kill although an
unsaved data loss is known). It is equivalent: the last day of a data loss is always before the newest day that may be
decided, so the test is already finished and the kill is refused for that reason.
## How I read unclear points
1. Freeze numbers must have no hole. A missing tag would hide a version, so every command refuses.
2. A lightweight `freeze-2` never matches, but it exists, so `paper` of `freeze-1` refuses.
3. A kill is a final status only when its last day is complete, on day F0+760, or when a closed source is accepted.
   Until then `report` says FAIL with the days so far and writes no verdict file.
4. "KILL NOT RECORDED" is printed only if the kill is really not stored yet.
5. A closing date in the future is not accepted.
6. If the program was never updated, the 31 days count from F0.
7. "On time" uses the server time read at the start of the run (step 2), not the moment of writing.
8. `decisions-freeze-N.csv` has one row per coin, with the order, so that later freezes can compare.
9. The specification gives no place for `differences.log` in the order of writes. It is written before the candles.
10. While the test runs, reports leave out Sharpe and volatility: with both returns they would nearly give D.
11. If the constant mix fails after 730 complete days, `report` stops with the error: only the first three rows of the
    table in 7.6 may be written without M.
12. The "fragile" sentence uses the version whose verdict counts. Section 8 says so since version 2.4.
13. If only one historical run exists but there are more freezes, they are listed without "This test was run n times".
14. A warning about a price jump in the sealed days names coin and time, but no price.
15. If changed forward candles must turn a PASS into INCONCLUSIVE (9.4 step 5), a person does it, as the text says.
16. The historical candles belong in `research/history/`. My limit for this task was `data/trend/`, so they are still there.
    The data check takes another folder: `TREND_DATA=data/trend make trend-data-check`.

## Note for RESEARCH.md
Added to RESEARCH.md on 27 December 2026, with the correction of issue 46.

## Known and left as it is
In the working copy of an old freeze, `verify` can advise running `trend paper` again, which refuses there. `report` works,
so nothing is blocked (issue 47).
