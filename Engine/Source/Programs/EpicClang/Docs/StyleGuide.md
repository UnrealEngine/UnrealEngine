# EpicClang Style Guide

Last updated: 2026-09-21

This document sets out the conventions for comments, documentation and tests in
the EpicClang tree. It covers the parts of the style that are easy to get wrong
and that reviewers keep having to ask for, rather than restating general C++
formatting rules. The general rules come first, and the rules specific to the lit
suite are gathered at the end.

## Table of Contents

- [EpicClang Style Guide](#epicclang-style-guide)
  - [Table of Contents](#table-of-contents)
  - [Comments Describe the Present](#comments-describe-the-present)
  - [Comments Are Succinct](#comments-are-succinct)
  - [Test the Contract, Not the Implementation](#test-the-contract-not-the-implementation)
  - [Writing Style](#writing-style)
  - [Lit Tests](#lit-tests)
    - [Directives First, Description After](#directives-first-description-after)
    - [Describe the Behavior, Nothing Else](#describe-the-behavior-nothing-else)
    - [Minimal Repros, Not Copied Engine Code](#minimal-repros-not-copied-engine-code)

---

## Comments Describe the Present

A comment must describe how the code behaves now. It must never describe how the
code used to behave, what it was changed from, or when it changed. Phrases such
as "previously", "this replaced", "was moved from", "formerly" and "History:"
notes do not belong in the source. Version control is the record of history, and
a comment that talks about the past goes stale the moment the past moves again.

This applies to regression tests just as much as to production code. It is
tempting to write a test comment that names the bug that motivated it, but the
useful thing to state is the behavior the test pins down. Describe the guarantee
the test enforces, and leave the story of the fix in the changelist description.

```cpp
// Wrong. Describes a defect that no longer exists.
// We used to drop the nounwind attribute here, which crashed the verifier.

// Right. Describes the guarantee.
// A closed variant of a nounwind function keeps the attribute, since the
// verifier requires the two definitions to agree.
```

## Comments Are Succinct

Comments should be short, plain and to the point. Verbosity is not free, because
every line of prose is a line of code the reader has to scroll past, and a
comment that restates the code is pure noise. Do not explain something inside a
function that is already obvious from reading the two lines beneath it.

```cpp
// Noise. The code says this.
// Increment the counter.
++Count;
```

Subtleties are the exception, and they deserve the space. Explain anything a
competent reader would otherwise have to reconstruct, such as why an apparently
redundant check is load-bearing, which invariant a caller is relied upon to
uphold, or why the obvious simplification does not work. When the reason is not
visible in the code, write it down.

## Test the Contract, Not the Implementation

A test and its comments should describe the contract the system offers to its
callers, not the mechanism that currently happens to satisfy that contract.
Implementations are expected to change, and they should be free to change
without invalidating a pile of comments or forcing a rewrite of tests that were
never really about the thing that changed.

In practice this means matching on the observable result rather than on
incidental detail. Check the attribute or the call that the contract promises,
and let the pass ordering, the temporary names, the block labels and the exact
instruction sequence vary. When a `FileCheck` pattern has to mention something
incidental, use a capture or a wildcard so that the test states the relationship
it cares about rather than the spelling that today's output happens to use.
Where a test genuinely does pin down an implementation detail, because that
detail is load-bearing for correctness or performance, say so explicitly in the
comment and say why, so the next reader knows the constraint is deliberate.

## Writing Style

Write comments and documentation as complete, flowing sentences rather than
terse fragments. A few clear sentences read better than one sentence with a
dense pile-up of clauses.

Do not use " - " (space-hyphen-space) as a clause separator or a mid-sentence
aside. Rephrase into separate sentences, or use commas or parentheses.
Hyphenated compound words such as "closed-context" and "on-demand" are fine.

Avoid colons that introduce a sentence fragment, whether inline or at the head
of a bulleted list. State the point as a full sentence instead.

Shorter sentences are preferable over ones with lots of conjunction, but do not
excessively break up sentences.

Do not write counts or exhaustive lists of things that change, such as supported
versions or numbers of files and patches. Use a placeholder such as `<N>` and
point to the source of truth instead.

State each fact in one document and link to it from others. `README.md` is a
front page that orients readers and links to the documentation, not a place to
restate it.

---

## Lit Tests

The rules in this section apply to the FileCheck-based lit suite under
`Engine/Source/Programs/EpicClang/Lit/`. Everything above applies to those tests
as well. See [AutoRTFM.md](AutoRTFM.md#testing-and-debugging) for the
substitutions a test's `RUN` line can use.

### Directives First, Description After

In a lit test, the file comment that explains what the test is for comes *after*
the `RUN` lines, not before them. A reader opening the file should be able to see
every invocation the test performs without scrolling past a wall of prose first.
The `RUN` lines are the most important thing in the file, so they go at the top,
directly beneath the copyright line.

```cpp
// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -o - %s | FileCheck %s %filecheck_options

// Checks that a closed variant is emitted for a function whose only caller is
// transactional, and that the open definition survives alongside it.
```

The same ordering applies to `REQUIRES`, `UNSUPPORTED` and any other lit
directives. Group all of the directives together at the top, then describe the
test.

### Describe the Behavior, Nothing Else

A lit test comments on the behavior it checks and on nothing else. Three things
in particular stay out. The first is use, meaning who relies on the behavior and
what they rely on it for, so no naming a tool, an engine subsystem or a
workflow. The second is implementation, meaning how the compiler arrives at the
behavior, so no naming the pass, the function or the code path that produces it.
The third is reasoning, meaning any argument for why the test is written the way
it is or why the behavior matters.

Each of those goes stale on a schedule of its own. A named consumer is free to
stop consuming, a named function is free to be renamed, and an argument for a
set of checks is free to stop describing the checks that are actually there. The
behavior is the only part the test is entitled to assert, so it is the only part
worth writing down.

```cpp
// Wrong. Names a consumer, explains the mechanism, and argues for the checks.
// The incremental-link tool reads this record back and cannot recompile without
// all of it. The backend writes the record from emitBuildInfo(), so the checks
// below follow the record layout rather than just matching the text.

// Right. States the behavior the checks assert.
// A value too long for a single record is split across several, so it is
// recorded to its end rather than truncated at the record limit.
```

Naming the thing the compiler emits is behavior, not implementation. A comment
is free to say which record kind, attribute or diagnostic the test expects,
because that is the output the test reads. The line falls between that output and
the compiler internals that produced it.

The narrow exception in [Test the Contract, Not the
Implementation](#test-the-contract-not-the-implementation) still stands, so a
test that deliberately pins down an implementation detail says so. Keep it to
the one sentence that names the constraint.

### Minimal Repros, Not Copied Engine Code

A lit test must never be a copy of Unreal Engine code. When a compiler bug turns
up in engine or game code, reduce it to the smallest program that still shows the
behavior, and write the test as that reduction. Strip everything the compiler
does not need in order to misbehave, including the engine headers, the
surrounding class hierarchy, the macros and the template machinery that happened
to be in the way.

The reduction must also be free of the symbols the original code used. Rename the
types, functions and variables to neutral names that describe the shape of the
case rather than the engine subsystem it came from. A test that mentions a real
engine class invites the reader to go looking for that class, ties the test to
code that is free to be renamed or deleted, and obscures what the test is
actually about. The engine code is not part of the compiler's contract, so it
does not belong in the compiler's test suite.
