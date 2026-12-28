# REP string instructions across independent virtual pages

The interpreter's REP MOVS/STOS path previously required the entire source
and destination virtual ranges to share contiguous host backing. It could
stop on ordinary valid userspace copies after separately committing adjacent
4 KiB pages in a large reserved address range.

Use the native bulk copy only for nonoverlapping contiguous host backing, and native byte fill for STOSB. Preserve the exact element order for overlap. Keep the original permission checks. On a fragmented dynamic ELF mapping,
execute page-local chunks in architectural direction-flag order, preserving
overlapping source/destination behavior. Use checked per-element copies
where an element itself straddles a page boundary; respect the original
guest memory permissions and update SI, DI and CX after completed work.
This change does not replace memory protection or claim complete x86 fault
delivery semantics.

## Reproduce

Build the fixture with the Linux x86-64 glibc toolchain and install each
variant at /apps/rep-N.elf on a disposable BasicOS test disk with its real
matching loader and glibc.

```sh
for n in $(seq 0 12); do
  gcc -O2 -Wall -Wextra -Werror -DCASE=$n tests/rep-span-guest.c -o rep-$n.elf
done
```

Boot the BasicOS ISO in QEMU (2 vCPUs, 2 GiB) and run each probe separately
at the BasicOS console. Cases 0–4 test forward/backward qword MOVS, qword
STOS and both overlap directions; cases 6–9 test byte/word/dword moves
and backward byte fill. Case 10 copies 64 KiB across separately backed pages; 11 and 12 check 8 MiB of bulk move/fill and record the guest monotonic elapsed time. Each compares exact bytes and final registers.
Case 5 intentionally denies destination access with PROT_NONE and must
stop rather than print REP_SPAN_PROTECTED_UNEXPECTED_SUCCESS. Fixture byte
copy helpers avoid using the very instruction being tested.

The V189 production baseline stopped in the REP instruction for all nine
legal tests. V190's corrected behavior is checked using the same guest
binaries and the same disposable disk. This is an instruction-emulation
regression, not proof that a real Chrome webpage or YouTube video works.

## Actual paired BasicOS VM results

The V189 baseline stopped for cases 0–4 and 6–10; all ten valid
boundary-crossing cases completed on the bulk candidate, and the
intentional protection fault still stopped. For the same 8 MiB
contiguous workloads, V189 guest timing was 212.481 ms (MOVSQ) and
365.404 ms (STOSB); the optimized candidate was 61.511 ms and 2.245 ms,
with exact bytes and final registers verified. These controlled
microbenchmarks are not a whole-application performance claim.
