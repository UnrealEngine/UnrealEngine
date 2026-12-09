# Do the next piece of semantic analysis work

For a person, or a fresh conversation working for one. Find what the queries do not analyze yet compared with the Legacy compiler, build the smallest next piece, have a person review its queries, and add what now works to the corpus.

Background: `SemanticAnalysis.md` (design, what is built), `Testing.md` (build and run).

## The two test projects

| Project | What it is for | Submitted |
|---|---|---|
| `TestProjects/Minimal` | Scratch: the one form of code being worked on now. Change `Main/Main.verse` freely. | No. Revert it before submitting. |
| `TestProjects/SemaCorpus` | Every form of code the queries are expected to analyze today with the same result as Legacy. It only grows. | Yes. Each piece adds the form it made work. |

Both have one package, `Main`, so the commands differ only in the project name.

## Rules

- One piece per change: one fact about one form of code. That is usually one new query, sometimes two or three that cannot be shown apart. A piece that needs more is split.
- A person reviews every query a change adds and every one it changes, first as a proposal and then as code. See "Reviewing the queries of a piece".
- Stop after each piece for that review. Where a step has more than one reasonable shape, recommend one and ask.
- Use `sema`, `semacompare`, `legacybuild` and `legacyast`. Do not use `build`: it runs the Legacy analyzer too, but on Vsts from the parse and filter queries, so it is not independent of them.
- Queries and handles only: no stages, no deferred tasks, no in-place Ast mutation.
- Each query version bump gets a `// N - what changed` line above the version's named constant.
- A query reads no global data. A constant or table it needs is given to its registration with `AddData` and read with `Context.GetQueryData<T>()`.
- Leave no throwaway host commands behind.

## Steps

1. **Build and run**, from the workspace root:

   ```
   Engine\Build\BatchFiles\Build.bat VerseTestIncremental Win64 Development -WaitMutex
   Engine\Binaries\Win64\VerseTestIncremental.exe SemaCorpus -run="legacybuild;semacompare Main"
   ```

   Check the host's own exit code, that `legacybuild` says `SUCCEEDED: 0 errors`, and that the last line is the one in "Baseline". If it is not, that is the first thing to fix.

2. **Choose the form of code** and put its smallest spelling in `TestProjects/Minimal/Main/Main.verse`: one definition if that shows it, with nothing the piece does not need.

   - You have Verse code you want to see working: cut it down to the first part the queries do not handle.
   - You do not: get a report of what is not analyzed. `semacompare` on a package of real code lists it as `legacy only` and `not handled` lines:

     ```
     Engine\Binaries\Win64\VerseTestIncremental.exe Minimal -run="legacybuild;semacompare Verse/Verse"
     ```

     Today (2026-12-09, on SemaCorpus) that is 1239 of 1252: 5 functions whose signature is not handled and 2 data definitions whose access level is not. It compares top-level data definitions and functions, and the built-in definitions. For every other kind (classes and their members, say) `sema` prints the declaration line and nothing under it; `legacyast <package>` shows what Legacy found. "Peel order" lists what is known to be next.
   - The form has to compile: `legacybuild` on Minimal says 0 errors. Forms that are errors wait for glitches (piece 7).

3. **Compare** on Minimal (section "Comparing `sema` with `legacyast`") and report the table. Say what was run and what was only read.

   ```
   Engine\Binaries\Win64\VerseTestIncremental.exe Minimal -run="legacybuild;legacyast Main;semacompare Main"
   ```

4. **Propose the piece** before writing it, in a few lines. For each query it adds or changes: its arguments, the handles it opens, its output, the Legacy code it replaces, and what it leaves out. Then two edits: one that must change the output, and one that must not. A person reviews this.

5. **Build it** once the proposal is agreed. Add its facts to what `sema` prints, each line with its content hash, and to both sides of `semacompare`.

6. **Check it** on Minimal: the comparison again, then the two edits of step 4 with an `overlay`. The one that must not change the output leaves its hash the same, and the `Queries:` line shows how many ran. The one that must change it does.

7. **Have the code reviewed**: every added and changed query, against "Reviewing the queries of a piece".

8. **Before submitting**: the section of that name.

## Reviewing the queries of a piece

For the reviewer. The aim is a graph where an edit reruns little, without paying for queries that isolate nothing.

How the engine decides, in four lines:

- A handle's identity is its query's arguments. The same arguments give the same handle, and every reader shares the one result.
- A query runs again when the content of a handle it opened has changed. Every `Get()` inside a query opens a handle, also through an `SAstNodeRef`, which opens the top-level member the node is in.
- Its readers run again only when the content of its output has changed.
- So a query costs a node in the graph and a check on every edit that reaches it. It earns that by stopping a change from spreading, or by sharing work.

**Ask of each query**: what are its arguments, what does it open, what is in its output? Which edit makes it run again, and which edit changes its output? An author who cannot answer each in a line is not ready for review.

**A query is worth having when one of these holds:**

- Its output changes less often than what it opens. `SnippetDeclarationsQuery` opens the Ast and changes only when a member is added, removed, moved or renamed.
- Many readers ask with the same arguments. `ResolveIdentifierQuery` is keyed by the name, not the identifier's node, so every use of a name in a scope shares one result. A type is one handle however often it is used.
- Its handle is an identity that other outputs hold: `DeclarationQuery`, `ModulePartsQuery`, a definition of `BuiltInTableQuery`.
- It breaks a cycle between two facts.

**Too small: a query that isolates nothing.**

- It has one reader, and its output changes whenever what it opens does. Fold it into the reader.
- One fact cut into steps. The access level was proposed as three queries (attribute, stated level, derived level) and built as one.
- It only passes on a field of another query's output. The reader can open that handle.
- It is keyed by more than the answer depends on, such as a node where the name decides. That gives one query per use where one per name would do.
- Count: a clean `sema Main` on SemaCorpus runs the number of queries in "Baseline", roughly 10 per data definition. A piece that adds many more per definition needs a reason.

**Too large: a query that runs again, or changes, for unrelated edits.**

- It opens a list or table to read one entry. Ask for a query per key in between, as below.
- Its output holds more than its readers need: a position, source order, a whole list, a count. Any of those changing runs every reader again. `TypeExpressionQuery`'s output has no node in it, so it changes only when the type does.
- An argument that moves with unrelated edits: an index into a list, a number given in creation order. The identity changes, so the query and everything keyed by its handle is made anew. Node ids exist so that a key survives edits elsewhere in the file.
- It answers several questions, and a reader of one runs again when another changes.
- It opens something broad on a path every definition takes. `DefinitionAccessLevelQuery` opens the module's parts and package settings only when no attribute states a level.

**The lookups are the model.** `ModuleMembersQuery` lists every name of a module and changes with any of them. `ModuleMemberQuery(Module, Name)` opens that list, so it runs again whenever the set changes, but it is cheap and its output is the entry of one name. `LookupNameQuery` asks it for each module it searches and never opens a list, and `ResolveIdentifierQuery` and everything above read the lookup. Adding an unrelated name runs `ModuleMemberQuery` again, its output is the same, and the lookup and all above it are reused after the check. Use this shape wherever a query has to read a set to answer about one member of it: a cheap query per key that runs often, in front of the expensive ones that then do not.

**Evidence to ask for.** Both edits of the proposal, run with an `overlay`, with the hashes and the `Queries:` line written in `SemanticAnalysis.md`:

- The edit that must not change the output: the hash is the same, and the number of queries run is what the author predicted.
- The edit that must change it: it does. Without this one the first proves nothing, as the edit may not have reached the query at all.

**Reads the engine does not see.** A query's output may depend only on its arguments, the handles it opened and its registered data.

- No globals: `AddData` and `GetQueryData`.
- No Vst read through `GetMappedVstNode()`: a Vst node is not part of the Ast's content. Copying the ref into a glitch (`ReportGlitch`) opens nothing and is fine. What a query needs of the source text, the desugarer puts in the Ast node and the serializer saves (`AstSerializer.cpp`), as it does for a number literal. Otherwise an edit of that text leaves the desugared snippet's content the same and nothing after desugaring runs.
- No pointer shared between two outputs. What is passed on is cloned.

**For a changed query**, also:

- The version is bumped, with its history line, when the output or its meaning changes.
- A newly opened handle is a new way to be run again. Repeat the overlay edits `SemanticAnalysis.md` records for that query and compare with what it says.
- A changed output struct changes the hash every reader saw. Name the readers.

**Legacy parity.** The query names the Legacy function it follows. A branch Legacy takes that the query does not gives `NotHandled`, never a guess, and has a TODO naming the Legacy code.

## Before submitting

1. **Add the form to SemaCorpus.** What the piece made work goes into `TestProjects/SemaCorpus/Main`, in the file of its kind or a new one:
   - one definition per form, with a name that says what the form is, under a comment that says what the group covers;
   - only forms where `legacybuild` has 0 errors and every fact is `same`;
   - a line is never removed or weakened to make the comparison pass. A line that stops being `same` is a regression, or an accepted difference recorded in `SemanticAnalysis.md`.

2. **Cover every new fact on the Legacy side.** Each line `sema` now prints under a definition is recorded with `AddSemaFact`, and `FLegacyBuild::ListFacts` (`Private/Compiler/LegacyBuild.cpp`) writes the same text from Legacy's objects. A fact Legacy keeps no record of, such as the candidates of a lookup, is listed under "Left out" of "Comparison with Legacy" in `SemanticAnalysis.md`.

3. **Run the corpus:**

   ```
   Engine\Binaries\Win64\VerseTestIncremental.exe SemaCorpus -run="legacybuild;semacompare Main"
   ```

   It passes when all of these hold:
   - the host's exit code is 0 and `legacybuild` says `SUCCEEDED: 0 errors`;
   - the last line is `N of N Legacy facts are the same, 0 are only from the queries`;
   - no line says `legacy only`, `queries only` or `not handled`;
   - N is the baseline's N plus the facts this piece added. It never goes down.

   `semacompare` does not fail the host on a difference: read the last line.

4. **Run the parser comparison** if the change touched anything before semantic analysis (parse, filter, desugar, the Ast or Vst serializers): `testcompare` in `Testing.md`.

   For a piece that reports glitches, also run `testcompare -sema` on the whole suite: the count of passing `assert_semantic_error` asserts in its last line never goes down, and the host must not stop on an assert.

5. **Build without unity files**, as `Testing.md` says.

6. **Revert `TestProjects/Minimal`.**

7. **Write it down**: "What is built" in `SemanticAnalysis.md` with the overlay checks, and "Peel order" and "Baseline" here. In the changelist description a bullet per query says what the query does now.

## Comparing `sema` with `legacyast`

- **`semacompare <package>` does the comparison for top-level data definitions and functions.** It runs `sema`, then lists each fact as `same`, `legacy only` or `queries only`, joined on snippet path, position and text. The Legacy side is `FLegacyBuild::ListFacts` (`Private/Compiler/LegacyBuild.cpp`), a walk over the analyzed program of the last `legacybuild`; the query side is what `sema` records as it prints (`AddSemaFact`). The facts that print a type's structure are specified in `DESIGN.md`, appendix.
- A new fact goes in both: the line `sema` prints, and the same text from Legacy's objects in `ListFacts`. Until it is in both, compare it by eye as below.
- It does not fail the host: a form the queries do not handle is `queries only ... not handled` next to Legacy's `legacy only` line.
- **It also compares the built-in definitions** of each module the package has a part of: `semacompare Verse/Verse` for `/Verse.org/Verse`, `semacompare Solaris/VerseNative` for `/Verse.org/Native`. These facts start with `built-in`, have the module's Verse path as their path and `0:0` as their position. Legacy's side (`ListBuiltInFacts`) is everything `PopulateCoreAPI` made:
  - per name: its kind, and `xN` if the name has several definitions;
  - a type alias, a class or a data definition: `access`, `attributes`, and `type`, or `super` and a `member` line per data member;
  - a function: one `signature` line with its type as Legacy prints it, then what that leaves out (`params` with their names and both types of a reference, `returns` for a reference, `where` with the type of each type variable, `implicitly specialized`), then `access`, `attributes` with the `available` version, and whether it is an extension method or data member.

  The query side records all of these (2026-12-08). A `legacy only` line here is a field the built-in table (`BuiltInQueries.cpp`) does not have.
- With an overlay set it says so: Legacy reads the disk, so the two sides are of different sources.

- **Join on source position.** A `sema` line has `row:column`; a Legacy node has `MappedVstNode := Kind(row,column,endRow,endColumn)`. Both are 1-based and come from the same Vst. The qualified name is a second key.
- **List Legacy's facts** for each definition: the node class, and each field analysis filled in (`ResultType`, `DataMember`, `TypeAlias`, `NegativeType`, `bIsFallible`, and the same for the nodes under `ValueDomain` and `Value`).
- **Mark each fact**: `sema` prints the same value, a different value, or nothing. A different value is a bug, or an accepted difference recorded in `SemanticAnalysis.md`.
- **Progress** is how many of Legacy's facts `sema` prints with the same value.
- **Glitches** are compared by `semacompare`: a `glitch` line per glitch of the package's snippets, with code, range and text. So far the queries report those of a number literal and of a data definition with no value. A query's glitches are the metadata of its output (`FinalizeWithGlitches`).
- **Not in the Ast**: access level, lookup candidates. Read the Legacy source for these (a data definition starts at `AnalyzeDataDefinition` in `Private/Compiler/Legacy/SemanticAnalyzer/LegacySemanticAnalyzer.cpp`) and report them as read, not run.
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
| 6 | Initializer: type `10` against the definition's type | done for the value itself: a number literal, with or without `-`, has its value and its own type `type{10}` (`DataDefinitionValueQuery`). Not started: the definition's type applied to it, the constraint of `type{10}` against `int` and Legacy's `CExprInvokeType` (`ApplyTypeToExpression`) |
| 7 | Glitches of the declaration, then the identifier, ambiguity, attribute and initializer checks | started: where glitches go is decided and built (`GlitchQueries.h`, "Glitches" in `SemanticAnalysis.md`), as the metadata of a query's output. `DataDefinitionValueQuery` reports its five. Every other glitch is not started |
| 8 | A walker over the Legacy program, so the comparison is run and not done by eye | done for the facts of a top-level data definition: kind and name, qualified name, type, value domain, access level, and a number literal as its value (`semacompare`). Since 2026-12-08 also the structure of each type and the facts of a top-level function. Not the module member lists, and no other kind of definition |
| 9 | The built-in table complete: every name `PopulateCoreAPI` defines, then attribute classes, then signatures | started. Legacy's side is listed by `semacompare`. The table has every name, 133, each a handle of its own, with Legacy's kind and count, its access, its attribute classes as handles, of a class its superclass and data members, and of data its type (2026-12-08): on SemaCorpus `semacompare Verse/Verse` has 378 built-in facts `same` and 69 `legacy only`, all function signatures, and `semacompare Solaris/VerseNative` is 5 of 5. Since then (2026-12-08) the 69 function signatures are in the table and every built-in fact is `same` |
| 10 | Types that hold everything Legacy knows (`DESIGN.md`) | done 2026-12-08: all kinds, alias types, the structure dump on both sides |
| 11 | Source type declarations in type position | done for a module's class, struct, interface, enum and type alias (`DeclaredTypeQuery`). Not: constraints of a class (castable, concrete), `union`, the alias cycle error |
| 12 | The other type expressions | done: function types, `type{_(..):t}`, the `subtype` family, `generator`, number ranges, type variables of a function. Not: qualified names, `weak_map`, `Inf` |
| 13 | Signature of a module-scope function | done for one with a return type: every parameter shape, effects, extension methods, explicit type parameters, `where` type variables (`FunctionSignatureQuery`). Not: a return type that comes from the body, constructors, access level and attributes, glitches. The overlay checks are not run yet |
| 14 | Parametric types and their instances | done for `c(t:type) := class{}` and `c(int)`. Not: a type parameter with a bound other than `type`, named arguments, overloaded callees |
| 15 | Relations between types: subtype, join, meet, constrain, substitute | not started. Plan and questions for the owner: `D:/lore/types-run/inventory/relations-plan.md`. Unblocks: piece 6 (the type applied to a value), instances with bounded parameters, `weak_map` |
| 16 | Class members: data, methods, and whether a class is castable or concrete | not started. Unblocks the constraints of piece 11 and `DESIGN.md` open question 2 |
| 17 | Expressions in bodies | not started. Unblocks return types with no declaration, constructors, and the second entry of an instance. How inference is expressed is `relations-plan.md` question 1 |
| 18 | Attribute expressions (`@doc(..)`, `@available{..}`), and the access level of a function | not started. The 2 `access: not handled` lines of `Verse/Verse` |
| 19 | Choosing among several definitions: overloads, qualified names | not started. `ResolveIdentifierQuery` says `MoreThanOne`. When qualified names resolve in type position, the walk of `ProjectTypeDependenciesQuery` must follow them (`DESIGN.md` 10) |

## Baseline

### SemaCorpus

2026-12-09, exit code 0, `legacybuild` 0 errors. 270 data definitions and 99 functions.

```
2481 of 2481 Legacy facts are the same, 0 are only from the queries
```

A clean `semacompare Main` runs 5651 queries, 418 of them `TypeTextQuery` and the types `AsCode` makes for it.

`semacompare Verse/Verse` on the same project, real code that is not expected to be all `same`:

```
1239 of 1252 Legacy facts are the same, 7 are only from the queries
```

The 7 are `not handled` lines: 5 `signature` (four `c() := c(tuple())` and one with an overloaded callee) and 2 `access` (data with `@` attributes). No line may be a different value.

The files of the corpus, all in `TestProjects/SemaCorpus/Main`:

| File | Data | Functions | What it has |
|---|---|---|---|
| `DataDefinitions.verse` | 58 | | `<public>`, `<internal>` or no access level; each built-in type alias that can have a value at module scope; arrays, maps, options, tuples, `string` and `type`, nested |
| `AccessLevels.verse` | 10 | | `scoped{..}` with module paths and submodule names, and scoped access levels defined in source |
| `NumberLiterals.verse` | 14 | | decimal and hex ints up to the int64 limits, floats, one, two and three `-`. No octal literal: one needs a package at Verse version 1. The queries report its warning (checked on Minimal) |
| `NominalTypes.verse` | 51 | | classes, structs, interfaces, enums and type aliases of the source as a value domain, also declared after their use, and type formers of them |
| `TypeForms.verse` | 104 | 5 | function types (`t->u`, `type{_(..)<effects>:t}`), types of types, generators, ranges of ints and floats |
| `Functions.verse` | 12 | 77 | signatures: parameter shapes, named and default parameters, effects, extension methods, explicit type parameters, types that name them, `where` type variables, parametric types and their instances |
| `TypeDependencies.verse` | 7 | 7 | type aliases, classes and functions whose types name each other with no ring (`DESIGN.md` 10) |
| `Inner/Inner.verse` | 2 | | data definitions in a directory submodule |
| `Inner/NominalTypesInner.verse` | 7 | | classes, enums and type aliases in a directory submodule |


### Example: `Base<public>:int = 10`

What the two sides print for the line Minimal has when reverted. 2026-12-04.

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
ff5ed1f7  module /incremental.test/Minimal/Main, 1 parts
9f4c2255  .../TestProjects/Minimal/Main/Main.verse
  46d31089  5:1  data  Base
    630f710f  type int  negative int
      417fe5a7  5:14  value domain: int  negative int  alias (/Verse.org/Verse:)int
    3beb46f3  access public
    0e1ee928  5:20  number 10  type type{10}
    1dd17110  lookup public: (/Verse.org/Verse:)public  built-in class
    d0024b00  resolve public: (/Verse.org/Verse:)public  built-in class
    6d1141ef  lookup int: (/Verse.org/Verse:)int  built-in type alias
    f1c41adb  resolve int: (/Verse.org/Verse:)int  built-in type alias
  6eb671a9  name Base
    member (/incremental.test/Minimal/Main:)Base  data
```

And from `sema Verse/Verse`, two of the 132 built-in members of `/Verse.org/Verse` (2026-12-08):

```
1f635b1d  name int
  a7dad18a  member (/Verse.org/Verse:)int  built-in type alias
    e709fa44  type int
    access public
f7f76887  name public
  ddc7c2d3  member (/Verse.org/Verse:)public  built-in class
    access public
    attributes attribscope_module, attribscope_class, ... (19)
    super attribute
```

`semacompare Main`:

```
same          5:1  access public
same          5:1  data  Base
same          5:1  qualified (/incremental.test/Minimal/Main:)Base
same          5:1  type int  negative int
same          5:14  value domain: int  negative int  alias (/Verse.org/Verse:)int
same          5:20  number 10  type type{10}
6 of 6 Legacy facts are the same, 0 are only from the queries
```

`int` and `public` resolve to the definitions they mean, the value domain denotes the type `int`, `Base` has that type, `Base` is public, and its value is the int 10 of type `type{10}`. That `type{10}` fits `int` is not checked.

| Legacy fact | `sema` |
|---|---|
| Data definition at 5:1 | same |
| `(/incremental.test/Minimal/Main:)Base` | same |
| Value domain at 5:14 is the alias `(/Verse.org/Verse:)int` | same |
| Type `int` of the definition | same |
| Type `int` of its element `Base` at 5:1 | same: the one `type` line, there is no separate fact for the element |
| Initializer `10`, an int of type `type{10}`, at 5:20 | same |
| The initializer invoked to `int` (`CExprInvokeType`) | nothing |
| Access level `public`, from the data member (`semacompare`) | same |
