# Bounded network-to-eventfd worker handoff

A real network reader can notify a message-pump worker by writing an
`eventfd`, rather than by a futex wake. A one-shot, debited share of its
remaining thread execution credit is now reserved only when writing a
nonzero value to an empty non-semaphore event counter. The credit can
be redeemed only by an actual successful read in the same process, PID
namespace, effective UID, user namespace and session, before the 5 s
expiry. A second nonzero write to an already nonempty counter invalidates
it. A zero write does not alter the hint. The process's CPU budget is not
increased; no raw packets or TLS contents are logged.

`net-eventfd-handoff-guest.c` uses a real guest TCP connection to the
controlled host fixture at 10.0.2.2:38183, validates a 4096-byte record,
then signals a verifier thread on an eventfd while eight other threads
perform compute work. The verifier calculates an exact 500,000-iteration
hash and the guest replies over real TCP. `net-eventfd-cross-guest.c`
uses an inherited eventfd shared between processes instead. Build using
`gcc -O2 -Wall -Wextra -Werror -fno-tree-vectorize -pthread`. For the
variants define `TEST_EVENTFD_MULTI`, `TEST_EVENTFD_SEMAPHORE`, or
`TEST_EVENTFD_ZERO`, with `TEST_APP` the corresponding installed guest
path; the ordinary path is `/apps/net-eventfd.elf`. Build a disposable
exFAT disk including the real guest glibc files and run each app from the
BasicOS shell. The timing harness uses application bytes and elapsed
monotonic time only; it does not capture packets. Example from the repo:

```sh
python3 tests/net-eventfd-timing.py kernel.iso system.img run1 --output results
```

Pass `--app /apps/net-eventfd-multi.elf` for a named variant and
`--qemu`/`--bios-dir` for a nonstandard QEMU installation. The portable
harness was itself run against the candidate (1803 ms, correct hash, exit 0).

Actual 2 GiB QEMU q35/TCG guest tests (same 8 busy threads and 500k hash):

| Test | Guest signal-to-reply (ms) | Hash/exit |
|---|---:|---|
| Prior V180 | 17265 | Correct / 0 |
| Prior V181 | 22144 | Correct / 0 |
| Prior V181 | 19168 | Correct / 0 |
| Candidate | 2237 | Correct / 0 |
| Candidate | 1743 | Correct / 0 |
| Candidate | 1857 | Correct / 0 |
| Candidate coalesced two writes | 15963 | Correct / 0 |
| Candidate semaphore | 19254 | Correct / 0 |
| Candidate zero before nonzero write | 1977 | Correct / 0 |
| Candidate separate process reader | 16542 | Correct / 0 |

Each real TCP reply matched `366793d79157e750`, independently calculated
by the host. Median handoff gap for the ordinary eventfd test was 19168
→1857 ms (90.3% shorter) while excluded variants remained on the normal
schedule. Both x86 freestanding kernels and `make verify-native` passed.
The fixture reproduces a class of protocol worker delay, not a proof
that a specific Chrome navigation is fixed. Direct Google rendering
requires a separate actual browser test.
