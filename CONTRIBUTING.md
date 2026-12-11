# Contributing to Egoboard

Thank you for your interest in contributing to Egoboard.

Egoboard is a local-only clipboard history manager for KDE Plasma, written in C++20 with Qt Widgets and KDE Frameworks 6. It runs on X11 and Wayland, stores history in a local SQLite database, and sends no data over a network.

Please read this guide before you open a pull request. For detailed project rules, see [AGENTS.md](./AGENTS.md) and [AGENT.md](./AGENT.md). For build details, see [docs/build.md](./docs/build.md).

## Ways to contribute

You can contribute by:

- reporting a bug
- suggesting a feature
- improving documentation
- fixing code
- adding or improving tests

For a security problem, do not open a public issue. Follow [SECURITY.md](./SECURITY.md) instead.

## Before you start

1. Search the existing issues and pull requests. Your issue or change may already exist.
2. Open an issue for large features or design changes. This avoids work on an approach maintainers will not accept.
3. For a small bug fix, you may open a pull request directly.

## Set up your development environment

You need:

- CMake 3.24 or newer
- Ninja
- GCC or Clang with C++20 support
- Qt 6.8 or newer
- KDE Frameworks 6

See [docs/build.md](./docs/build.md) for the full dependency list and install steps for your distribution.

Build the project with:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build --parallel
```

Or use the helper script:

```bash
./scripts/build.sh
```

## Fork and branch workflow

1. Fork the repository on GitHub.
2. Clone your fork:

   ```bash
   git clone https://github.com/<your-username>/egoboard.git
   cd egoboard
   git remote add upstream https://github.com/alptekinege/egoboard.git
   ```

3. Create a branch from the latest `main`:

   ```bash
   git checkout main
   git pull upstream main
   git checkout -b <type>/<short-description>
   ```

4. Make one logical change per branch.
5. Push the branch to your fork.
6. Open a pull request against `main` in the upstream repository.

### Branch names

Use a lower-case type prefix and a short description in kebab-case:

- `feat/search-phrase-highlight`
- `fix/paste-empty-entry`
- `docs/build-fedora-steps`
- `test/storage-cursor-paging`
- `refactor/settings-ui-helpers`
- `chore/update-bench-baseline`

Keep branch names descriptive. Do not use personal branch names, dates, or issue numbers as the whole name.

## Code style

Follow the style in the existing code and in [AGENT.md](./AGENT.md). The most important rules are:

- Start every header with `#pragma once`.
- Group includes in blocks, separated by one blank line, in this order: matching header in `.cpp` files, project headers, KDE headers, Qt headers, standard library headers, conditional platform headers.
- Use `PascalCase` for types, `camelCase` for functions and variables, and `m_` for members. Constants use a `k` prefix, for example `kVacuumSizeThresholdBytes`.
- Do not use a `get` prefix on getters. Use `databasePath()`, not `getDatabasePath()`.
- Use `QStringLiteral("...")` for string constants, `QByteArrayLiteral("...")` for byte arrays and MIME types, and `QLatin1Char('x')` for characters.
- Wrap all user-visible text in `tr("...")`. Do not hard-code user-visible strings in UI code.
- Use modern function-pointer `connect()` syntax.
- Pass `QObject *parent = nullptr` to `QObject` constructors where parentage applies.
- Use `std::unique_ptr` for exclusive ownership without parentage.
- Keep `src/core/` free of GUI, Widgets, and KDE Frameworks headers. It links only Qt Core and Qt Sql.
- Bind all SQL values with `prepare()` and `bindValue()`. Do not concatenate SQL strings.
- Use keyboard-first input, accessible names, and `Reduce motion` support in every UI change.
- Use `DesignTokens` constants for spacing, radii, and metrics. Do not hard-code values the tokens cover.
- Keep the build warning-clean with `-Wall -Wextra -Wpedantic`.

Make the smallest change that meets the need. Do not mix a refactor with a feature. Do not add accounts, telemetry, cloud services, or network listeners.

If third-party behaviour is not known for certain, verify it first. For example, probe SQLite directly, check installed headers, or read the upstream source. If a format is too complex to parse correctly in scope, record the finding instead of adding a speculative parser.

## Commit messages

Use one subject line per commit:

```text
<type>(<scope>): <imperative summary>
```

The scope is optional. Keep the subject under 72 characters. Write the summary in the imperative mood.

Allowed types:

- `feat` — a new feature
- `fix` — a bug fix
- `refactor` — a code change with no feature or bug fix
- `docs` — documentation only
- `chore` — maintenance
- `test` — tests only
- `build` — build system or packaging changes
- `perf` — a performance improvement

Examples:

```text
feat(search): support quoted phrases in queries
fix(storage): keep cursor order for oldest-first paging
docs(usage): document the tag filter
```

In the commit body, explain why the change is needed. Link the related issue, for example `Closes #123`.

Make one logical change per commit. Do not commit build output, generated headers, or local planning files. Do not commit or push on behalf of maintainers.

## Testing expectations

Add tests for new behaviour. Add test slots to the existing test suite for the area, for example `tst_storage.cpp`. Create a new test file only for a new area, and register it in `tests/CMakeLists.txt`.

Test rules:

- Isolate each test with `QTemporaryDir` and its own database.
- Use `QTEST_GUILESS_MAIN` for core tests and offscreen `QTEST_MAIN` for widget tests.
- Drive new tests through the same entry path the app uses. For search tests, go through the full query path, for example `parseQuery`.
- Do not weaken an existing assertion to make a test pass. If a new test finds a bug, fix the root cause.

### Run the checks

Run the full local gate before you open a pull request:

```bash
./scripts/test.sh
```

This script runs the `check-*.sh` consistency sweeps, builds the project, runs CTest offscreen, and runs the smoke check.

Run one test suite with:

```bash
QT_QPA_PLATFORM=offscreen ctest --test-dir build -R tst_storage --output-on-failure
```

Run the smoke check with:

```bash
QT_QPA_PLATFORM=offscreen ./build/egoboard --smoke
```

For storage or query changes, also run the benchmark:

```bash
QT_QPA_PLATFORM=offscreen ./build/egoboard --bench=100000
```

Stay within the p95 budgets in [docs/build.md](./docs/build.md).

For threading, memory, or ownership changes, also run the AddressSanitizer and UndefinedBehaviorSanitizer build in a separate directory:

```bash
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DEGOBOARD_SANITIZE=address,undefined
cmake --build build-asan --parallel && QT_QPA_PLATFORM=offscreen ctest --test-dir build-asan --output-on-failure
```

Never weaken an assertion, skip a failing test, or suppress a sanitizer finding to make a run pass.

If you cannot run a check, say so clearly in the pull request. Do not claim a result you did not see.

## Pull request requirements

A pull request must:

- target `main`
- contain one focused change
- build without new warnings
- pass `./scripts/test.sh`
- include tests for changed behaviour
- update [docs/usage.md](./docs/usage.md) for user-visible changes
- state the X11 and Wayland impact

In the pull request description, give:

1. The problem.
2. The change.
3. The X11 and Wayland impact.
4. The exact checks you ran and their results, copied verbatim. Include build, CTest, smoke, benchmark, and sanitizer results where relevant.
5. A link to the related issue, if any.

Do not mix a feature with an unrelated refactor. Keep the diff as small as the change allows.

A maintainer will review the pull request. Address review comments with new commits or by amending, as the reviewer requests. Do not merge your own pull request unless a maintainer tells you to do so.

## Documentation

Keep project documentation in English.

- Update [docs/usage.md](./docs/usage.md) for user-visible changes.
- Update [AGENT.md](./AGENT.md) only for convention changes.
- Update [ROADMAP.md](./ROADMAP.md) only when a maintainer asks you to, or when your change completes a listed roadmap item.

## License

Egoboard is released under the MIT License. By contributing, you agree that your contribution is released under the same license.
