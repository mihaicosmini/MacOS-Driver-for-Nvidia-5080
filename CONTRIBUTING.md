# Contributing

This is an unofficial copy of the NullMoth driver, kept working on one RTX 5080 machine. Reports and pull requests are welcome here.
Changes meant for the original driver go to [NullMoth](https://github.com/nullmoth/nvidia-macos-driver), under its own rules: it does
not take AI-written contributions, and most changes here were written with an AI tool. Do not forward them there as your own.

## Reporting a problem

Open an issue with your card, macOS version, what you built and what happens. Say whether release 3.4.1 does the same.

## Pull requests

- One change per pull request, from its own branch, into `main`.
- Say what was wrong, what changed, what you tested, and what you did not.
- Bring a test in `tools/` that fails before the change. Something only the card can show goes into a `tools/check_*` program.
- Run `python3 tools/run_all_tests.py`. Some tests fail on 3.4.1 already; compare with `main`.
- When you take a change from another project, keep its author and check its licence. NullMoth's code after commit `9b26f25` is
  GPL-3.0 and cannot go into `plugin/`, which is PolyForm Noncommercial here.
- Add a line to the [changelog](CHANGELOG.md), under "After 3.4.1", and to the table in the README when users would notice it.
- A pull request is merged once its checks pass. No force pushes to `main`.

Kernel changes (`kexts/`) need a start on real hardware first, because a bad kext stops the machine from starting.

How the parts fit together: [docs/HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md). Setting up and tests: [DEVELOPING.md](DEVELOPING.md).
