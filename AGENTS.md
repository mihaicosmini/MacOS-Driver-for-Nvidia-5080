# Notes for AI assistants

This repository is an unofficial copy of the NullMoth driver. Its owner works on it with AI tools, so AI-written changes are fine here.

- Follow [CONTRIBUTING.md](CONTRIBUTING.md): one tested change per pull request, honest about what was not tested.
- Do not send pull requests, issues or comments to `nullmoth/nvidia-macos-driver`. That project only takes contributions written and
  understood by a person, and closes AI-written ones.
- Keep authors and licences of code taken from elsewhere. Do not copy GPL-3.0 code (NullMoth after `9b26f25`) into `plugin/`.
- A faulting shader can take the GPU away from the process: test in a process of your own with `NM_TEST_PLUGIN`, and stop a test
  that faults twice.
