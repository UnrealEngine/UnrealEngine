# Do the next piece of semantic analysis work

For a fresh conversation. Find how far the queries get on `TestProjects/Minimal` compared with the Legacy compiler, then build the smallest next piece.

Background: `SemanticAnalysis.md` (design, what is built), `Testing.md` (build and run).

## Rules

- The focus is `TestProjects/Minimal`: package `Main`, one line of code. It grows only when its current line is fully analyzed.
- Use `sema`, `legacybuild` and `legacyast`. Do not use `build`: it runs the Legacy analyzer too, but on Vsts from the parse and filter queries, so it is not independent of them.
- One small piece per run, then stop for Mike to look. Where a step has more than one reasonable shape, recommend one and ask.
- Queries and handles only: no stages, no deferred tasks, no in-place Ast mutation.
- Each query version bump gets a `// N - what changed` line above the version's named constant.
- A query reads no global data. A constant or table it needs is given to its registration with `AddData` and read with `Context.GetQueryData<T>()`.
- Leave no throwaway host commands behind.

## Steps

1. **Build and run**, from the workspace root:

   ```
   Engine\Build\BatchFiles\Build.bat VerseTestIncremental Win64 Development -WaitMutex
   Engine\Binaries\Win64\VerseTestIncremental.exe Minimal -run="legacybuild;legacyast Main;sema Main"
   ```

   Check the host's own exit code, and that `legacybuild` says `SUCCEEDED: 0 errors`.

2. **Compare** the two outputs (next section) and report the table. Say what was run and what was only read.

3. **Pick** the first piece of "Peel order" that is not done; split it if it is too big for one run. State its inputs, its output, the Legacy code it replaces, and what it leaves out.

4. **Build it** once Mike agrees. Add its facts to what `sema` prints, each line with its content hash.

5. **Check it**: the comparison again, and an `overlay` edit that should not change the new output leaves its hash the same.

6. **Write it down**: "What is built" in `SemanticAnalysis.md`, and "Peel order" and "Baseline" here.

## Comparing `sema` with `legacyast`

- **Join on source position.** A `sema` line has `row:column`; a Legacy node has `MappedVstNode := Kind(row,column,endRow,endColumn)`. Both are 1-based and come from the same Vst. The qualified name is a second key.
- **List Legacy's facts** for each definition: the node class, and each field analysis filled in (`ResultType`, `DataMember`, `TypeAlias`, `NegativeType`, `bIsFallible`, and the same for the nodes under `ValueDomain` and `Value`).
- **Mark each fact**: `sema` prints the same value, a different value, or nothing. A different value is a bug, or an accepted difference recorded in `SemanticAnalysis.md`.
- **Progress** is how many of Legacy's facts `sema` prints with the same value.
- **Not in the Ast**: access level, lookup candidates, glitches of a program that compiles. Read the Legacy source for these (a data definition starts at `AnalyzeDataDefinition` in `Private/Compiler/Legacy/SemanticAnalyzer/LegacySemanticAnalyzer.cpp`) and report them as read, not run.
- **New `sema` output uses Legacy's form**: a type as `int` or `type{10}`, a definition as `(/Verse.org/Verse:)int`.

`legacybuild` reads the project from disk (`Private/Compiler/LegacyBuild.cpp`): no query runs and the `overlay` is not seen.

## Peel order

For `Base<public>:int = 10`.

| # | Piece | State |
|---|---|---|
| 0 | Declaration of `Base`, and the member list of its module | done |
| 1 | Built-in definitions no source file declares (`int`, `public`), behind a query | done: names and kinds, no types |
| 2 | Name entry per (scope, name) | done for a module scope |
| 3 | Name lookup from a scope: the module, then what it sees implicitly | done: candidates from a module scope, nothing chosen |
| 4 | Type of a data definition: resolve `int` | not started |
| 5 | Access level of a definition: resolve `<public>` | not started |
| 6 | Initializer: type `10` against the definition's type | not started |
| 7 | Glitches of the declaration, then the identifier, ambiguity, attribute and initializer checks | not started |
| 8 | A walker over the Legacy program, so the comparison is run and not done by eye | not started |

## Baseline

2026-12-03, exit code 0, `legacybuild` 0 errors.

Legacy, cut to the facts:

```
CExprDataDefinition:   Definition(5,1,5,22)   ResultType := int   DataMember := (/incremental.test/Minimal/Main:)Base
    Element := CExprIdentifierUnresolved:   Identifier(5,1,5,5)   ResultType := int   Symbol := "Base"
    ValueDomain := CExprIdentifierTypeAlias:   Identifier(5,14,5,17)   TypeAlias := (/Verse.org/Verse:)int
    Value := CExprInvokeType:   ResultType := int   NegativeType := int   bIsFallible := false
        Argument := CExprNumber:   IntLiteral(5,20,5,22)   ResultType := type{10}   IntValue := 10
```

Queries:

```
8ef86610  module /incremental.test/Minimal/Main, 1 parts
c00fdc5b  .../TestProjects/Minimal/Main/Main.verse
  26c501b8  5:1  data  Base
    e0486dd3  lookup public: (/Verse.org/Verse:)public  built-in access level
    db67df8c  lookup int: (/Verse.org/Verse:)int  built-in type alias
  2d2b3e80  name Base
    member (/incremental.test/Minimal/Main:)Base  data
```

And from `sema Verse/Verse`, two of the 19 built-in members of `/Verse.org/Verse`:

```
caa6423b  name int
  c91bb04e  member (/Verse.org/Verse:)int  built-in type alias
ff8e6869  name public
  6c8ff4a1  member (/Verse.org/Verse:)public  built-in access level
```

The lookups find the definitions `int` and `public` mean. Nothing gives `Base` a type or an access level from them yet, so the table below is unchanged.

| Legacy fact | `sema` |
|---|---|
| Data definition at 5:1 | same |
| `(/incremental.test/Minimal/Main:)Base` | same |
| Type `int`, from the alias `(/Verse.org/Verse:)int` | nothing |
| Initializer `10` as `type{10}`, invoked to `int` | nothing |
| Access level from `<public>` (read, not in the Ast) | nothing |
