# Semantic analysis on the query engine

Working notes for moving the legacy semantic analyzer onto queries and handles. Started 2026-12-02.

Paths are relative to `Private/Compiler/`. `LSA` is `Legacy/SemanticAnalyzer/LegacySemanticAnalyzer.cpp` (24,631 lines, the unconverted copy).

Evidence: **[V]** read in the copy for these notes. **[R]** carried over from the Leela page `sema-query-proposal` (2026-11-30, surveyed on the mainline file, line numbers not re-checked against the copy). **[D]** design, not fact.

## Goal

- Same language semantics, same generated code. The compiler's internal execution model is rebuilt.
- No predefined stages that say when data is safe to read. A query asks for what it needs; the engine works out order and dependencies.
- No in-place mutation of the Ast. Analysis results live behind handles.
- Break cycles with fine-grained queries: a definition's identity is one handle to a small struct, and each detail of it (supertypes, signature, members, attributes, ...) is its own inner handle bound by a small query.
- A stage-like step is acceptable only where something truly has to look across the whole program and rewrite it.

## How the legacy analyzer runs

### Deferred tasks and stages

Yes: semantic analysis is where the deferred lambdas live, and it is driven by a fixed list of stages.

- `EDeferredPri` has 15 stages (`LSA:702-727`) [V]:

  | # | Stage | Comment in the code |
  |---|---|---|
  | 0 | Module | gather all types but defer their internals |
  | 1 | Import | import statements |
  | 2 | ModuleReferences | references to modules |
  | 3 | AccessSpecifiers | built-in access specifiers, early, "because we need to disambiguate symbols" |
  | 4 | Type | internals of types |
  | 5 | ValidateCycles | no cycles in classes or interfaces |
  | 6 | ClosedFunctionBodyExpressions | closed-world function bodies |
  | 7 | ValidateType | after LinkOverrides, so `_OverriddenDefinition` is valid |
  | 8 | AttributeClassAttributes | attributes on attribute classes |
  | 9 | Attributes | attributes |
  | 10 | PropagateAttributes | parent to child, e.g. `native` |
  | 11 | ValidateAttributes | |
  | 12 | NonFunctionExpressions | e.g. member initializers |
  | 13 | OpenFunctionBodyExpressions | open-world function bodies |
  | 14 | FinalValidation | tasks that only report errors |

- One singly linked FIFO of closures per stage, each with its own arena (`LSA:24418-24443`) [V].
- `EnqueueDeferredTask(Pri, Lambda)` (`LSA:23941-23967`) [V]:
  - if `Pri` is the current stage or an earlier one, the lambda **runs inline at once**;
  - otherwise it is appended to that stage's list together with a **copy of `_Context`**.
- `SContext` is the ambient state a task needs to resume: scope, self type, function, data member stack, returnable/breakable/loop, class block, Vst node, package, two flags, enclosing definitions (`LSA:24400-24415`) [V]. This is the hand-rolled equivalent of query arguments.
- 104 `EnqueueDeferredTask` call sites [V, counted]. By stage: ValidateAttributes 30, ValidateType 12, Type 11, AccessSpecifiers 10, FinalValidation 10, NonFunctionExpressions 6, Attributes 5, ModuleReferences 4, ValidateCycles 3, others 1-2, four with a computed stage.
- Tasks capture raw pointers and references to Ast nodes, scopes and definitions (`[this, &AstSnippet]`, `[this, Class, ExprCtx]`, ...) [V]. Nothing a task reads or writes is declared anywhere.

### The driver

`CSemanticAnalyzer::ProcessVst` (`LSA:24576-24623`) [V], called once per pass by the toolchain (`Legacy/Toolchain/LegacyToolchain.cpp:701`):

- **Types pass:** desugar the whole project, `AnalyzeAstTopLevel`, stage Module, *LinkCompatConstraints*, stages Import, ModuleReferences, AccessSpecifiers, Type, ValidateCycles, ClosedFunctionBodyExpressions, *LinkOverrides*, stage ValidateType.
- **Attributes pass:** stages AttributeClassAttributes, Attributes, PropagateAttributes, ValidateAttributes.
- **Code pass:** stages NonFunctionExpressions, OpenFunctionBodyExpressions, FinalValidation, *AnalyzeCompatConstraints*.

The italic steps are whole-program walks between stages, not queued tasks.

`ProcessStage(MaxPri)` (`LSA:4421-4456`) [V] starts again from stage Module every time and drains every list up to `MaxPri`, so a task queued "late" at an already drained stage runs at the start of the next `ProcessStage` call.

### What happens before any stage runs

`AnalyzeAstTopLevel` walks project, compilation units, packages (`LSA:4110-4173`) [V]:

- `AnalyzeFileModule` (`LSA:4267-4342`) finds or creates the `CModule` for each directory module, creates a `CModulePart`, and recurses. A module is one shared object across every snippet and package that contributes to it.
- `AnalyzeSnippet` (`LSA:4345-4382`) creates the `CSnippet` and queues one stage Module task per snippet: `AnalyzeMemberDefinitions` over the snippet's top-level members.

That stage Module task is where every definition is created. `AnalyzeMemberDefinitions` (`LSA:4733-4744`) calls `AnalyzeDefinitionExpression` on each member and **replaces the member in the Ast** with what comes back.

### How one definition is analyzed

- `TryAnalyzeDefinitionLhs` (`LSA:22509`) classifies the left side: `id`, `var id`, `live id`, `id(..)`, `(..).id(..)`. It reads only the Ast, but also **rewrites** it: an extension method `(lhs).Name(rhs)` becomes `operator'.Name'(lhs, rhs)` [V].
- `AnalyzeDefinition(Def, ElementAnalysis, Ctx)` (`LSA:20933-21038`) [V] picks the kind:
  - left side is an invocation: function;
  - right side is a type former, `subtype`/`tuple`/`generator` call, or a `class`/`struct`/`interface`/`enum`/`union`/`module`/`type`/`scoped` macro: type definition;
  - right side is `import(..)`: import;
  - no value domain at module scope: type alias;
  - otherwise: data definition.
- The one part of that choice that is not syntax: `castable_subtype`, `concrete_subtype`, `castable_concrete_subtype` count as built-in only if **no definition of that name resolves at that moment** (`LSA:20986-20996`) [V]. The answer depends on what has been created so far.
- Each `AnalyzeMacroCall_Class` / `_Enum` / `_Union` / `_Module` / function / data path creates the semantic object straight away, then scatters the rest of its work as deferred tasks across later stages. A class, for example, queues tasks at AccessSpecifiers, Type, ValidateCycles, AttributeClassAttributes, ValidateAttributes, NonFunctionExpressions and FinalValidation (`LSA:5383-6734`) [V, from the call-site list].

### The on-demand part that already exists

A second mechanism sits on top of the stages, and it is close to what we want (`LSA:23970-24012`, `24445-24464`) [V]:

- `_DeferredTypeTasks`: per definition, the task that analyzes a class's supertypes, a type alias's type, or a function's signature.
- `_DeferredFunctionBodyTasks`: per function without a result type, the task that analyzes its body.
- `RunDefinitionTask` runs a definition's task early when someone else needs the result, with the context the task was set in. Callers: an identifier resolving to a class (`LSA:13600`) or a type alias (`LSA:13915`), function instantiation (`LSA:23476`, `23481`), and Tarjan SCC over functions with inferred result types (`LSA:24512`).
- It refuses to run before stage Type, "as before then the names the task refers to may not yet be defined".
- The task is removed from the table before it runs. A definition that reaches itself therefore sees a half-built result; cycles are "left to the order the definitions are reached in, and to the checks for one".

So the code already admits that a fixed order is not enough for types, and patches it with forcing. Everything else relies on the stage order.

## What the stage model is hiding

These are the reasons a task sits in a particular stage. Each one is a dependency that a query would state by asking.

- **Names must exist before lookup.** Stage Module creates every non-local definition so later stages can resolve names. Query form: a scope's member list is its own query.
- **Module references before anything that resolves through them.** `using`, imports, `scoped` levels.
- **Access specifiers before types**, because access filters multi-candidate lookups [R].
- **Supertypes before members, overrides and validation.** LinkOverrides is a whole-program walk that sets `_OverriddenDefinition`; stage ValidateType waits for it.
- **Attributes before bodies.**
- **Signatures before bodies.** A typed function's body is never needed by anyone else [R].
- **Validation last**, so it reads finished data. 52 of the 104 call sites are ValidateAttributes, ValidateType or FinalValidation: checks that only report glitches.

### Problems to design around

1. **The Ast is the analysis result.** Analysis replaces unresolved nodes with resolved ones in place (`SetMember`, `ReplaceMapping`), and the node types that exist only after analysis (`Identifier_Class`, `Identifier_Function`, `Definition_Class`, ...) hold pointers to semantic objects. `Ast/Expression.h` still declares all of them; the Ast serializer covers only the 37 node types the desugarer makes [V].
2. **Semantic objects are shared and mutable.** `CModule`, `CClass`, `CFunction` are created early and filled in by later tasks. Reading one gives whatever has been filled in so far.
3. **Answers that depend on how far analysis has got** [R]: access filtering in lookup, override-based dedup in lookup, provisional `IsConcrete`/`IsCastable`, a data member's access level, `if`/`case`/iteration rejected "in this context" before the Code pass.
4. **Decisions that depend on walk order** [R, `castable_subtype` one V]: whether an attribute is an access specifier, built-in `castable_subtype`, `using` clauses seeing only earlier ones, first module part owning the module's attributes, ordinals.
5. **Diagnostic order is execution order** [R]. Nothing sorts glitches.
6. **Pointer identity**: interned types, symbols from one table, access levels holding scope pointers [R].
7. **Whole-program steps**: LinkOverrides, compat constraint linking and checking, the ambiguity check, "did you mean" scans [R].
8. **Side effects read later**: used-dependency lists, statistics, persistence counters [R].

Items 3 and 4 are the interesting ones for the redesign. With no stages, "the answer at stage N" has no meaning, so each has to become either a separate fact with its own query (access level of a definition, override link of a member) or a rule stated without reference to order.

## Direction [D]

- **A definition's identity is a handle** to a small struct: where it was declared (snippet Ast handle + node index), its name, its syntactic kind, and inner handles for the details. Each inner handle is bound by its own query.
- **A stage becomes a field.** "Supertypes of class C" is not "what stage Type wrote into `CClass`", it is the output of a query keyed by C's identity. Whoever needs it opens the handle; the engine runs it if it has not run.
- **Cycles show up as a query reaching its own unfinished handle.** The legacy "depends on itself" errors and the SCC for inferred result types are where the language defines what a cycle means; those need explicit treatment. The rest should fall out of splitting details finely enough.
- **Validation is a query whose output is only glitches**, requested by whatever assembles the diagnostics of a definition, snippet or package.
- **Analyzed bodies are a new output**, not a rewritten Ast: per function or initializer, a typed tree whose references are definition identities.
- **Whole-program steps** get looked at one by one. LinkOverrides is per class once ancestors' members are queries. Compat constraints are likely a real cross-program step.

## Where to start [D]

Recommended first query: **the declarations of one snippet**.

- Input: one `TQueryHandle<FDesugaredSnippet>`. Nothing else.
- Output: for each top-level member of the snippet, in source order: node index, name, syntactic kind (function, class/struct/interface, enum, union, module, scoped level, type macro, type former, import, alias-or-data, `using`, not a definition), `var`/`live`, and glitches.
- Legacy code it replaces: the syntactic half of `TryAnalyzeDefinitionLhs` plus the kind dispatch of `AnalyzeDefinition` (`LSA:22509`, `LSA:20933-21038`).
- Why this one:
  - it depends on a single Ast and on no other query, so it is a true leaf;
  - an edit inside a function body leaves its output unchanged, which is the first place the engine can cut off re-analysis of everything downstream;
  - everything else needs it: a module's member list is the merge of its snippets' declarations, and name lookup reads member lists;
  - it fixes what a definition's identity is, which every later query is keyed by.
- What it leaves out on purpose: no name resolution, no semantic objects, no nested members (class and module bodies), no attributes.

Things to decide when building it:

- The `castable_subtype` family needs a lookup, so the leaf cannot classify it. Report it as its own kind and let a later query decide.
- The extension-method rewrite: do it in the desugarer, or record the operator name in the declaration and leave the Ast alone.
- Nested members: the same query applied to a class or module body node, or a recursive output.
- Whether a declaration is a row in the snippet's output, or its own handle from the start (the "identity" handle above).

Next after it, in dependency order: module member list (merge across snippets and parts; built, see below), then a name entry per (scope, name) so that adding an unrelated name does not invalidate readers.

## What is built

`TestProjects/Minimal` is the scratch project for the piece being worked on: one package, one file, `Base<public>:int = 10` when reverted. `TestProjects/SemaCorpus` has every form that works, and `semacompare Main` on it is expected to list every fact as `same` (`DoSemaWork.md`, "Before submitting").

**A handle per top-level member** [V, 2026-12-08]: `FParsedMember` and `FParsedSnippet` in `ParseQueries.h`, `FDesugaredMember` and `FDesugaredSnippet` in `DesugarQueries.h`.

- `ParseSnippetQuery` parses the file and makes a handle for each top-level node (`FParsedMember`): a snippet of its own with the path and that one node. `FParsedSnippet` has the member handles in source order, the path, and the glitches. It has no Vst of the whole file.
- The member handles are made with `CreateHandle<T>(Key)`, keyed by the id the node has among the file's top-level nodes, so a node that is still in the file after an edit keeps its handle. One that is gone leaves its handle orphaned.
- `FilterSnippetQuery` runs `FilterMemberQuery` on each member. A member the filter does not change passes its handle on; a filter macro becomes the members that were in it.
- `DesugarMemberQuery(member)` makes the Ast of one member (`FDesugaredMember`: an `SAstTree` and the handle of its name list). What it reported is the metadata of its handle. `DesugarSnippetQuery` runs it on each member that is not a comment, and `FDesugaredSnippet` has the output handles.
- A query that reads a node opens that member only. `SnippetDeclarationsQuery` opens no member.
- A Vst node's id is a path hash (`SVstSnippet` in `VstSerializer.h`), as an Ast node's is. `SVstNodeRef` is a parsed member's handle and an id.
- A Vst node is saved with its rows in the file, so a line added or removed above a member changes the member, and it is desugared again. Its Ast is the same, so nothing after that runs. To do: rows relative to the member.
- A script snippet is one parsed member with every node, and `DesugarSnippetQuery` desugars it itself: a statement is desugared before it is known whether it is a member or part of the `$Script` function, so its Ast members share a name list.
- A reader that needs the whole file as one Vst (the Legacy toolchain in `SemanticBuildQuery`) puts copies of the members together with `MakeWholeSnippet`.

**Ast node ids** [V, 2026-12-03]: `SAstNodeId` and `SAstTree` in `AstSerializer.h`, `SAstNodeRef` in `DesugarQueries.h`.

- A node's id is one 64-bit hash: of its parent's id and of what the node is to its parent. The root of a tree, a top-level member, is 0.
- What a node is to its parent is one of three things:
  - a definition whose left side names it (`id`, `var id`, `live id`, or any of them called): a hash of the name, and how many of the parent's definitions of that name come before it;
  - an attribute: how many of the parent's attributes come before it;
  - anything else: how many of the parent's other children come before it.
- The three are counted apart, so adding a definition does not move a `using` next to it, and adding an attribute does not move the node's other children.
- `SAstTree` has the id of each node and a table sorted by id for `FindNode`, a binary search. `SAstNodeRef` is the member's handle plus the id, with `Get()`.
- What keeps its id: every node that is not under the place an edit changes. What does not: a renamed definition and all under it (a rename is a new definition), later definitions of the same name when one is added before them, and the later unnamed children of a node when one is added before them.
- Saved with the Ast (format version 2): the name hash of each named definition, nothing else. The ids are worked out again from the tree on load. The name hashes cannot be: a name's text is behind the member's name list handle, which loading cannot open.
- Two nodes of one tree never share an id: a clash is rehashed, in node order, so it is deterministic.
- This replaced, the same day, an id of two parts (the nearest named definition's hash, and an index inside it), which shifted every later node of a definition on an edit inside it.
- [D] Only ids of top-level members are used so far. That an inner node keeps its id across an edit next to it is by construction, not yet checked by a query that holds one.

**Declarations** [V, 2026-12-03]: `DeclarationQueries.h/.cpp`.

- `DeclarationQuery(SAstNodeRef, TLazyQueryHandle<FModuleParts>)` outputs one `FDeclaration` for a top-level member: its node, the module it is in, kind, name, `var`, `live`. It is a query of its own so that its handle's identity follows the node's id. The module is a lazy input that it stores and does not read.
- `SnippetDeclarationsQuery(TQueryHandle<FDesugaredSnippet>, TLazyQueryHandle<FModuleParts>)` outputs the handles of those, in source order. Its content changes only when a member is added, removed, moved or renamed.
- Kinds the syntax cannot settle are their own values: `TypeUnlessDefined` (the `castable_subtype` family, needs a lookup) and `TypeIfGenerators` (a `generator` call, needs the package's upload version).
- An extension method is named `operator'.Name'` in its declaration. The Ast is not rewritten.
- The words that decide a kind (`subtype`, `class`, `using`, ...) are data of `DeclarationQuery`: an `FDeclarationWords` made from Legacy's reserved symbols when the query is registered. The query does not read the reserved symbol table.
- It reports no glitches yet. Legacy reports four from the code it mirrors: expected definition, left side not definable, square bracket function definition, and tuple context not implemented.
- Host commands: `sema <package>` prints the declarations, each line starting with the content hash of what it shows; `legacybuild` analyzes the open project with the `VerseLegacy` copy, read from disk without the queries, and `legacyast <package>` prints its `PrintAst` of a package (2026-12-03; before that `legacyast` printed the program of a `build`, which is what the checks below used). `sema` reads the handles from the host. A host read of a handle that is not up to date has the session resolve it (`WaitUntilFinalized` in `QueryHandle.cpp`): after an edit, a handle that no query opens is left pending, as staleness spreads only through opened handles, while a clean build runs every requested query. A way to resolve every handle reachable from a result is not built; requeueing every known stale query would also run queries whose inputs no longer exist.
- Checked by hand against `legacyast` on Incremental.A, all five packages: 45 snippets, 247 top-level members, same positions, and every Legacy node class agrees with the kind (172 functions, 38 `using`, 32 type definitions, 5 data). No type alias, import, `var` or error form is in that corpus.
- Checked by hand with overlays of `Lib/Numbers.verse`: with only bodies changed, every hash `sema` prints is the same; with a member put in first and another renamed, the two untouched declarations keep their hashes and the snippet's list changes.

**Modules** [V, 2026-12-03]: `ModuleQueries.h/.cpp`, and `ModuleMembersQuery` in `DeclarationQueries.h/.cpp`.

- A module is one Verse path for the whole project, as Legacy's `CModule` with a `CModulePart` per contributor. A package's root module is at its `versePath`, a directory submodule at its parent's path plus `/Name`.
- `ProjectModulesQuery(TQueryHandle<FDesugaredProject>)` outputs one table sorted by path: for each module its parts (package and `FDesugaredModule`, in the order of the compilation units) and the names of its directory submodules. It reads package settings and module trees, and no snippet.
- `ModulePartsQuery(Project, Path)` outputs that table's entry for one path. Its handle is the module's identity: a handle's identity is its query's arguments, so it follows the path, and its content changes only when that module's parts do. The table has no inner handles because those are numbered in creation order, and adding a module would renumber the ones after it.
- `ModuleMembersQuery(TQueryHandle<FModuleParts>)` outputs the module's members sorted by name: the `FDeclaration` handles of each name (part order, then snippet order, then source order), and whether a directory submodule has the name. It passes its own input on to `SnippetDeclarationsQuery`, so each declaration holds the module it is in.
- A declaration points at its module's parts, and the member list points at the declarations. They are two handles, so neither query is an input of the other.
- `ModuleMemberQuery(TQueryHandle<FModuleParts>, Name)` outputs the module's entry for one name, or an entry with only the name if the module has none. It opens the whole list, so it runs again when any name changes, but its content changes only when its own name does. A lookup asks this and never opens the list. [V, 2026-12-03] On Minimal with `Other:int = 5` added to `Main.verse`, the list's hash changes and the entry of `Base` keeps its hash.
- `GetQualifiedName(FDeclaration)` reads the parent and gives `(/incremental.test/Minimal/Main:)Base`. Only its callers depend on the module.
- `sema <package>` prints, per module of the package, its snippets as before, and then for each name of the whole module a `name` line with the content hash of its `ModuleMemberQuery` entry and a `member` line per declaration, submodule and built-in definition.
- Checked by hand: Minimal gives `(/incremental.test/Minimal/Main:)Base`, the name Legacy's `DataMember` has. `/Verse.org` has 3 parts and the submodules of all three packages. On Incremental.A's Lib with an overlay of `Lib/Numbers.verse`: with only bodies changed 8 queries run and the member list's hash is the same; with a member added and another renamed, the list changes and the untouched declarations keep their hashes.
- Not compared with Legacy beyond the qualified names of data definitions (`semacompare`). No walker over `CModule` is written.
- Left out: the modules a path implies above a package's root (`/incremental.test`, `/incremental.test/Minimal`), members nested in a `module` macro or a class, the members of a digest part, `using`, which parts a package can see, and glitches for duplicates.
- `int` is not declared by a source file. It is a built-in definition, see below.

**Query registration and data** [V, 2026-12-03]: `QueryEngine/QueryRegistry.h/.cpp`.

- Each file of queries has one function that registers them, named by a static `FQueryRegistrar`. A session calls every such function in each `BeginSession`, so the registry is the session's and is made again for every build. A query registered before is the same registration, started over; a result made under another version or other data is stale.
- `Session.RegisterQuery(&Query, "Query")` returns the `FQueryRegistration`, and `AddVersion`, `SetExternal` and `AddData` each return it again. Each `AddVersion` feeds one more number to the registration's version hash: the query's own first, then one per piece of shared code. A version is a named constant under its history comment.
- `AddData(Struct)` gives the query a Ness-reflected struct of what it uses that is compiled into the program. The registration keeps the saved bytes. The query reads them with `Context.GetQueryData<T>()`, which loads a struct that the engine destroys when the query returns.
- `ReuseResult` is a hash of the version, of the schema of the query's arguments, and of each data struct's type name, schema and bytes. A schema covers the structs and enums a type reaches, enumerators included, so renumbering an enum that is an argument makes the query's results stale. It is not part of the identity. It is stamped on a query's result, and the stale check makes a query stale whose stamp is not its registration's.
- [D] That check cannot fail yet: results live in memory for one session, and a session's registrations do not change. It matters once results are saved between runs.

**Built-in definitions** [V, 2026-12-03]: `BuiltInQueries.h/.cpp`.

- `BuiltInTableQuery()` makes every built-in definition as an `FBuiltInDefinition` in a handle of its own, keyed by its module path and name, and outputs an `FBuiltInTable`: those handles with their module paths and names, sorted by module path and name. A definition has its module path, its name, Legacy's kind of definition (`EDefinitionKind`, as `CDefinition::EKind`), how many definitions the name has, the handle of the type an alias names, and what the bullets below add. It has no inputs. It is written as Legacy's `PopulateCoreAPI` is: a line per definition. It asks the type queries for the alias types and opens no handle.
- [D, 2026-12-04] The list is the query's code, not registered data: registered data is saved bytes and cannot hold a handle, and a query's output can. A change to the list is a version bump. Before, the table was data that described each alias's type as a value, and `BuiltInDefinitionQuery` made the handle from it.
- [D, 2026-12-08] There is no query that copies one definition out of the table. A definition's handle is its identity, as `ModulePartsQuery`'s is a module's, and it changes only when that one definition does. The table's own output changes only when a name is added or taken away.
- `ModuleMembersQuery` gives the member of that name in `/Verse.org/Verse` or `/Verse.org/Native` the definition's handle, next to its declarations. Lookup needs no special case for built-ins: they are members of their module, as in Legacy.
- The two module paths are data, not a global: `MakeBuiltInModule()` makes an `FBuiltInModule` that `BuiltInTableQuery` and `ModuleMembersQuery` are registered with, and each `FBuiltInDefinition` of the table carries its module path.
- The table has the 13 global type aliases (`false`, `true`, `void`, `any`, `comparable`, `logic`, `int`, `float`, `rational`, `char`, `char32`, `string`, `type`) and the 6 access level attribute classes (`public`, `private`, `protected`, `internal`, `scoped`, `epic_internal`) of `CSemanticProgram::PopulateCoreAPI` (`Legacy/Semantics/LegacySemanticProgram.cpp:848-865`, `:1072-1101`). The alias of the 8-bit character type is named `char`.
- `sema Verse/Verse` prints a `member` line for each, with its content hash.
- [V, 2026-12-04] With the table made by the query, SemaCorpus is 418 of 418, and `sema Verse/Verse` and `sema Main` on Minimal print the same text and run the same number of queries as before (644 and 502): `ModuleMembersQuery` asked for every definition of the Verse module already, so no type is asked for that was not.
- Checked: `(/Verse.org/Verse:)int` is the `TypeAlias` in Legacy's Ast for `Base`. The other 18 names are read from `PopulateCoreAPI`, not run: built-ins are in no package's Ast. No source member of `/Verse.org/Verse` in Minimal's project has one of the 19 names. With an overlay edit of `Main.verse`, every built-in hash and the member list hash of `/Verse.org/Verse` stay the same and no query runs for them.
- An access level has the level it sets, `EAccessLevel` (Legacy's `SAccessLevel::EKind`), in the table entry and in the definition [V, 2026-12-03]. A reader does not compare names.
- Left out: of a function its signatures, access, attributes and `available` version; of a class's data member its default value and who can access it; `unknown`; and the built-in parts of `/Verse.org` and `/Verse.org/Native`. `semacompare` lists the signatures as `legacy only`.
- [V, 2026-12-08] The 69 built-in functions have their signature: the function type, its type variables (handles the table query makes, keyed by the function and the name), its parameters, attributes with arguments, and effect sets from the effect classes. The table has Legacy's effect descriptor table. With these every built-in fact of `semacompare Verse/Verse` is `same`. Left out now: the effect table of a package uploaded before 31.00.
- [D, 2026-12-08] The kind of a built-in is Legacy's kind of definition and nothing else: `EDefinitionKind`, which has all eleven of `CDefinition::EKind` in its order, for a query that says the kind of a source definition to use too. Legacy has no kind for an access level or an attribute class: both are a class, told apart by which member of `CSemanticProgram` points at it (`_publicClass`). Which class a definition is, is told as Legacy tells it, by identity: the next bullet.
- [D, 2026-12-08] The table names the handles of the six access level classes (`PublicClass` to `EpicInternalClass`, as `CSemanticProgram::_publicClass`), and a definition is one of them if its handle has the identity of one (`FindAccessLevel`, which opens nothing). A definition has no field that says it sets a level. `DefinitionAccessLevelQuery` opens the table for this and not the definition it resolved. The same is the way for the other classes Legacy tells by pointer, `_nativeClass`, `_finalClass`: a named handle in the table, not a field of every definition.
- [V, 2026-12-08] Checked on SemaCorpus: the three `semacompare` runs and the query counts are the same as with the field. With `final`'s handle named as `PublicClass` and the host rebuilt, `semacompare Main` is 426 of 454 with 28 `access: not handled`.
- [V, 2026-12-08] The table has every name `PopulateCoreAPI` defines, 133: the 13 type aliases, 73 classes (the 6 access levels, `attribute`, and 66 more, `available` in `/Verse.org/Native`), `Inf` and `NaN`, and 45 function names with 69 functions. The names, kinds and counts are a copy, taken from what `semacompare` lists of Legacy and checked by it: the numbers are three bullets below.
- [V, 2026-12-08] A name the table did not have resolves now: `final`, `native`, `Abs`. The readers answer `not handled` for a built-in that is no type alias and sets no access level, as they did for a name that resolved to nothing. `Ceil`, `Floor` and `operator'+'` are built-in and declared in the source of `/Verse.org/Verse` as well: the member of the name has both, as Legacy's module has.
- [V, 2026-12-08] Checked on SemaCorpus. With an overlay that adds a data definition to `Main/NumberLiterals.verse`, `sema Main` runs 115 queries and reuses 289 after checking, `sema Verse/Verse` runs none, and no hash of a built-in changes. With one scope taken off `final` in the table and the host rebuilt, `member final` goes from `a2be75db` to `5f3f577e` (hashes of table version 9), and `name final`, `member attribute`, `member native`, `member int`, `member Abs` and the module's hash stay. A clean `sema Main` runs 1747 queries and `sema Verse/Verse` after `legacybuild` 1337; with a query per definition they were 1879 and 1469.
- [D, 2026-12-08] A definition that is not a function has who can access it (`DefinitionAccess`): `native` is `epic_internal`. A class has its superclass as the handle of that definition (`Super`), null for `attribute` and `attribute` for the other 72: the table makes the handle of `attribute` first and the others hold it. Where a class may be used is in its attributes: the bullet on attributes below.
- [V, 2026-12-08] `sema` prints `access`, `attributes` and `super` lines under a built-in member, and `semacompare` has them. With these, on SemaCorpus `semacompare Verse/Verse` had 372 built-in facts `same` and 75 `legacy only`, and `semacompare Solaris/VerseNative` 4 and 1.
- [D, 2026-12-08] A data member of a built-in class is a definition as every other is: an `FBuiltInDefinition` of kind `Data` in a handle of its own, which the table query makes, keyed by the class's path and the name, `(/Verse.org/Verse/deprecated:)Message` as Legacy names it. It has its type (`Type`) and that it has a default value (`bHasDefault`). The class has the handles (`Members`), in Legacy's order. A member is not in the table's entries: it is a member of no module. `deprecated` has `Message:[]char` and `DiscontinuedAtFNVersion:int`, `available` has `MinUploadedAtFNVersion:int`.
- [V, 2026-12-08] `sema` prints a `member` line for each under the class, and `semacompare` has them. On SemaCorpus `semacompare Verse/Verse` has 374 built-in facts `same` and 73 `legacy only` (69 signatures, `attributes intrinsic` and `type` of `Inf` and `NaN`), `semacompare Solaris/VerseNative` is 5 of 5, none `queries only`, `semacompare Main` is 454 of 454, and the query counts are as before. With the type of `Message` changed to `int` in the table and the host rebuilt, `semacompare` has the one line as different and the hash of `member deprecated` stays: the class has the member's handle, not what is in it.
- [D, 2026-12-08] A definition has its attributes as Legacy has them (`AddAttributeClass`): `Attributes`, the handles of the attribute classes it has, in Legacy's order. `Inf` and `NaN` have `intrinsic`. Where a class may be used is those of its attributes that are a scope class, `attribscope_function`: there is no enum of scopes. `predicts` has one twice, as it does there. The scope classes have each other, and `attribscope_attribclass` has itself, so the table query makes the handle of a definition when it is first asked for and fills it in at the end. The table does not name the scope handles yet: no query reads them. One that does gets them named as the access levels are.
- [D, 2026-12-08] The default for a piece is Legacy's representation, so that Legacy stays the reference: a pointer to a definition is a handle, a pointer compared is a handle compared, a member of `CSemanticProgram` is a handle the table names. A field or enum Legacy does not have needs a reason.
- [V, 2026-12-08] `Inf` and `NaN` have their type, the float type of the one value (`FloatTypeQuery`), and `sema` prints it as `type type{Inf}`. On SemaCorpus `semacompare Verse/Verse` has 378 built-in facts `same` and 69 `legacy only`, all function signatures; every `attributes` line is the same as with the enum; `semacompare Solaris/VerseNative` is 5 of 5 and `semacompare Main` 454 of 454. A clean `sema Main` runs 1749 queries and `sema Verse/Verse` after `legacybuild` 1339, two more for the two float types. With an overlay that adds a data definition to `Main/NumberLiterals.verse`, `sema Main` runs 115 and reuses 289 and no hash of a built-in changes. With `attribscope_union` taken off `final` and the host rebuilt, `member final` goes from `1ac9f4f1` to `fc23c1eb`, and `member attribscope_union`, `member intrinsic`, `member Inf`, `member int`, `member public` and the module's hash stay.

**Types** [V, 2026-12-03]: `TypeQueries.h/.cpp`.

- [V, 2026-12-08] Rewritten to hold everything Legacy knows of a type: all 31 kinds, alias types, every part that is identity, one version for all constructor queries, `AsCode` with Legacy's precedence, and `DumpType`. `DESIGN.md` is the reference for the representation, each choice with its reason; the bullets below are the first version and are kept for their checks.

- A type is a handle of `FType`. The handle is the type's identity: it is the output of a query whose arguments are the type's kind and parts, so two uses of one type have one handle and no table interns them.
- `FType` is a plain struct with one member, `Kind`: an `ETypeKind` (Legacy's, without `Unknown` and `Object`; its `Type` is `TypeType` here). By itself it is a type that its kind alone says.
- It is the base of one struct per kind that has more to say, with no virtual functions: `FIntType` and `FFloatType` (`Min`, `Max`), `FArrayType` (`InnerType`), `FMapType` (`KeyType`, `ValueType`), `FTypeType` (`NegativeType`, `PositiveType`), `FOptionType` (`ValueType`), `FTupleType` (`Elements`). `IsA<T>()` and `As<T>()` downcast by `Kind`, as Legacy's `CNormalType`. Each query outputs the struct of its kind (version 3), and a handle of one converts to a `TQueryHandle<FType>`, which is what every other output holds. Ness reflection has no base structs, so a derived struct is reflected with no super and lists `Kind` among its own members. Each declares `using Super = FType;`, which is what lets its value be read as an `FType`. [V, 2026-12-04] SemaCorpus is 418 of 418 and `sema Verse/Verse` on Minimal prints the same text as before the split; a second `sema Main` in one process prints the same 184 type lines from the values loaded back.
- `GlobalTypeQuery(Kind)` outputs a type that its kind alone says, the kinds of Legacy's `CGlobalType`: `false`, `true`, `void`, `any`, `comparable`, `logic`, `rational`, `char`, `char32`, `path`, `$range`, `persistable`.
- `IntTypeQuery(Min, Max)` outputs the ints between two `FIntBound`s, each finite or not, as Legacy's `CIntType`. `int` has neither. `FloatTypeQuery(Min, Max)` is keyed by two doubles; `float` is negative infinity to NaN, as Legacy's `_floatType`.
- `ArrayTypeQuery(InnerType)`, `MapTypeQuery(KeyType, ValueType)`, `OptionTypeQuery(ValueType)` and `TypeTypeQuery(NegativeType, PositiveType)` output a type formed from others, as Legacy's `CArrayType`, `CMapType`, `COptionType` and `CTypeType`. `TupleTypeQuery(Elements)` takes its elements in an `FTypeList`, as a query argument that is an array cannot be loaded. The types they are formed from are lazy inputs, which the query stores and does not read.
- `AsCode(Context, FType)` prints as Legacy's `AsCode`: `int`, `type{10}`, `float`, `[]int`, `[int]float`, `?int`, `tuple(int,float)`, and `type` for the types from `false` to `any`. It opens the handles of the types a type is formed from. It takes the context because, as Legacy's, it can make types: `IsTypeLiteralType` asks `IsSingleType`, which makes the positive type of each side.
- [V, 2026-12-09] `Transform` with `TransformInvariant`, `TransformTuple`, `TransformFunction` and `TransformMapType`, and `AsPolarityClassImpl`, `AsPolarityImpl`, `AsPolarity` and `AsPositive`, follow `LegacySemanticTypes.cpp:1128-1594`. A type is made anew with the constructor query its `GetOrCreate*` is, so handle equality is Legacy's pointer equality; `_Negative` is `ClassTypeQuery` of the same definition and substitutions with the other `bNegative`. `IsSingleType` compares the two `AsPositive` handles (`:5765`). Left out: the flow types of `AsPolarityImpl`'s substitutions.
- Checked by running [2026-12-09], against the hand-written part comparison these replaced, with a temporary assert on each call: all 179 calls of `semacompare Main` and `semacompare Verse/Verse` on SemaCorpus agree, 34 of them with a type made anew, each a bare negative class (the return types of parametric types). A temporary table of one class and its negative class under each of 14 wrappers (array, generator, option, map key and value, tuple, named, function parameters and return, pointer, reference, type, alias, bare) nested in each other, four comparisons each: all 784 agree. The temporary code is removed.
- `sema` and `semacompare` print a type through `TypeTextQuery(Type)`, a host query that outputs `AsCode` of it, so that what `AsCode` makes is made in a query. A clean `semacompare Main` on SemaCorpus runs 418 more queries for it.
- None of the queries reads data or opens a handle.
- All 13 built-in type aliases have their type, as `PopulateCoreAPI` gives it (`LegacySemanticProgram.cpp:842-867`): `string` is the array of `char`, and `type` the types from `false` to `any`. `sema Verse/Verse` prints a `type` line under each, with the content hash of the type.
- Checked by running: 12 of the 13 `type` lines print the alias's own name, which is what Legacy names each alias from (`Type->AsCode()`). `string` prints `[]char`: Legacy gives that alias its name as an override (`LegacySemanticProgram.cpp:865`), and its type prints `[]char` there too [V, 2026-12-04: `AString:string` in SemaCorpus is `type []char  negative []char` on both sides]. Checked 2026-12-03, before the types with parts: with `Other:int = 5` added to `Main.verse` by an overlay, every built-in and type hash is the same and `sema Verse/Verse` runs no query.
- `type{10}` and `type{1.500000}` are made by number literals and compared with Legacy (`semacompare`, see Value of a data definition). Not checked: the `type{_X:int where ..}` forms of `AsCode`, which nothing makes yet.
- Arrays, maps, options, tuples, `string` and `type` are compared with Legacy as the type and value domain of data definitions in SemaCorpus, `Main/DataDefinitions.verse` [V, 2026-12-04, each `same`].
- An edit of the Legacy copy: `CIntType::AsCodeRecursive` (`LegacySemanticTypes.cpp:429,438,445`) prints an int bound as 64 bits, with `PRId64`, as the rest of the compiler prints an `int64_t`. Mainline prints it with `%ld` (`SemanticTypes.cpp:426,435,442`), which on Win64 is the low 32 bits: `type{0}` for `-9223372036854775808`. Checked by running, 2026-12-04: `9223372036854775807`, `-9223372036854775808`, `4294967296` and `-4294967297` as initializers on Minimal are `same`, and `test` on the 941 files has 0 errors.
- An edit of the Legacy copy [2026-12-09]: `CSemanticProgram::GetOrCreateConstrainedFloatType` (`LegacySemanticProgram.cpp`) keeps a zero bound as `0.0` (`CMath::Extensionalize`). Mainline keeps the bound the type was first made with, so a type with a zero bound prints `0.0` or `-0.0` by the order of analysis. Reported to the compiler team; remove the edit when mainline has the fix.
- Left out [2026-12-09]: flow types and instantiated types are not modelled (`DESIGN.md` 2.5, 2.6); whether a class is castable or concrete (needs its members); the unknown type of one unresolved identifier; Legacy's one float type for `-0.0` and `0.0`. Every relation between types but the few cases of `JoinImpl` and `MeetImpl` that signatures need: the plan is `D:/lore/types-run/inventory/relations-plan.md`.

**Name lookup** [V, 2026-12-03]: `LookupQueries.h/.cpp`.

- How Legacy does it (`CScope::ResolveDefinition`, `Legacy/Semantics/LegacySemanticScope.cpp:508-596`): it walks from the scope out to the root and collects every definition of the name in each scope and in each scope's `using` scopes. It does not stop at the first scope that has the name. A scope is searched once. The caller chooses among what comes back (`AnalyzeIdentifier`, `LSA:14745`).
- The root scope, the program, uses the Verse module (`LegacySemanticProgram.cpp:834`), which is why `int` is seen from every module.
- `LookupNameQuery(Project, TQueryHandle<FModuleParts> Scope, Name)` outputs the candidates: the `ModuleMemberQuery` entry of each module that has the name, from the scope's module outwards through the modules it is in, then the modules the root uses. Those are its data, an `FRootUsing`. Each candidate also has the Verse path of the module it is from (version 2), so the resolve can name a submodule without opening the module's parts.
- It asks `ModuleMemberQuery` for each of those modules and never opens a member list, so adding an unrelated name to a module it searched leaves it reused after the check.
- `sema` prints, under each data definition, a `lookup` line per candidate for each plain identifier among its attributes and its type, with the lookup's content hash.
- Checked on Minimal: `int` gives `(/Verse.org/Verse:)int`, the `TypeAlias` in Legacy's Ast for `Base`. `public` gives the built-in access level, which Legacy's Ast does not show. With `Other:int = 5` added to `Main.verse` both lookups keep their hashes and are reused after the check. With `public:int = 7` added, the lookup of `public` has two candidates, `Main`'s first.
- Left out: the `using` statements of a snippet, qualifiers, the `@available` filter on what a package sees (`IsDefinitionVisibleFromPackage`), the filter by what the package depends on when there are two or more candidates (`FilterByPackageVisibility`, `LSA:14132`), `using` of an instance, extension method names, scopes that are not modules, the members of the root and of the modules a path implies (both are searched and have nothing yet), and the scan of every module that Legacy does for its error message when nothing is found.

**Resolving an identifier** [V, 2026-12-03]: `ResolveIdentifierQuery` in `LookupQueries.h/.cpp`.

- How Legacy chooses [V, read]: `AnalyzeIdentifier` (`LSA:14247`) handles `Self`, `super`, `local`, the innate macros and reserved operators before any lookup. Then `CScope::ResolveDefinition`, and with two or more definitions `FilterByPackageVisibility` (`LSA:14132`) drops those the package cannot see, and after stage AccessSpecifiers those that are not accessible from the scope. `ResolveIdentifierToDefinitions` (`LSA:12757`) drops aliases of one type, makes an overload set of functions, picks the one type among functions where a type is expected, and reports `ErrSemantic_AmbiguousIdentifier` for the rest. With one definition none of that runs.
- `ResolveIdentifierQuery(Project, TQueryHandle<FModuleParts> Scope, Name)` opens `LookupNameQuery` and outputs an `FResolvedIdentifier`: a kind (`Nothing`, `MoreThanOne`, `Declaration`, `BuiltIn`, `Submodule`) and the handle of that kind: the `FDeclaration`, the `FBuiltInDefinition`, or the submodule's `ModulePartsQuery` handle.
- It counts definitions, not candidates: two declarations of a name in one module are more than one.
- The key is the name, not the identifier's node: every use of a name in a scope shares one result, and with one definition Legacy's choice reads nothing of the use. [D] Choosing among several needs the using package and whether a type is expected; those become arguments, or a second query over this one, when that is built.
- `sema` prints a `resolve` line under the `lookup` lines of each name, with the resolve's content hash.
- Checked on Minimal: `int` resolves to `(/Verse.org/Verse:)int`, the `TypeAlias` in Legacy's Ast for `Base`; `public` to the built-in access level, which Legacy's Ast does not show. With `Other:int = 5` added to `Main.verse` both resolves keep their hashes and are not run again. With `public:int = 7` added, `public` is `more than one` and `int` is unchanged. The `Submodule` and `Nothing` kinds are not run: Minimal has neither.
- Left out, each with a TODO in the query: everything Legacy does with two or more definitions, the special names, and the glitch for an unknown identifier. Also what the lookup leaves out.

**Type expressions** [V, 2026-12-03]: `TypeExpressionQueries.h/.cpp`.

- How Legacy does it [V, read]: the `AnalyzeType` task of a data definition (`LSA:21430`) analyzes the value domain with `AnalyzeExpressionAst(.., WithResultIsUsedAsType)`, which replaces the identifier with a `CExprIdentifierTypeAlias` (`LSA:13924`), then asks `GetFunctionTypes` for the node's types. `MaybeFunctionTypes` (`LSA:23238`) takes the negative and positive type out of the node's `CTypeType`, takes the parameter and return type of a closed function, and otherwise constrains against `type` with flow types. An expression that is neither gets `ErrSemantic_ExpectedType`.
- A built-in alias has one type for both: `CreateGlobalTypeAlias` calls `InitType(Type, Type)` (`LegacySemanticProgram.cpp:850`). For `int` the pair is `int`, `int`.
- `TypeExpressionQuery(Project, TQueryHandle<FModuleParts> Scope, SAstNodeRef Expression)` outputs an `FTypeExpression`: a kind (`NotHandled`, `IsType`), the negative and positive type as `FType` handles, and for an identifier the `ResolveIdentifierQuery` handle of its name.
- Built: a plain identifier that resolves to a built-in type alias. The two types are the alias's `AliasType` handle.
- Built, version 5: the type formers `[]t`, `[k]v` and `?t`, and a call of `tuple` with one argument or a tuple of them. Each analyzes the expressions under it in the same query, and asks the type query of its kind once with their negative types and once with their positive types. If one of them is not handled or not a type, the whole expression is `NotHandled`.
- The callee `tuple` is a word from Legacy's reserved symbols. It is registered data, an `FTypeExpressionWords`, not a global.
- The key is the node, as an expression in type position is more than a name. The name's meaning is still shared: the query asks `ResolveIdentifierQuery` by name. Its output has no node in it, so it changes only when the type does.
- It is in a file of its own: `TypeQueries.h` is included by the built-in and lookup queries that this one opens.
- `MakeAstNodeRef(Ancestor, Node)` in `DesugarQueries.h` gives the ref of a node the caller has a pointer to, under a node it has the ref of. It finds the ancestor's place with `SAstTree::FindNodeIndex`, a binary search, and scans forward: a tree's nodes are in saved order, a node and then what is under it.
- `sema` prints, under the type of a data definition that has a value domain, a `value domain` line at the value domain's position: the positive type, the negative type and the alias, with the query's content hash.
- Checked on Minimal: `5:14  value domain: int  negative int  alias (/Verse.org/Verse:)int` (the line said `type expression` until the next section was built), where Legacy's Ast has `Identifier(5,14,5,17)` with `TypeAlias := (/Verse.org/Verse:)int`. With `Other:int = 5` added, and with `10` changed to `11`, the line keeps its hash; `Other`'s value domain has the same content hash, as its output is the same handles. [V, 2026-12-04] With an overlay, `Other:Base = 1` prints `value domain: not handled`: `Base` is a data definition, not a type.
- Compared with Legacy by `semacompare`: `ListFacts` writes the two types of the value domain's `CTypeType` and its alias. [V, 2026-12-04] In SemaCorpus every `value domain` line is `same`, with arrays, maps, options and tuples nested in each other, and `string` and `type` (`Main/DataDefinitions.verse`).
- Built, versions 7 to 11 [V, 2026-12-08/09]: an identifier that means a class, struct, interface, enum or type alias of the source (`DeclaredTypeQuery`, below) or a type variable of a function around the expression; `t->u`; `type{_(..)<effects>:t}` with named parameters, parameters that are functions, `<closed>` and type parameters of its own; `subtype(t)`, `castable_subtype(t)`, `concrete_subtype(t)`, `castable_concrete_subtype(t)`; `generator(t)`; the ranges `type{X:int where 0 <= X, X < 256}` and of floats; an instance of a parametric type, `c(int)`.
- [D, 2026-12-09] `AnalyzeTypeExpression(Context, Project, FTypeExpressionScope, Node, Result)` is the analysis, and `TypeExpressionQuery` is it for an expression of a module. The scope is the module, the node the running query is of, and the functions around the expression (`FFunctionScope`: their parameter names and type variables). A function's signature calls it inline for the types inside it, which see type variables the signature is still making. `DESIGN.md` 7 has the reasons.
- A query that calls it registers with `AddTypeExpressionAnalysis`, which adds the versions and word data of the shared code.
- Compared with Legacy in SemaCorpus: `Main/TypeForms.verse`, `Main/NominalTypes.verse`, `Main/Functions.verse` [V, 2026-12-09, each `same`].
- Left out, each with a TODO in the code: qualified identifiers and members, attributes on the identifier, a built-in class or a module as a type, `union`, `weak_map(k, v)` (a call of a built-in function whose result has flow types), `Inf` in a range, effects that exclude each other and the effect table before 31.00, a named function or a body in `type{}`, every `ErrSemantic_ExpectedType`, the checks of the formers (`ValidateNonAttributeType`, `ValidateMapKeyType`, square brackets), and of an instance: a parameter whose bound is not `type`, a named argument, an overloaded callee. The table of forms is `DESIGN.md` 11.

**Type of a data definition** [V, 2026-12-03]: `DataDefinitionQueries.h/.cpp`.

- How Legacy does it [V, read]: `AnalyzeDataDefinition` (`LSA:21292`) queues an `AnalyzeType` task at stage Type for a definition with a value domain (`LSA:21430`). It analyzes the value domain and takes its negative and positive type (`GetFunctionTypes`). In the plain branch (`LSA:21495`) `_NegativeType` is the negative type, and the positive type is the data member's type (`SetType`), the definition's `ResultType` and its element's `ResultType`.
- The other branches: `var` or `live` makes the member's types pointers to those types and the element's a reference; an externally writable persistent map has its negative value type made `false`; no value domain is `ErrSemantic_MutableMissingType` for `var` and `live`, `ErrSemantic_ExpectedType` in a class or other scope that is not a control scope (`LSA:21525-21538`), and inference from the initializer for a local. At module scope a definition with no value domain is a type alias and never gets here (`LSA:21028-21032`), so the query's branch for it is not reached by a module's declaration. An extension field `(Lhs).Name:t` is `ErrSemantic_Unimplemented` and makes no data member (`LSA:21296-21304`); the query gives it `NotHandled`.
- `DataDefinitionTypeQuery(Project, TQueryHandle<FDeclaration>)` outputs an `FDataDefinitionType`: a kind (`NotHandled`, `HasType`), the negative and positive type as `FType` handles, and the `TypeExpressionQuery` handle of the value domain.
- It is a query of its own keyed by the declaration's handle, not an inner handle of `FDeclaration`: `DeclarationQuery` is unchanged and still resolves no name. The project is an argument because a declaration does not hold it.
- It opens the declaration, finds the value domain in the Ast, and asks `TypeExpressionQuery` with the declaration's module as the scope.
- Built: a declaration of kind `Data` with a value domain that `TypeExpressionQuery` handles, not `var`, not `live`. Its types are the value domain's.
- `sema` prints under a data definition a `type` line with the query's content hash, the value domain's line under that, and then the `lookup` and `resolve` lines as before.
- Checked on Minimal: `type int  negative int` for `Base`, where Legacy's Ast has `ResultType := int` on the `CExprDataDefinition` and on its `Element`. Legacy's Ast does not print the member's negative type; `semacompare` compares it since (`_NegativeType`, see Comparison with Legacy).
- Checked with overlays: with `10` changed to `11` the line keeps its hash, 4 queries run and this one is reused after the check. With `Other:int = 5` added, `Base`'s line keeps its hash; `Other` is `int` too with another hash, as its output holds the handle of its own value domain. With `int` changed to `float` the line is `type float  negative float`, not compared with Legacy, which does not see the overlay. With `var` added it is `type: not handled`.
- Left out, each with a TODO in the query: `var` and `live` and their checks, the persistence map case, `ValidateNonAttributeType`, the value domain's effects, a definition with no value domain, the extension field error, data members of classes, and a value domain that is not handled or not a type, where Legacy's type is the unknown type.
- [V, 2026-12-08] Since then: the value domain may be any type expression that is handled, so classes, enums, type aliases, function types and instances; `var` gives the pointer types (`PointerTypeQuery`), with the element's reference type and `ValidateModuleScopedVarDef` as TODOs. `var` is not in the corpus: Legacy has no error only for a `weak_map`, which is not handled. `sema` prints `type structure` and `type identity` under the `type` line (`DESIGN.md`, appendix).

**Access level of a definition** [V, 2026-12-03]: `AccessLevelQueries.h/.cpp`.

- How Legacy does it [V, read]: the data definition's task at stage Attributes (`LSA:21696-21702`) analyzes the name's attributes and then the definition's (`AnalyzeNameAndDefAttributes`), and `GetAccessLevelFromAttributes` (`LSA:1732`) counts those of each access level class. One gives that level, none leaves the definition's level unset. `private` and `protected` outside a class are `ErrSemantic_InvalidAccessLevel` and then public; two or more are `ErrSemantic_AccessLevelConflict` or `ErrSemantic_DuplicateAccessLevel`.
- With no level set, `CDefinition::DerivedAccessLevel` (`LegacyDefinition.cpp:101`) gives the default of the scope of the definition's accessibility root. For a module that is `Internal` as soon as one part's package does not treat modules as implicit (`CModule::GetDefaultDefinitionAccessLevel`, `LegacySemanticProgram.cpp:93`).
- `DefinitionAccessLevelQuery(Project, TQueryHandle<FDeclaration>)` outputs an `FDefinitionAccessLevel`: a kind (`NotHandled`, `HasLevel`), the level, whether an attribute states it or it is the scope's default, and for a scoped level the `ModulePartsQuery` handles of the modules it names, each once, in the order written.
- It is one query for the stated and the default level. It opens the module's parts and their package settings only when no attribute states a level.
- It asks `ResolveIdentifierQuery` for each attribute's name and reads the level from the built-in definition.
- Built: a module's data definition whose attributes are at most one `<specifier>`: a built-in access level that is `public`, `internal` or `epic_internal`, or, since version 2, `scoped{..}` with one or more module paths (Legacy's `AnalyzeMacroCall_Scoped` and `ResolveScopedModulePaths`).
- For `scoped{..}` it asks `ModulePartsQuery` for each path and opens it to see that the module has parts. The macro's name is a word from Legacy's reserved symbols, registered data in an `FAccessLevelWords`.
- `sema` prints an `access` line under a data definition, after its type: `access public`, or `access internal  default`, with the query's content hash.
- Checked on Minimal: `access public` for `Base`, the same as Legacy's `DerivedAccessLevel` of the data member (`semacompare`, see Comparison with Legacy).
- [V, 2026-12-04] SemaCorpus, `Main/AccessLevels.verse`: `scoped{..}` with the module's own path, a submodule's, both, and one path twice. Each is `access scoped` and `same`. `sema` does not print the modules, so they are not compared with Legacy.
- Checked with overlays: with `10` changed to `11` the line keeps its hash and 4 queries run. With `Other:int = 5` added, `Base`'s line keeps its hash and `Other` is `access internal  default`. With `<public>` removed `Base` is `access internal  default`, with `<internal>` it is `access internal`; neither is compared with Legacy, which does not see the overlay. `<public><internal>` and `<private>` are `access: not handled`.
- Left out, each with a TODO in the query: the three glitches, in `scoped{..}` a module given by name, a path that is no module or is the module of a `module{}` definition, no modules at all, and the glitches of the macro's form, source-defined scoped levels, `@` attributes and every attribute that is not an access level (one makes the result `NotHandled`), qualified attributes, the `var` access level, every definition that is not a data definition, members of classes and the level of an overridden definition, the default of a module whose packages all have implicit modules, and the SOL-820 fields.
- [V, 2026-12-08] Since then, in SemaCorpus `Main/AccessLevels.verse`, each `same`: `scoped{Inner}` with a submodule by name, and a scoped access level defined in source (`main_scope := scoped{..}`), also one defined after its use.

**Value of a data definition** [V, 2026-12-04]: `DataDefinitionValueQuery` in `DataDefinitionQueries.h/.cpp`, `CExprNumber` in `Ast/Expression.h`.

- How Legacy does it [V, read]: the `AnalyzeValueExpression` task of a data definition (`LSA:21550`), at stage NonFunctionExpressions, analyzes the value and then applies the definition's type to it (`ApplyTypeToExpression`, `LSA:23748`), which wraps it in a `CExprInvokeType`.
- `AnalyzeNumberLiteral` (`LSA:12375`) reads the literal's text from its Vst node. An int goes through `ParseIntegerLiteralSourceText`, where a leading `0` is octal for a package below Verse version `NoOctalLiterals`. A float is analyzed only in the f64 format, with `strtod`. Both bounds of the literal's type are its value: `type{10}`, `type{1.500000}`.
- A `-` on a number literal is folded into the literal, and two of them fold away (`AnalyzeUnaryArithmetic`, `LSA:16855`). The range check knows the sign: the negative side has one more.
- [D, 2026-12-04] An int literal is limited to an int64, as in Legacy, whose `Integer` is `int64_t`. A Verse int is unbounded and the Verse VM has heap ints, but the compiler does not.
- The Ast has what the desugarer parses of the text (Ast format version 3). Of an int: the magnitude as a uint64, whether it overflowed, and whether legacy octal was used. Of a float: the format, the double, and whether it is out of range. The sign, the range check and the type are the analysis's. A query does not read the Vst.
- `DataDefinitionValueQuery(TQueryHandle<FDeclaration>)` outputs an `FDataDefinitionValue`: a kind (`NotHandled`, `NumberLiteral`), the int or float value, and the `FType` handle of the value's own type, from `IntTypeQuery` or `FloatTypeQuery`.
- It opens the declaration and the snippet of its node, and asks for the type. It has no `Project` argument: nothing it does yet needs a lookup.
- Built: a module's data definition, not `var`, not `live`, whose value is a number literal with any number of `-` in front.
- `sema` prints `number 10  type type{10}` under a data definition whose value is such a literal, at the literal's position, with the query's content hash. `ListFacts` writes the same from the `CExprNumber` inside the `CExprInvokeType`. A value that is not a number literal prints nothing on either side.
- Checked against Legacy on Minimal, each `same`: `0xA`; `010` (8, with Legacy's warning V2307) at Verse version 1; `010` (10) and `08` at Verse version 2; `1.5` and `2.5e3`; `-10`, `-0x10`, `-1.5`, `-0.0`, `-(-7)`, `- -8`, `- - -9`; `9223372036854775807`, `-9223372036854775808`, `4294967296` and `-4294967297`. All but the octal forms are in SemaCorpus, `Main/NumberLiterals.verse`.
- Checked with overlays of Minimal, where a clean `sema Main` ran 500 queries then (502 on 2026-12-04, the counts below not run again):

  | Edit | The `number` line | Other lines of `Base` | Queries run |
  |---|---|---|---|
  | `10` to `11` | `number 11  type type{11}`, hash changes | same hashes | 11 |
  | `10` to `-10` | `number -10  type type{-10}`, hash changes | same hashes | 11 |
  | `10` to `010` | `number 8  type type{8}`, hash changes | same hashes | 11 |
  | `10` to `0xA` | same hash | same hashes | 4 |
  | `int` to `float` | same hash | type and value domain change | 14 |
  | `Other:int = 5` added | same hash | same hashes | 21 |

  `0xA` is the same Ast content as `10`, so nothing after desugaring runs. The edit of the value domain does not reach the value: the query does not open the definition's type.
- Not run: `08` at Verse version 1, and a literal that is out of range, which is an error in Legacy.
- Left out, each with a TODO in the query: the definition's type applied to the value (the constraint and the `CExprInvokeType`), which is the next piece; `var` and `live`; every other expression, a `-` on one included; the value's effects, `ErrSemantic_ExpectedExternal` and `ValidateControlFlow`. The glitches of a number literal and of a definition with no value are reported since version 2 (see Glitches), and such a value has the kind `Error`.

**Glitches** [V, 2026-12-04]: `GlitchQueries.h/.cpp`.

- [D] Where they go, decided with Mike on 2026-12-04:
  - A query's glitches are an `FGlitchList` that is the metadata of its output handle (Mike's design). A handle has a second slot for metadata, with its own content hash, so a reader opens the result or the glitches and depends only on the one it opened. A query that reported nothing leaves the metadata empty.
  - Not a handle inside the output struct, which was built first: a glitch that appears or goes away then changes the result's hash, and a reader of the glitches has to open the result to find the list.
  - Not in the output struct itself: a reader of the result would run again for a changed message, and a root that is finalized early could not hold a list that is complete only at the end.
  - Not on the engine's `FQueryResult`: that is a second output beside handles, with its own saving and comparing, and a walk of the graph would miss a query that was asked for and never opened.
  - A glitch names its node, not a place in the text. An `FGlitch` has the diagnostic, the message, and the `SVstNodeRef` the Ast node carries, copied and not opened. Legacy's `SGlitchLocus(const CAstNode*)` is that node too (`LegacyGlitch.cpp:98`).
  - The query whose key names the node reports. A query shared by many uses, such as `ResolveIdentifierQuery` (scope and name), has no node: it says `Nothing` in its result and the query that asked reports.
  - A list reaches the root through the program's structure, not through which query used which. A snippet's collecting query asks for the analysis of each of its declarations, used or not. A query that reads the result of another definition does not pass on that definition's list, so a glitch is listed once.
  - A build with no change prints the glitches because the handles are still in the cache. Nothing is replayed.
  - The order is not Legacy's (stage, then task) and is not meant to be. `assert_semantic_error` may be relaxed for this compiler.
- The metadata slot in the engine (`QueryHandle.h`):
  - Its identity is `MakeMetadataIdentity` of the handle's. The session makes it with the handle, and it is one more handle entry: content hash, forward, what a query opened and the stale check have no rule of their own for it. A query's result records the content hash and forward of each (`MetadataContentHashes`, `MetadataForwards`).
  - Every finalize call fills in both slots:

    | Call | The value | The metadata |
    |---|---|---|
    | `Finalize(Value)`, `FinalizeBytes`, `FinalizeEmpty` | as before | empty |
    | `FinalizeWithMetadata(Value, Metadata)` | the value | the metadata |
    | `FinalizeForward(Target)` | forwards | empty: the target's is not passed on |
    | `FinalizeForwardWithMetadata(Target)` | forwards | forwards to the target's |
    | `FinalizeForwardWithMetadata(Target, Metadata)` | forwards | the metadata, in place of the target's |

  - `Handle.GetMetadataHandle<T>()` gives the metadata's handle and reads nothing. The reader opens it or stores it. `T` is checked when the handle is read, as for every typed handle: `Get()` asserts, with both type names, unless `T` is the type the value was finalized as or a declared base of it. A derived struct declares its base with `using Super = FBase;`, and a handle of it does not convert to a handle of a base it does not declare. [V, 2026-12-07] A `TQueryHandle<FGlitchList>` given a declaration's identity stopped the host with `holds FDeclaration and was read as FGlitchList`; the read was then removed.
  - A forward of the value says the result is the same as the target's. Passing glitches on is a separate choice: only for syntax inside the query's own node.
  - Checked with a query that was then removed, forwarding to the value of a data definition in each of the three ways: no metadata, the target's list (none once the literal is not octal), its own list. Each read the value through the forward, also after the target was reused without running.
- `ReportGlitch(List, Node, Id, Message)` adds a glitch; with no message it has the diagnostic's own text. `FinalizeWithGlitches(Handle, Value, List)` finalizes with the list as the metadata, or with none for an empty list.
- A message that is the diagnostic's own text is left empty, and `MakeGlitch` in `GlitchRecord.cpp` fills it in for the host. A query does not read Legacy's diagnostic table, which is a global.
- `DataDefinitionValueQuery` (version 2) reports, as `AnalyzeNumberLiteral` (`LSA:12375`) and `AnalyzeDataDefinition` (`LSA:21669`):

  | Diagnostic | On | When |
  |---|---|---|
  | `WarnSemantic_DeprecatedOctalLiteral` | the literal | an octal int, before the range check |
  | `ErrSemantic_IntegerLiteralOutOfRange` | the literal | an int outside int64, the sign counted |
  | `ErrSemantic_Unsupported` | the literal | a float of format f16 or f32 |
  | `ErrSemantic_FloatLiteralOutOfRange` | the literal | an f64 float that overflows |
  | `ErrSemantic_MissingValueInitializer` | the definition | no value |

  Legacy's other message of `ErrSemantic_Unsupported`, for a rational literal, is not reached: the parser gives every float literal a format (`LegacyParserPass.cpp:438-488`). The query asserts that.
- `SnippetGlitchesQuery(TQueryHandle<FDesugaredSnippet>, TLazyQueryHandle<FModuleParts>)` outputs the snippet's glitches as `FGlitchRecord`s with path and range: those of `FDesugaredSnippet::Glitches` (parse, filter, desugar), then those of the value of each data definition, in source order. It opens the snippet, its declarations, each declaration and the metadata of each data definition's value, not the value. It opens the Vst only for a list that is not empty.
- `sema` prints a line per glitch after a snippet's declarations, with the content hash of the snippet's glitches: `5:20  glitch 2307 to 5:23  <text>`. `semacompare` has Legacy's side: the glitches the last `legacybuild` reported in the package's snippets (`MakeGlitchFact`).
- Checked on Minimal with `Base<public>:int = 010` and `"verseVersion": 1` on the package: `legacybuild` has 0 errors and 1 warning, and `semacompare Main` is 7 of 7, the glitch `same` in code, range and text. A clean `sema Main` runs 503 queries.
- Checked with overlays, in one process:

  | Edit | The glitch line | `number` line | Queries run |
  |---|---|---|---|
  | none, `sema Main` again | same hash | same hash | 0 |
  | an empty line above `Base` | `6:20 .. to 6:23`, hash changes | same hash | 5 |
  | `Other:int = 5` added below | same hash | same hash | 22 |
  | `010` to `011` | same hash | `number 9`, hash changes | 16 |
  | `010` to `10` | no line | `number 10`, hash changes | 12 |
  | `010` to `8` | no line | same hash | 11 |
  | `Other:int = 017` added below | two lines, hash changes | same hash | 21 |

  With the empty line the value is reused after the check: only the snippet's query reads a position. With `8` the value has the hash it had with `010`: the glitch is not part of it.
- Checked on Minimal with a definition for each glitch [V, 2026-12-04]: `TooBig:int = 9223372036854775808`, `TooSmall:int = -9223372036854775809`, an int that overflows 64 bits, an octal one that does, `F32:float = 1.0f32`, `F16:float = 2f16`, `Huge:float = 1.0e999`, `NoValue:int`, and `Edge:int = -9223372036854775808`, which has none. `legacybuild` has 8 errors and 1 warning, and `semacompare Main` is 68 of 68 with no `queries only` line, each glitch `same` in code, range and text. A second `sema Main` runs 0 queries and prints the 9 glitches.
- A value the query reports an error of has the kind `Error`, apart from `NotHandled`, which is a form that is not analyzed yet. A definition with no value has it too. A reader of the result reports nothing more of such a value. Legacy has a `CExprError` in place of the literal. `sema` prints `value: error` at the literal, and `semacompare` has the same line for a `CExprError` that is the value of a data definition: the 7 on Minimal are `same`.
- SemaCorpus [V, 2026-12-04]: 418 of 418, no glitch. A clean `sema Main` runs 1141 queries, 54 more than before: the 4 snippet queries, and the value of the 50 data definitions whose value is not a number literal, which `sema` did not ask for.
- Left out:
  - every glitch of another query, each still a TODO there;
  - the glitches of parsing, filtering and desugaring, which are still `FGlitchRecord`s inside `FParsedSnippet` and `FDesugaredSnippet`. `FilterSnippetQuery` forwards to the parsed snippet with `FinalizeForward`, which is right while they are inside the struct. Once they are metadata it has to pass them on, and it needs to know of errors without opening the list;
  - the list of a sub-query for syntax inside a query's own node: `FGlitchList` has no handles of other lists yet, as no query that reports has such a sub-query;
  - the type and access level of a data definition, which have no list and which the snippet's query does not ask for, and every other kind of declaration;
  - the package and project levels above a snippet, and so a root for a build;
  - a glitch on something that is not syntax, such as two definitions of one name in a module;
  - `FDesugaredSnippet::Glitches` still has rows and columns inside the snippet's content;
  - the corpus has no glitch: an octal literal needs a package at Verse version 1, and an error cannot be in it while a passing run needs `legacybuild` with 0 errors.

**Type declarations** [V, 2026-12-08]: `DeclaredTypeQuery` in `TypeDeclarationQueries.h/.cpp`.

- How Legacy does it [V, read]: `AnalyzeDefinition` and `AnalyzeTypeDefinition` choose at module scope between a class, struct or interface (`AnalyzeMacroCall_Class`, `CScope::CreateClass`), an enum, and a type alias (`AnalyzeTypeAlias`, whose `Deferred_Type` task analyzes what it names). A use of the name in type position gets the definition's type type (`CClass::GetTypeType`, `CTypeAlias::GetTypeType`).
- `DeclaredTypeQuery(Project, TQueryHandle<FDeclaration>)` outputs an `FDeclaredType`: a kind (`NotHandled`, `IsType`) and the negative and positive type. Of a class: `ClassTypeQuery` of the declaration, negative and positive. Of an enum: the enumeration, twice. Of a type alias: `AliasTypeQuery` of each of the two types `TypeExpressionQuery` gives for what it names, which is one handle if the two are one (`CTypeAlias::InitType`).
- It does not read the body of a class or enum, so its output changes only when the type does.
- [V, 2026-12-09] The clauses of the macro are checked as `AnalyzeMacroCall_Class` (`m1m2`) and `AnalyzeMacroCall_Enum` (`m1`) check them, with `ValidateMacroForm` (`LSA:4539`, in `DeclarationQueries.cpp`). A form it rejects is not handled: Legacy makes no class or enum, and a use of the name is "Unknown identifier". The glitches are a TODO. Checked on Minimal: with `e := enum(x){a}` and `F(X:e):void`, Legacy has V3559 and V3506 and `F` is `signature: not handled`; `g := enum{a}` beside it is `g->void`. `scoped{..}` and `type{..}` use the same function.
- [D, agent's choice, to review] A type alias that names itself, directly or through other aliases, would make the query wait for its own output, which the engine asserts on. `ProjectTypeDependenciesQuery` finds the rings among type aliases and function signatures, and a use of one member of a ring in another is of the unknown type, as Legacy's error node. Legacy also reports "The type of type alias `a` depends on itself.", which is not reported yet. `DESIGN.md` 10 has the hazards.
- `sema` prints nothing under a class, enum or alias declaration. They are compared through the data definitions and functions that name them: SemaCorpus `Main/NominalTypes.verse`, `Main/Inner/NominalTypesInner.verse`.
- Left out, each with a TODO in the query: the constraints of the type type (castable, concrete), `union`, `scoped` and `module` as a type, a `castable_subtype` family or `generator` call with no value domain, `var`, `(Lhs).Name` or a value domain on a type definition, the cycle's error, and a parametric type, which is a function (below).

**Function signatures** [V, 2026-12-09]: `FunctionSignatureQuery` in `FunctionSignatureQueries.h/.cpp`.

- How Legacy does it [V, read]: `AnalyzeFunctionDefinition` makes the `CFunction` and the definitions of its parameters (`AddParamDefinitionsFromExpression`), and its type task analyzes the type variables of each `where` (`AnalyzeImplicitParam`), the parameters (`AnalyzeParamExpression`, `AnalyzeParam`) and the return type, and sets `_Signature` and `_NegativeType`. The function of a `type{_(:t):u}` goes through the same code.
- `FunctionSignatureQuery(Project, TQueryHandle<FDeclaration>)` outputs an `FFunctionSignature`: a kind (`NotHandled`, `HasSignature`), the negative and positive function type, the parameters as Legacy's data definitions in the order it makes them (name, both types, named, has a default, the type variable of an explicit type parameter), the extension accessor kind, and whether it is a constructor or a parametric type.
- `AnalyzeFunctionSignature` is the one analysis, called by the query for a declaration and by `AnalyzeFunctionType` for the function of a `type{..}`. It analyzes the types inside the signature inline with `AnalyzeTypeExpression` and the function's own scope.
- A type variable is a handle the running query makes, keyed by the node id of the function's definition and the variable's name. An explicit type parameter `t:type` has two, as in Legacy, and its data definition gets a generated name (`GenerateUnnamedParamName`), as a parameter with no name does.
- The bounds of a `where` variable are flow types in Legacy. The query stores what has flowed into each at the end of signature analysis, computed by the same steps in the same order: a use before the `where` meets the negative bound with `type(false, any)` (the Type case of `MatchImpl`, bound not yet known), then the declared type is met and joined in (`MergeNegativeChild`, `MergePositiveChild`). That is why `X:t where t:type` has an unaliased negative bound and an aliased positive one. A body cannot change them: after signature analysis `MatchImpl` reads the bound, not the flow type.
- Of the body it reads whether it is a `class`, `struct` or `interface` macro, and nothing else.
- `sema` prints, under a function, `signature <type>  negative <type>` with the query's content hash, and `semacompare` has that, `signature structure`, a `param` line per parameter, and `extension method`, `constructor`, `parametric type` (`DESIGN.md`, appendix, Facts 6). On the Legacy side a flow type in these facts is dumped as its child.
- Compared with Legacy [V, 2026-12-09]: SemaCorpus `Main/Functions.verse`, 87 functions, each fact `same`. `Verse/Verse` has 120 module-scope functions; 115 are `same` on every fact and 5 are `signature: not handled`: four `c() := c(tuple())`, whose return type comes from the body, and one whose return type calls an overloaded function.
- Not checked with overlays: which edits rerun the query and which change its output. To do before this is called reviewed (`DoSemaWork.md`, "Evidence to ask for").
- Left out, each with a TODO: a function with no return type that is not a parametric type, and a constructor (return types are flow types the body flows into); `where` variables whose bounds name each other or name an explicit type parameter; a qualified function, `var F()`, square brackets; attributes and qualifiers on parameters; default values; the function's access level and attributes; every glitch; functions in classes.

**Parametric types and instances** [V, 2026-12-09]: in `FunctionSignatureQueries.cpp` and `AnalyzeParametricTypeInstance` in `TypeExpressionQueries.cpp`.

- How Legacy does it [V, read]: `c(t:type) := class{..}` is a function with `_bIsParametricTypeScope`; `AnalyzeClass` gives its class identity substitutions of the function's type variables and the name `c(t)` (`GetFunctionBodyMacroName`). A use `c(int)` is an invocation whose callee's type is instantiated (`SemanticTypeUtils::Instantiate`): each type variable gets two flow types, and the argument flows into them as it is constrained to the parameter type.
- The function's signature: negative return type `any`, positive return type the type type of the class with no constraints, default effects `ParametricTypeDefault`. The class is `ClassTypeQuery` of the function's declaration with identity substitutions. Its `FTypeDefinition` has the class's own name, `ClassName`, from `GetFunctionBodyMacroName` (`LSA:9508`: the name of each parameter's type variable, else of the parameter), so it is qualified `(/Path/c:)c(t)` as Legacy's. The name is part of the class's identity: renaming `t` makes another handle, as Legacy's class gets another name. An instance's class has the name too.
- An instance in type position is `ClassTypeQuery(declaration, bNegative, substitutions)`, the entry of `t` being the argument's negative and positive type. Built for parameters whose bound is `type`. `AsCode` prints `c(int)`.
- The entry of the second variable of each type parameter depends on function bodies in Legacy. Both sides leave it out of the dump (`DESIGN.md` 2.5).
- [D, agent's choice, to review] An instance whose callee is in a ring with the definition being analyzed (`TypeDependenciesQuery`) is of the unknown type and `FunctionSignatureQuery` is not asked for: signatures that name each other asserted in the engine. `DESIGN.md` 10.
- A body whose `class` macro `ValidateMacroForm` rejects is not handled, as in `AnalyzeMacroCall_Class`.
- Compared with Legacy [V, 2026-12-09]: SemaCorpus `Main/Functions.verse`, "Parametric types" and "Instances of parametric types", each `same`.
- Left out, each with a TODO: an instance of a parameter whose bound is not `type` (needs a real meet and `Substitute`), a named argument, an overloaded callee, the wrong number of arguments, a parametric function with other parameters or with none, and `where` on one.

**Comparison with Legacy** [V, 2026-12-03]: `FLegacyBuild::ListFacts` in `LegacyBuild.h/.cpp`, `semacompare` in the host.

- `ListFacts(Package)` walks the Ast the Legacy analyzer left of a package, through its directory modules to each snippet, and for each top-level `CExprDataDefinition` lists what its `CDataDefinition` has, each fact in the text `sema` prints: kind and name, qualified name, `GetType` and `_NegativeType`, the two types of the value domain's `CTypeType` and its alias, `DerivedAccessLevel` with `default` if `SelfAccessLevel` is not set, and for a value that is a number literal its value and type.
- A fact is an `FSemaFact`: snippet path, row, column, text. `sema` records one for each line it prints under a data definition, and one for the qualified name, which it does not print there.
- `semacompare <package>` runs `sema`, sorts both lists and prints each fact as `same`, `legacy only` or `queries only`, then the count. It needs a `legacybuild` first, and does not change the host's exit code.
- Run, 2026-12-04: Minimal's `Main` 6 of 6. Incremental.A's `Lib` 18 of 18 (three definitions, one in a submodule), `App` and the two Solaris packages have no top-level data definition. `Verse/Verse` 7 of 11: `SecondsSinceEpochClock` has a class as its type, and it and `PiFloat` have an attribute that is not an access level, so the queries print `not handled` where Legacy has `type clock  negative clock` and `access public`.
- The access level of `Base` is now run on both sides, where it was read from Legacy's code.
- `TestProjects/SemaCorpus` [V, 2026-12-04]: 78 data definitions. 58 in `Main/DataDefinitions.verse`: `<public>`, `<internal>` and no access level; `int`, `float`, `logic`, `char`, `char32`, `rational`, `any`, `comparable` and `void` as the value domain; arrays, maps, `string` and `type`, options and tuples as the value domain, nested in each other. 4 in `Main/AccessLevels.verse`: `scoped{..}` with module paths. 14 in `Main/NumberLiterals.verse`: int and float literals as the value, with and without `-`. 2 in the directory submodule `Main/Inner`. `legacybuild` has 0 errors and `semacompare Main` is 418 of 418. A clean `sema Main` runs 1087 queries.
- `TestProjects/SemaCorpus` [V, 2026-12-09]: 260 data definitions and 92 functions in 8 files (`DoSemaWork.md`, "Baseline"). `legacybuild` has 0 errors and `semacompare Main` is 2372 of 2372. `semacompare Verse/Verse` is 1239 of 1252 with 7 `queries only` lines, each `not handled`: 5 signatures (above) and the access level of 2 data definitions with `@` attributes. A clean `semacompare Main` runs 4724 queries.
- `ListFacts` also lists, since 2026-12-08: `type structure` and `type identity` of a data definition, the facts of a top-level function definition, and the structure of built-in types and signatures.
- The "`10` changed to `11`" checks of 2026-12-03 in the sections above ran 4 queries: the value of a number literal was not in the Ast then, so the desugared snippet's content was the same and the edit ended there. It is in the Ast now, the edit runs 11 queries, and the type and access lines still keep their hashes (the table under Value of a data definition).
- Left out: every definition that is not a top-level data definition or function, module member lists (no walk over `CModule`), and lookups (Legacy keeps no record of one). Glitches are compared since 2026-12-04, see Glitches.

Legacy's Ast for `Base` shows `int` resolved to the alias `(/Verse.org/Verse:)int`, the literal typed `type{10}` inside a `CExprInvokeType` to `int`, and no trace of `<public>`, which lives on the data definition object.

## Testing and migration

Added 2026-12-02. `VTSC` is `Engine/Source/Programs/VerseTestScriptCmd/Private/VerseTestScriptCmd.cpp` (10,479 lines, the mainline test runner).

### What exists today

- **The Legacy copy runs.** The host's `build` command calls `SemanticBuildQuery`, which runs `CProgramBuildManager::BuildProject` of the copy with `_bSemanticAnalysisOnly` (`SemanticQueries.cpp`). On `TestProjects/Basic`: 46 source files, 0 errors, exit code 0 [V, run 2026-12-02].
- **Nothing after semantic analysis runs in the host.** Its toolchain is given a parser and a semantic analyzer only (`VerseTestIncremental.cpp:325-326`); the copy has the IR generator's source but no assembler [V].
- **The analyzed program stays in memory** after the build, in the build manager's `CSemanticProgram` [V].
- **Hooks that need no change to Legacy** [V, not yet exercised in the host]:
  - `IIntraSemAnalysisInjection` is called after each of the three passes (Types, Attributes, Code) with the program (`Legacy/Toolchain/LegacyToolchain.cpp:697-709`).
  - `IPostSemAnalysisInjection` is called once after all three (`:726`).
  - A host adds either per build through `SBuildContext::_AddedInjections`.
- **Printers already in the copy** [V, neither is called by the host]:
  - `PrintAst(Program, Node)` (`Legacy/Semantics/LegacyAstPrinter.cpp`): per node its class, result type, `CanFail`, invoke time, immediates, resolved definitions by qualified name, Vst position.
  - `DigestGenerator::Generate(.., bIncludeInternalDefinitions, bIncludeEpicInternalDefinitions, ..)` (`Legacy/SemanticAnalyzer/DigestGenerator.h`): a package's interface as Verse text with resolved types.

### Check 1: a query against Legacy [D]

Each query gets a text form of its output, one line per fact. Legacy prints the same facts. A step passes when the two sorted lists are identical for every project of the corpus.

- **Join key: source position** (snippet path, row, column). Both sides read the same Vst from the parse and filter queries, so positions agree exactly. A definition's identity in the new design (snippet Ast handle + node index) maps to one Vst node. Qualified name is a second key.
- **Three ways to get the Legacy side**, cheapest first:
  1. *End-state walker*: host code that walks modules and `CScope::GetDefinitions()` after the build. No Legacy edit. Covers every fact that survives to the end.
  2. *Per-pass injection*: the same walker run after Types or Attributes, for facts whose legacy value changes later (problem 3 above).
  3. *Record call inside Legacy*: one line in the function being replaced that writes (key, result) to a sink. For answers that are not kept: each name lookup, the `castable_subtype` decision, what `RunDefinitionTask` forced.
- **By step:**

  | Step | Fact, one line each | Legacy side |
  |---|---|---|
  | Declarations of a snippet | position, name, kind, `var`/`live` | walker |
  | Module member list | module path, member names | walker over `CModule` |
  | Name lookup | scope, name, candidates | record call in the lookup |
  | Supertypes, signature, access, attributes, override link | definition position, detail, value (types as `AsCode()`) | walker; digest text as a coarse whole-package check |
  | Bodies | typed tree in the `PrintAst` format | `PrintAst` per function |
  | Diagnostics | code, position, message | `FBuildRecord::Glitches`, already there |

- **Differences have to be listed, not tolerated.** Expected sources: diagnostic order, and the order-dependent decisions of problem 4 where the new rule is order-free. Each accepted difference gets an entry here with the test case that shows it.

### Check 2: incremental against clean [D]

Check 1 says a query computes the right thing. It does not say the query is run again when it should be. For each corpus project and each edit, the outputs after an incremental build must equal the outputs of a clean build by the new compiler. This check does not need Legacy and stays after Legacy is gone. `TestProjects/Basic.edit1` and the content hash the build prints are the start of it.

### The `.versetest` runner

Direction from Mike (2026-12-02): **VerseTestScriptCmd will be cloned and made to work on top of the query system**, because it is the primary way the production compiler is tested. Code generation is not available for a while, so the clone first handles the test macros and the asserts that need only static analysis, as the legacy runner does. When to clone it is not decided.

What the mainline runner does [V unless marked]:

- 938 `.versetest` files under `VerseTestScriptCmd/Tests` (304 of them in `Bugs`). Counted by macro: 4,224 `assert_semantic_error`, 377 `assert_syntax_error`, 242 `assert_runtime_error`, 50 `incremental_compilation`.
- The runner is a Vst filter. `CTestScriptVstFilter::Filter` (`VTSC:7704`) acts on snippets whose path ends in `.versetest`, adds a `__TestScript` module to the snippet, and processes the macros.
- Macros it knows (`VTSC:1937-1954` and the `MacroName ==` sites): `vpackage`, `vmodule`, `snippet`, `script`, `toggle_compile_features`, `incremental_compilation`, and the asserts `assert`, `assert_valid`, `assert_valid_syntax`, `assert_syntax_error`, `assert_semantic_error`, `assert_ir_error`, `assert_link_error`, `assert_link_valid`, `assert_roundtrip`, `assert_auto_qualification`, `assert_digest_generated`, `assert_used_assets`, `assert_persistence_snapshot`, `assert_exported_metadata`, `assert_fingerprint_determinism`, `assert_runtime_error`, `assert_success_or_runtime_error`, `assert_bytecode`.
- A static assert builds its own small project: `AnalyzeAssertValidOrInvalid` (`VTSC:2326`) makes a new `CProgramBuildManager` and a Vst `Project` from the macro's clause, and compiles it up to the stage the assert names.
- `assert_semantic_error(codes)` passes when the build reports **exactly those reference codes, in that order** (`ProcessAssertBuildError`, `VTSC:2690-2786`: same count, then code by code). Nothing sorts the glitches first; `CDiagnostics::GetGlitches` returns them as appended.
- `Tests/Incremental` has 16 files written as phases: `vpackage` contents, `build_packages{}`, `expected_rebuild_set`. They test the existing package-level incremental build.

The copy in this host, on the Legacy compiler [V]:

- `Private/TestScript/LegacyVerseTestScriptCmd.cpp` is the mainline file, branched with `p4 integ` and written by `Scripts/GenerateLegacyTestScript.py`. Everything that needs code generation, the Verse runtime or the engine is inside `#if VERSE_TEST_SCRIPT_RUNTIME` (defined 0 at the top), so it is still there to turn back on. The hand-written parts are `LegacyTestScriptStandIns.inl` and `LegacyTestScriptHost.inl` next to it.
- Host commands: `open VerseTestScript`, then `test <file or directory>`. `TestProjects/VerseTestScript` names the five packages the tests compile against, in place: VerseNative, VersePredicts, Verse, VerseRestricted and the runner's own `Verse` folder. The 12 framework packages are left out, as mainline does without `-framework`.
- Runs: `assert_valid` (through the IR generator, as mainline), `assert_auto_qualification`, `assert_valid_syntax`, `assert_syntax_error`, `assert_semantic_error`, `assert_ir_error`, `assert_roundtrip`. The body of each file and the methods made from `assert`, `assert_runtime_error` and the like are analyzed, not executed.
- Not run, counted as such: the link asserts, `assert_digest_generated`, `assert_used_assets`, `assert_persistence_snapshot`, `assert_exported_metadata`, `incremental_compilation`, `assert_fingerprint_determinism`, and anything under `toggle_compile_features` with `ExportMetadata`.
- 2026-12-03, with the compiler copy and the runner copy level with mainline at CL 61281399 (runner revision 96): all 941 files pass in about 90 seconds. The mainline runner on the same files also has no errors.

  | Command | Mainline | Host |
  |---|---|---|
  | `assert_valid` | 1,980 | 1,976 |
  | `assert_valid_syntax` | 453 | 453 |
  | `assert_syntax_error` | 337 | 337 |
  | `assert_semantic_error` | 3,977 | 3,971 |
  | `assert_ir_error` | 27 | 27 |
  | `assert_roundtrip` | 384 | 384 |

  The 4 and 6 missing are the asserts under `toggle_compile_features` with `ExportMetadata`. The host also analyzed 7,733 evaluation asserts without executing them and counted 258 commands as not run.
- The table is from when the host was built for BPVM. It now targets the Verse VM only [V, 2026-12-03]: `bUseVerseBPVM = false` in the target, and `LegacyTestScriptHost.inl` turns `verse.EnableUnions` on as the mainline Verse VM runner does. All 941 files pass: 2,080 `assert_valid`, 453, 337, 4,163 `assert_semantic_error`, 0 `assert_ir_error` (all 27 are inside `bp_vm_only{}` or `verse_vm_todo{}`), 383 `assert_roundtrip`. Not yet compared with the counts of `VerseTestScriptCmdVM`.
- Both copies go stale on a sync. `LegacyMaintenance.md` has the steps and the two scripts that bring them level.

The parser asserts through the queries [V, 2026-12-03]:

- `test -parse <path>` runs the Legacy runner with the build ended before semantic analysis. Only `assert_valid_syntax`, `assert_syntax_error` and `assert_roundtrip` run; the other asserts are counted as not run.
- `Private/TestScript/TestScriptQueries.cpp` has the query side. `TestScriptQuery(Path)` reads and parses a script (`ParseSnippetQuery`, then `FilterSnippetQuery` as the script's package is not user code) and runs the same three asserts. `TestAssertTextQuery(ClauseRef)` outputs the string literals of an assert as bytes, which go to `ParseSnippetQuery` as its text handle. A roundtrip prints a clone of the clause from its member's handle.
- Both runners record an `FTestAssertResult` per assert: macro, position, passed, the glitches with message and range, and the printed text of a roundtrip. `testcompare <path>` runs both and lists each assert where the records differ, and scripts whose own glitches differ.
- On the 941 files: 453 + 337 + 383 = 1,173 asserts on each side, 0 differences. `testcompare` on all of them takes about 36 seconds.
- Not on the query side: asserts inside `toggle_compile_features` (no file has a parser assert there), the locus validation the Legacy runner applies to every parsed snippet, and the errors it reports for a malformed test macro.
- The target VM matters to a script: `Roundtrip/KnownBugs.versetest` has an assert inside `bp_vm_only{}`. Both sides target the Verse VM, with no switch: the Legacy copy is compiled for it and `TestScriptQuery` filters for it.

The semantic asserts through the queries [V, 2026-12-04]:

- `testcompare -sema <path>` runs the Legacy runner through semantic analysis and has `TestScriptQuery` run each `assert_semantic_error` too. It is given the open project's `FDesugaredProject` as the environment.
- `TestSemanticAssertQuery(Script, MacroIndex, Environment, bDependsOnLibrary)` does what `AnalyzeAssertValidOrInvalid` of the Legacy runner does (`VTSC:2382`). It copies the body clause into a snippet at the script's path, desugars it, and makes by hand the module, package, compilation unit and project around it: `InvalidPackage` at `/Verse.org/VerseTests`, newest Verse version, depending on `Solaris/VerseNative`, or on every package of the environment for `<depends_on_library>`. Its output is `SnippetGlitchesQuery` of the snippet, forwarded.
- An assert passes if its codes are the expected ones in any order (Legacy compares them in reported order). `testcompare` counts it only if the glitches are also Legacy's, in any order.
- Not run: a body with a `vpackage`, `vmodule`, `snippet` or `script` macro, which the Legacy runner makes packages and modules of (`ProcessTopLevelModules`, `VTSC:2190`), and asserts inside `toggle_compile_features`.
- On the 946 files: 22 of 4179 pass, 863 are not run, in about 100 seconds and 33130 queries. No query asserted on any body. Of the 22, three have a glitch of `DataDefinitionValueQuery` and 19 one of the desugarer.
- `assert_valid` is left out on purpose: with nothing reported for code that is not analyzed yet, it would pass.

What follows for the clone [D]:

- Static asserts (`assert_valid`, `assert_valid_syntax`, `assert_syntax_error`, `assert_semantic_error`) need no code generation and are the bulk of the cases. They can run as soon as the clone builds projects through the queries.
- Asserts that evaluate code (`assert`, `assert_runtime_error`, `assert_bytecode`, link asserts) wait for code generation.
- Until the clone exists, the static cases are also the best corpus for check 1: each is a small project, and the error cases are where diagnostics differ first.
- The body of a `.versetest` outside the asserts is ordinary Verse that has to analyze cleanly.

### Order of migration [D]

1. New queries run beside Legacy and are only compared (check 1). Legacy still produces the build result.
2. First consumer of query output: the digest generator, which reads declarations, signatures and attributes but not bodies. Target: digest text from queries identical to Legacy's.
3. When the queries cover what the IR generator reads, the IR generator is converted, the Legacy analyzer is deleted, and the fact lists of check 1 are kept as expected-output files.

Not decided: where the comparison is driven from (a host command that lives as long as Legacy, or something else), and whether record calls may be added to the Legacy copy.

## Open questions

- ~~Do tests or hosts depend on glitch order?~~ Yes [V]: `assert_semantic_error` compares reference codes in reported order, 582 of its uses list more than one code, and in 393 of those the codes are not all the same, so their order is checked. A query-based analyzer needs a defined order for diagnostics (by position, or by the order of the queries that assemble them) that reproduces these. Decided 2026-12-04 (Mike): Legacy's order is not mirrored, as that may not be possible without significant work, and `assert_semantic_error` may be relaxed for this compiler. Revisit once glitches work.
- Which of the stage-dependent answers (problem 3) are visible in programs that compile, and which only in error cases?
- Is symbol interning still per-snippet name lists, or does it move behind a handle now that the analyzer is the consumer?
