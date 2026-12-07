# enkakumon: team rules

## Commands
- Build: ‘make‘ Update (on the Pi): ‘git pull && make‘
- Tests: ‘make test‘ Sanitizers: ‘make asan‘ Valgrind: ‘make memcheck‘
- Soak sanity: ‘make soakcheck‘ (1-hour miniature of the 48h run)
- Evaluation: ‘make tools‘, then the scripts in tools/; what to run and how to read it is in docs/EVALUATION.md
- A change is DONE only when build, test, and asan pass. Show output.
On the Pi, ASan fails at startup (incompatible with its kernel), so
memcheck stands in for asan there.
## Hard constraints
- The PRODUCT makes no network calls except serving its own LAN
interface. No LLM APIs, no cloud inference, no pretrained models.
It does not require live connection to outside resources.
- Every daemon must be supervisable: clean exit codes, no orphaned
fds across restart, heartbeat within 60s of start.
- Every allocation checked; every syscall’s error path handled and
logged. The 48-hour soak is the test suite of last resort.
- NEVER weaken, skip, or delete a test to make the suite pass.
## Ownership
- TBD
## Style
- The machine is a Raspberry Pi Zero 2 W with very limited processing
power: keep code appropriately lightweight.
- Systems core: C17, -Wall -Wextra -Werror, no VLAs.
goto-cleanup for multi-resource functions.
- Python permitted only under ui/. No graded mechanism
may live there.
- Smallest diff that passes. Do not refactor unrelated code.
- Avoid writing comments whenever possible. If necessary to explain a
certain feature, keep the comment less than a sentence long.
## Workflow
- Multi-file or algorithmic change: plan first, wait for approval.
- Hardware bugs: paste real evidence (dmesg, timing capture,
/proc/interrupts). No fixes proposed from a verbal description.
- Commit only from a green state; message format "M<n>: <what>".
