# Formatter fixtures

Drop copied Blueprint node text here (select nodes in a graph, Ctrl+C, paste into a .txt file).

- `<name>.after.txt`: a correctly formatted graph. Formatting it must change nothing.
- `<name>.before.txt`: the same graph before tidying, when a pair exists.

The fixture-driven test loads every pair into a transient Blueprint and compares results.
Until files exist here the synthetic tests in BlueprintGraphFormatterTests.cpp cover the layout core.
