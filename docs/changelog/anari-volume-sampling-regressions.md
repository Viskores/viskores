# Test ANARI volume sample distance and multiple domains

Add direct ANARI frame regressions for explicit sample intervals, the existing
default, parameter updates and reset, and nonpositive fallback values. Check
constant-medium color/opacity against analytic values and preserve geometric
entry depths and misses.

Compare unequal-width volume partitions against a single-domain reference with
shared sampling, including a varying transfer function and reversed enumeration.
Check disconnected constant-medium segments and save a separate diagnostic of
colored-domain ordering differences for later review.
