# Isolation plan

Spec: docs/superpowers/specs/2026-12-25-isolation-design.md

1. **Chosen files** (`src/kernel/choice.{h,c}`, `fs.c`, `dialog.c`, `tests/fs_test.c`): what a dialog returns may be used.
2. **Values as bytes** (`src/kernel/wire.{h,c}`, `tests/isolation_test.c`): encode and decode with a description; damaged bytes never do harm.
3. **Container** (`src/platform/container.{h,c}`): start a program behind the walls. The test starts itself and tries files, network, registry, programs and the broker.
4. **Broker and app side** (`src/kernel/link.{h,c}`, `broker.{h,c}`, `remote.{h,c}`, `bind.c`, `handle.c`): calls, results, objects, cancelling, the end of either side.
5. **Commands** (`src/kernel/store.{h,c}`, `run.c`, `main.c`): `run --isolated`, `install`, `start`, `list`, `uninstall`.
6. **End**: measure the start and a call, docs, all suites, commit, push.
