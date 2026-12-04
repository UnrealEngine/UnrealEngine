# Do the next piece of semantic analysis work

For a fresh conversation. Find how far the queries get on `TestProjects/Minimal` compared with the Legacy compiler, then build the smallest next piece.

Background: `SemanticAnalysis.md` (design, what is built), `Testing.md` (build and run).

## Rules

- The focus is `TestProjects/Minimal`: package `Main`, one line of code. It grows only when its current line is fully analyzed.
- Use `sema`, `semacompare`, `legacybuild` and `legacyast`. Do not use `build`: it runs the Legacy analyzer too, but on Vsts from the parse and filter queries, so it is not independent of them.
- One small piece per run, then stop for Mike to look. Where a step has more than one reasonable shape, recommend one and ask.
- Queries and handles only: no stages, no deferred tasks, no in-place Ast mutation.
- Each query version bump gets a `// N - what changed` line above the version's named constant.
- A query reads no global data. A constant or table it needs is given to its registration with `AddData` and read with `Context.GetQueryData<T>()`.
- Leave no throwaway host commands behind.

## Steps

1. **Build and run**, from the workspace root:

   ```
   Engine\Build\BatchFiles\Build.bat VerseTestIncremental Win64 Development -WaitMutex
   Engine\Binaries\Win64\VerseTestIncremental.exe Minimal -run="legacybuild;legacyast Main;semacompare Main"
   ```

   Check the host's own exit code, and that `legacybuild` says `SUCCEEDED: 0 errors`.

2. **Compare** the two outputs (next section) and report the table. Say what was run and what was only read.

3. **Pick** the first piece of "Peel order" that is not done; split it if it is too big for one run. State its inputs, its output, the Legacy code it replaces, and what it leaves out.

4. **Build it** once Mike agrees. Add its facts to what `sema` prints, each line with its content hash, and to both sides of `semacompare`.

5. **Check it**: the comparison again, and an `overlay` edit that should not change the new output leaves its hash the same.

6. **Write it down**: "What is built" in `SemanticAnalysis.md`, and "Peel order" and "Baseline" here.

## Comparing `sema` with `legacyast`

- **`semacompare <package>` does the comparison for data definitions.** It runs `sema`, then lists each fact as `same`, `legacy only` or `queries only`, joined on snippet path, position and text. The Legacy side is `FLegacyBuild::ListFacts` (`Private/Compiler/LegacyBuild.cpp`), a walk over the analyzed program of the last `legacybuild`; the query side is what `sema` records as it prints (`AddSemaFact`).
- A new fact goes in both: the line `sema` prints, and the same text from Legacy's objects in `ListFacts`. Until it is in both, compare it by eye as below.
- It does not fail the host: a form the queries do not handle is `queries only ... not handled` next to Legacy's `legacy only` line.
- With an overlay set it says so: Legacy reads the disk, so the two sides are of different sources.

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
| 1 | Built-in definitions no source file declares (`int`, `public`), behind a query | done: names and kinds; the type of each type alias but `string` and `type` |
| 2 | Name entry per (scope, name) | done for a module scope |
| 3 | Name lookup from a scope: the module, then what it sees implicitly | done: candidates from a module scope; the definition is chosen when there is only one |
| 4 | Type of a data definition: resolve `int` | done for a module's data definition whose value domain is a built-in type alias, not `var` or `live`: types are handles (`TypeQueries.h`), the value domain denotes a type (`TypeExpressionQueries.h`), the definition takes it (`DataDefinitionQueries.h`) |
| 5 | Access level of a definition: resolve `<public>` | done for a module's data definition with at most one access level attribute, a built-in one that is not `private`, `protected` or `scoped`; with none it is the module's default (`AccessLevelQueries.h`) |
| 6 | Initializer: type `10` against the definition's type | not started |
| 7 | Glitches of the declaration, then the identifier, ambiguity, attribute and initializer checks | not started |
| 8 | A walker over the Legacy program, so the comparison is run and not done by eye | done for the facts of a top-level data definition: kind and name, qualified name, type, value domain, access level (`semacompare`). Not the module member lists, and no other kind of definition |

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
    cc5392ec  type int  negative int
      f28d3174  5:14  value domain: int  negative int  alias (/Verse.org/Verse:)int
    bbea7cc0  access public
    1dd17110  lookup public: (/Verse.org/Verse:)public  built-in access level
    5ba74618  resolve public: (/Verse.org/Verse:)public  built-in access level
    6d1141ef  lookup int: (/Verse.org/Verse:)int  built-in type alias
    0c245fb8  resolve int: (/Verse.org/Verse:)int  built-in type alias
  2d2b3e80  name Base
    member (/incremental.test/Minimal/Main:)Base  data
```

And from `sema Verse/Verse`, two of the 19 built-in members of `/Verse.org/Verse`:

```
caa6423b  name int
  db5202a0  member (/Verse.org/Verse:)int  built-in type alias
    00ed7c16  type int
ff8e6869  name public
  b1e26330  member (/Verse.org/Verse:)public  built-in access level
```

`semacompare Main`:

```
same          5:1  access public
same          5:1  data  Base
same          5:1  qualified (/incremental.test/Minimal/Main:)Base
same          5:1  type int  negative int
same          5:14  value domain: int  negative int  alias (/Verse.org/Verse:)int
5 of 5 Legacy facts are the same, 0 are only from the queries
```

`int` and `public` resolve to the definitions they mean, the value domain denotes the type `int`, `Base` has that type, and `Base` is public. The initializer is not looked at. A clean `sema Main` runs 498 queries.

| Legacy fact | `sema` |
|---|---|
| Data definition at 5:1 | same |
| `(/incremental.test/Minimal/Main:)Base` | same |
| Value domain at 5:14 is the alias `(/Verse.org/Verse:)int` | same |
| Type `int` of the definition | same |
| Type `int` of its element `Base` at 5:1 | same: the one `type` line, there is no separate fact for the element |
| Initializer `10` as `type{10}`, invoked to `int` | nothing |
| Access level `public`, from the data member (`semacompare`) | same |
