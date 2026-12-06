# L1D replay comparison: counters x training objective

Held out in time: trained on decisions in the first half of each trace, misses counted in the
second half. Cells: miss change vs LRU % (share of the LRU-to-Belady gap closed). Negative is better.
`mean` is the unweighted mean over the group's benchmarks.

## stream (vvadd, memcpy, mm, multiply)

| counters | model | 410.bwaves | 433.milc | 470.lbm | 459.GemsFDTD | mean |
|---|---|---:|---:|---:|---:|---:|
| | Belady | -23.9 | -0.0 | -12.6 | -7.6 | -11.1 |
| | Random | +57.7 | +3.7 | +5.8 | +30.2 | +24.4 |
| plain | ols-linear | +7.6 (-32%) | +0.0 (-26%) | +3.9 (-31%) | +3.1 (-41%) | +3.7 |
| plain | belady-linear | -10.8 (45%) | +1.2 (-3390%) | +14.5 (-115%) | +6.3 (-83%) | +2.8 |
| plain | belady-table | +174.8 (-730%) | +1.1 (-3138%) | +31.5 (-249%) | +97.4 (-1274%) | +76.2 |
| plain | belady-table3 | -16.6 (69%) | +0.7 (-2019%) | +15.8 (-125%) | +21.4 (-280%) | +5.3 |
| burst | ols-linear | +83.5 (-349%) | +0.0 (0%) | +0.0 (0%) | +2.6 (-34%) | +21.5 |
| burst | belady-linear | -5.1 (21%) | +0.7 (-2034%) | +1.3 (-10%) | +3.1 (-41%) | +0.0 |
| burst | belady-table | -9.7 (41%) | +1.3 (-3701%) | +9.4 (-74%) | +9.3 (-122%) | +2.6 |
| burst | belady-table3 | -4.6 (19%) | +0.6 (-1723%) | +4.3 (-34%) | +5.9 (-77%) | +1.6 |

## irreg (spmv)

| counters | model | 429.mcf | 445.gobmk | 450.soplex | mean |
|---|---|---:|---:|---:|---:|
| | Belady | -13.1 | -31.1 | -12.7 | -19.0 |
| | Random | +2.2 | +36.9 | +4.1 | +14.4 |
| plain | ols-linear | -1.0 (7%) | +7.7 (-25%) | -0.4 (3%) | +2.1 |
| plain | belady-linear | -0.0 (0%) | +22.9 (-74%) | +21.4 (-168%) | +14.8 |
| plain | belady-table | +4.6 (-35%) | +42.7 (-137%) | +35.6 (-280%) | +27.6 |
| plain | belady-table3 | -0.6 (5%) | +10.5 (-34%) | +14.2 (-112%) | +8.0 |
| burst | ols-linear | -1.1 (8%) | +12.0 (-39%) | +1.3 (-10%) | +4.1 |
| burst | belady-linear | +0.2 (-2%) | +18.5 (-60%) | +18.6 (-146%) | +12.4 |
| burst | belady-table | -1.1 (8%) | +41.5 (-133%) | +21.9 (-172%) | +20.7 |
| burst | belady-table3 | +11.8 (-90%) | +235.8 (-759%) | +42.9 (-338%) | +96.9 |

## branch (qsort, rsort)

| counters | model | 403.gcc | 400.perlbench | 445.gobmk | 450.soplex | mean |
|---|---|---:|---:|---:|---:|---:|
| | Belady | -12.6 | -25.8 | -31.1 | -12.7 | -20.6 |
| | Random | +0.3 | +27.0 | +36.9 | +4.1 | +17.1 |
| plain | ols-linear | -3.0 (24%) | -2.0 (8%) | +6.3 (-20%) | -0.4 (3%) | +0.2 |
| plain | belady-linear | -0.4 (3%) | +71.1 (-275%) | +103.0 (-332%) | +47.5 (-373%) | +55.3 |
| plain | belady-table | -0.3 (3%) | +116.0 (-449%) | +126.8 (-408%) | +51.5 (-405%) | +73.5 |
| plain | belady-table3 | -1.7 (13%) | +57.5 (-223%) | +79.5 (-256%) | +45.5 (-358%) | +45.2 |
| burst | ols-linear | -5.6 (44%) | -1.1 (4%) | +9.1 (-29%) | +0.5 (-4%) | +0.7 |
| burst | belady-linear | -1.3 (10%) | +93.7 (-363%) | +176.7 (-569%) | +54.9 (-432%) | +81.0 |
| burst | belady-table | +0.3 (-2%) | +96.3 (-373%) | +232.2 (-747%) | +58.0 (-456%) | +96.7 |
| burst | belady-table3 | +27.2 (-215%) | +309.3 (-1198%) | +550.3 (-1771%) | +79.4 (-625%) | +241.6 |

## Specialization: best variant of each group on every benchmark

| model | perlbench | gcc | bwaves | mcf | milc | gobmk | soplex | GemsFDTD | lbm |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| stream/burst/belady-linear | +5.0 | -1.9 | **-5.1** | -0.2 | **+0.7** | +7.2 | +3.0 | **+3.1** | **+1.3** |
| irreg/plain/ols-linear | -1.2 | -3.4 | +206.5 | **-1.0** | +0.0 | **+7.7** | **-0.4** | +10.8 | +0.0 |
| branch/plain/ols-linear | **-2.0** | **-3.0** | +115.8 | -0.3 | -0.0 | **+6.3** | **-0.4** | +3.6 | +0.0 |

Bold = benchmark in that model's training group.
