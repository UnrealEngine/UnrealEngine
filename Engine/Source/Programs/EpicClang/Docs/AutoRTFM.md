# AutoRTFM Compiler Design

Last updated: 2026-07-27

This document describes the Clang and LLVM modifications that implement AutoRTFM's
compiler instrumentation. For a user-facing overview of AutoRTFM (open/closed code,
committing, aborting, hazards, etc.), see
`Engine/Source/Runtime/AutoRTFM/Documentation/README.md`.

For the EpicClang toolchain itself (what it is, how `build.go` builds, patches,
tests, and deploys it, the host/target matrix, and the out-of-tree source
convention), see [EpicClang.md](EpicClang.md).

EpicTSAN, a separate memory-instrumentation feature hosted by the same compiler
toolchain, is documented in [EpicTSAN.md](EpicTSAN.md).

## Table of Contents

- [AutoRTFM Compiler Design](#autortfm-compiler-design)
  - [Table of Contents](#table-of-contents)
  - [Overview](#overview)
  - [Compilation Model](#compilation-model)
  - [Clang Frontend Changes](#clang-frontend-changes)
    - [Driver and Language Options](#driver-and-language-options)
    - [Attributes](#attributes)
    - [Compile-Time Intrinsics](#compile-time-intrinsics)
    - [CodeGen Integration](#codegen-integration)
    - [Mode Region Markers](#mode-region-markers)
    - [Clangd IDE Integration](#clangd-ide-integration)
  - [LLVM IR Changes](#llvm-ir-changes)
    - [Function Attribute](#function-attribute)
    - [Calling Convention](#calling-convention)
    - [Bitcode Serialization](#bitcode-serialization)
    - [Other IR Changes](#other-ir-changes)
  - [LLVM Passes](#llvm-passes)
    - [EarlyPass](#earlypass)
      - [1. External Mapping Registration (`RegisterExternalMappings`)](#1-external-mapping-registration-registerexternalmappings)
      - [2. Sanitizer Calls (`EmitSanitizerCalls`)](#2-sanitizer-calls-emitsanitizercalls)
    - [InstrumentationPass](#instrumentationpass)
      - [1. External Mapping Registration](#1-external-mapping-registration)
      - [2. Function Cloning (`CloneFunctions`)](#2-function-cloning-clonefunctions)
      - [3. Post-Processing AutoRTFM Runtime Calls (`PostProcessAutoRTFMCalls`)](#3-post-processing-autortfm-runtime-calls-postprocessautortfmcalls)
      - [4. Closed Instrumentation (`ClosedInstrumentationVisitor`)](#4-closed-instrumentation-closedinstrumentationvisitor)
      - [5. Function Lookup Generation](#5-function-lookup-generation)
      - [6. Redundant Store Recording Elimination](#6-redundant-store-recording-elimination)
      - [7. Redundant Lookup Elimination](#7-redundant-lookup-elimination)
      - [8. Magic Prefix Data (`ApplyMagicConstant`)](#8-magic-prefix-data-applymagicconstant)
      - [9. ICF Defeat (`DefeatTheDreadedICF`)](#9-icf-defeat-defeatthedreadedicf)
      - [10. Global Constructor Injection](#10-global-constructor-injection)
      - [11. Open Sanitizer (`OpenSanitizerVisitor`)](#11-open-sanitizer-opensanitizervisitor)
  - [Out-of-Tree Sources](#out-of-tree-sources)
  - [Naming Conventions](#naming-conventions)
  - [Platform Differences](#platform-differences)
  - [Command-Line Options (LLVM Pass)](#command-line-options-llvm-pass)

---

## Overview

AutoRTFM compiles every function twice: an uninstrumented "open" form (normal code)
and an instrumented "closed" form (transactional code). The closed form records all
heap writes so they can be rolled back, redirects function pointers to their closed
equivalents, and replaces certain operations (malloc, free, atomics) with
transactionally-safe runtime calls.

The compiler work is split across:

1. **Clang frontend** -- parses attributes, propagates mode information, defines
   preprocessor macros, *resolves modes* (including `infer` resolution via a
   backward call-graph propagation), applies external `disable` mappings, validates that enabled functions
   do not call disabled functions, emits the resolved `autortfm` LLVM function
   attribute during CodeGen, and wraps non-default-mode call sites and static-local
   initializers with `begin_mode` / `end_mode` markers via standard Clang EH
   cleanups. Diagnostics use Clang's standard infrastructure so they carry source
   ranges, macro stacks and template-instantiation contexts.
2. **LLVM passes** -- an early pass (before optimization) emits sanitizer brackets
   and stamps external disable mappings; a late instrumentation pass (after
   optimization) clones functions, instruments memory operations, converts mode
   markers, and wires up the runtime. Both passes read per-function modes via the
   `autortfm` attribute stamped by the frontend and never observe `infer`.

All source changes to upstream LLVM/Clang are minimal hooks that delegate to
out-of-tree code in `Engine/Source/Programs/EpicClang/Source/`.

---

## Compilation Model

```
Source Code
    |
    v
[Clang Frontend]
    |  Parses [[clang::autortfm(...)]] attributes
    |  Sema::ActOnFinishFunctionBody → ModeTracker::RecordFunctionBody
    |     (CFG-based call-edge harvest + open-only-block detection per function)
    |  Sema::ActOnEndOfTranslationUnit → ModeTracker::Finalize
    |     (runs for complete TUs and for prefix TUs, i.e. precompiled-header
    |      builds; records reachable bodies the hook above never saw; resolves
    |      the remainder of infer functions, freezing disable always and enable
    |      only on a complete closure; applies external -autortfm-mappings
    |      disable overrides; validates enabled→disabled calls; stamps what it
    |      settled onto the declarations when an AST file is being produced)
    |  __autortfm_get_mode constant evaluation and CodeGen query the same
    |     ModeTracker, which resolves each infer function on demand by driving its
    |     callee closure and freezing the result (never returns infer)
    |  CodeGen stamps the resolved autortfm integer attribute on each LLVM function
    |  CodeGen wraps non-default-mode call sites with begin_mode / end_mode markers
    |     and brackets static-local initializers with begin_mode(open) + pre/post
    |     hooks, both via standard Clang EHScopeStack cleanups
    |  Defines __epic_clang__=1, __AUTORTFM__=0|1
    v
[LLVM IR with resolved autortfm attributes and mode markers]
    |
    v
[EarlyPass] (pipeline-start callback, before optimization)
    |  Emit disable_sanitizer / enable_sanitizer for AutoRTFMNoSanitize functions
    v
[Standard LLVM Optimization Pipeline]
    v
[InstrumentationPass] (optimizer-last callback, after optimization)
    |  Clone functions: open -> __RTFM.<name> (pure CC trampoline)
    |  Instrument closed bodies: record writes, lookup function pointers
    |  Convert begin_mode / end_mode markers to runtime calls or validate
    |  Inject global constructor for runtime registration
    |  Optionally run OpenSanitizerVisitor on open functions
    v
[Object Code with both open and closed function variants]
```

---

## Clang Frontend Changes

### Driver and Language Options

**Flag:** `-fautortfm` / `-fno-autortfm`
- Defined in `clang/include/clang/Driver/Options.td`.
- Sets `LangOpts.AutoRTFM` (defined in `LangOptions.def`).
- Forwarded to `-cc1` by `clang/lib/Driver/ToolChains/Clang.cpp`.

**Flag:** `-autortfm-mappings <path>`
- Accepts one or more external function-mapping files (see [External Mappings](#external-mappings)).
- Stored in `LangOpts.AutoRTFMFunctionMappingFiles` (LangOpts so frontend mode
  resolution can apply the `disable` entries directly to FunctionDecls; the same
  paths are also consumed by `BackendUtil.cpp` to feed the LLVM-side
  InstrumentationPass, which handles the open-to-closed function redirect entries).

**Preprocessor macros** (set unconditionally in `InitPreprocessor.cpp`):
- `__epic_clang__=1` -- always defined when this compiler is used.
- `__AUTORTFM__=0|1` -- reflects whether `-fautortfm` is active.

**Sanitizer:** `-fsanitize=autortfm` is defined in `Sanitizers.def` and supported on
all toolchains. It enables the open-write sanitizer that detects conflicting writes
between open and closed code within the same transaction. The feature test macro
`__has_feature(autortfm_sanitizer)` is available via `Features.def`.

### Attributes

All attributes are defined in `clang/include/clang/Basic/Attr.td`. The primary
attribute is `[[clang::autortfm(mode [, condition])]]`; several legacy spellings
exist for backward compatibility.

| Attribute | Applies To | Purpose |
|-----------|-----------|---------|
| `[[clang::autortfm(mode)]]` | Functions, records | Sets the AutoRTFM mode. Mode is a compile-time integer constant from the `autortfm_mode` enum. |
| `[[clang::autortfm(mode, condition)]]` | Functions, records | Conditionally sets the mode when `condition` evaluates to true. Supports template-dependent conditions. |
| `[[clang::autortfm_no_sanitize]]` | Functions, records | Suppresses the AutoRTFM sanitizer for the function body. Orthogonal to the AutoRTFM mode - combine with `[[clang::autortfm(disable)]]` or `[[clang::autortfm(open)]]` as needed. |
| `[[clang::autortfm_implicit_mode(mode)]]` | Parameters | When a lambda is passed as this parameter, the mode is implicitly applied to the lambda's call operator. |
| `[[clang::autortfm_override_may_disable]]` | Functions, records | Permits virtual overrides of the annotated virtual to have a disabled mode even when the base virtual is enabled. Propagates through enclosing classes and through the overridden-method chain. |
| `[[clang::autortfm_caller_must_be_enabled()]]` | Functions, records | Requires every caller to be AutoRTFM-enabled. Calling the annotated function from a function whose resolved mode is `disable`, `open`, or `internal` is a compile error. Orthogonal to the function's own mode. Propagates through enclosing classes. |
| `[[clang::autortfm_caller_must_be_enabled(condition)]]` | Functions, records | Requires every caller to be AutoRTFM-enabled when `condition` is true. See above. |
| `[[clang::noautortfm]]` | Functions, statements | **Deprecated.** Equivalent to `[[clang::autortfm(disable)]]`. |
| `[[clang::autortfm_always_open]]` | Functions | **Deprecated.** Equivalent to `[[clang::autortfm(open)]]`. |
| `[[clang::autortfm_always_open_no_sanitize]]` | Functions | **Deprecated.** Equivalent to `[[clang::autortfm(open)]] [[clang::autortfm_no_sanitize]]`. |
| `[[clang::autortfm_assume_safe]]` | Functions | Marks a function as safe without verification. |
| `[[clang::autortfm_ensure_safe]]` | Functions | Marks a function that must be verified safe. |

**AutoRTFM modes** (from the `autortfm_mode` enum):

| Mode | Value | Meaning |
|------|-------|---------|
| `enable` | 0 | Default. Function gets both open and closed variants. |
| `disable` | 1 | No closed variant. Calling from closed code is a compile error. |
| `infer` | 2 | Mode is inferred by the frontend `ModeTracker` from the function's callee closure (resolves to `disable` or `enable`; never reaches the LLVM passes). |
| `open` | 3 | Closed variant is a trampoline that transitions to open, calls the function, then transitions back. |
| `internal` | 4 | Internal runtime function. Called directly without lookup in closed code. |

The no-sanitize property is orthogonal to the mode and is carried by a
separate `[[clang::autortfm_no_sanitize]]` attribute (LLVM
`Attribute::AutoRTFMNoSanitize`). When a function is marked no-sanitize, the
EarlyPass emits `autortfm_disable_sanitizer()` / `autortfm_enable_sanitizer()`
brackets around the function body. The OpenSanitizerVisitor uses these
brackets — which survive inlining — to identify sanitizer-suspended regions
both in the original function and in any caller into which the body is
inlined.

**Attribute handling** is implemented in `clang/AutoRTFM/AutoRTFM.cpp`:
- `handleAutoRTFMAttr()` validates the mode integer, optional condition expression,
  and mutual exclusivity with deprecated attributes.
- `GetMode()` resolves the effective mode for a declaration using the following
  priority order:
  1. **Legacy attributes** on the function itself (`AutoRTFMAlwaysOpenAttr`,
     `AutoRTFMAlwaysOpenNoSanitizeAttr`, `NoAutoRTFMAttr`). For function template
     specializations, also checks the primary template. These do **not** propagate
     to nested lambdas or local functions.
  2. **`AutoRTFMAttr`** on the function or any enclosing class declaration, via a
     walk of the union of lexical and semantic parents. These **do** propagate to
     nested lambdas and local functions.
  3. **Template/std heuristic**: unannotated functions in a template context (function
     template specializations, members of class template specializations, local
     functions inside template bodies, or `std::` namespace functions) default to
     `infer` if the body is available. Functions shared across TUs via `extern
     template` (the explicit instantiation declaration *and* definition) or a dll
     interface (`dllimport` / `dllexport`) default to `enable` instead, so the
     providing TU agrees with consuming TUs that only see a declaration
     (`IsExternTemplateOrDLLInterface`).
  4. **Default**: `enable`.
- `ApplyImplicitAutoRTFMMode()` is called from `SemaExpr.cpp` and `SemaOverload.cpp`
  during argument gathering; it propagates `autortfm_implicit_mode` from parameter
  declarations to inline lambda arguments.

**Template instantiation** is handled in `SemaTemplateInstantiateDecl.cpp`:
`instantiateDependentAutoRTFMAttr()` re-evaluates condition expressions in the
instantiation context for both function and record declarations.

**Lambda support:** `ParseExprCXX.cpp` allows `[[clang::autortfm]]` on lambda
expressions without triggering the C++20 compatibility warning. `SemaLambda.cpp`
propagates the attribute from the lambda's call operator to its static invoker
(the function-pointer conversion target).

**Redeclaration checking:** `SemaDecl.cpp` requires that if a redeclaration has
`[[clang::autortfm]]`, the first declaration must also have it.

### Compile-Time Intrinsics

Two new keywords are added in `TokenKinds.def` as `UNARY_EXPR_OR_TYPE_TRAIT`:

**`__autortfm_get_mode(expr)`** -- returns the `autortfm_mode` of a type or function
as a compile-time `int`. Implemented as `UETT_AutoRTFMGetMode`. Evaluation is handled
in `ExprConstant.cpp` via `AutoRTFM::EvaluateAutoRTFMGetMode()`.

Supported operand forms:
- `__autortfm_get_mode(MyClass)` -- mode of a record type.
- `__autortfm_get_mode(myFunction)` -- mode of a function.
- `__autortfm_get_mode(__autortfm_declcall(obj.method(args)))` -- resolves overloads
  to determine the exact callee, then returns its mode.

**`__autortfm_declcall(call-expr)`** -- resolves a call expression to its declaration
without actually calling it. Only valid as the operand of `__autortfm_get_mode`.
Using it elsewhere produces `err_autortfm_declcall_invalid_usage`. Implemented as
`UETT_AutoRTFMDeclcall`.

The `Stmt.h` bit-field for `UnaryExprOrTypeTrait::Kind` is widened from 3 to 4 bits
to accommodate these new values.

### CodeGen Integration

**Mode resolution** (`clang/AutoRTFM/ModeResolution.cpp`):

The frontend owns the entirety of AutoRTFM mode logic. A per-Translation-Unit
`clang::AutoRTFM::ModeTracker` is constructed by Sema's constructor whenever
`-fautortfm` is on, and torn down with that Sema. It:

- Receives every function body via `Sema::ActOnFinishFunctionBody` →
  `RecordFunctionBody(FunctionDecl*, Stmt*)`. The body is walked through
  `clang::CFG` (with `AddImplicitDtors` + `AddTemporaryDtors`) and a `CallEdgeCollector`
  to gather direct call edges, including implicit constructor calls
  (`CXXConstructExpr`) and CFG-injected destructor edges
  (`CFGAutomaticObjDtor` / `CFGTemporaryDtor`). Lambda call operators are NOT walked
  here (they are recorded separately when their own definitions finish).
- Recovers, at `Finalize`, the bodies this hook never sees, via
  `RecordReachableBodies`. It walks outward from the recorded call graph and
  records any reachable callee that has a body but no entry, until the reachable
  set is closed. Two kinds arrive that way: an implicit special member, which
  Sema's `DefineImplicit*` paths synthesize without calling
  `ActOnFinishFunctionBody`, and a body deserialized from an AST file (a
  precompiled header or a C++20 module), which is parsed only once, while that
  file is produced. Only reachable callees are pulled in, so the deserialization
  cost is proportional to what the translation unit uses rather than to the size
  of the AST file. See `Lit/AutoRTFM/Disable/Function/PrecompiledHeader.cpp`.
- Computes per-call `Guarded` flags by:
  - Detecting open-only basic blocks via CFG dominance from guard conditions
    (`if (autortfm_is_closed()) ...`, `if (autortfm_is_context_status(on_track))`,
    or wrappers annotated `[[clang::autortfm_inlined_query]]`). Polarity is tracked
    through `!`, `==`/`!=` against boolean/integer literals, and short-circuit `||`.
  - Recognising `UnreachableIfTrue` wrappers (annotated wrappers whose body is
    `if (C-API-call) { noreturn(); }`) as in-block guards: code after such a call in
    the same basic block is open-only.
  - Pre-walking the body to record every `Stmt*` under any static-local
    initialiser; the call-edge collector skips calls inside that set
    entirely because the frontend wraps each static-local init body with
    `begin_mode(open)` markers (see [Mode Region Markers](#mode-region-markers))
    so it runs in open mode, outside the enclosing function's transactional
    flow.
- Resolves modes on demand, closure-locally, and once. `ResolveMode(FD)` returns
  the final mode for a FunctionDecl and never returns `infer`. It:
  1. Returns immediately if `FD` is already frozen (has a final `ResolvedModes` entry)
     or has a non-`infer` declared mode (`GetMode`, or an external `disable`
     mapping).
  2. Otherwise *drives* `FD`'s transitive callee closure to a recorded state,
     with a visited set to terminate cycles, stopping at already-frozen callees
     and at non-`infer` callees (which are treated as fixed inputs). Two kinds of
     not-yet-recorded callee are pulled in so the recorded edge set matches what
     the source defines: a not-yet-instantiated function-template specialization
     has its instantiation forced, and a function whose body already exists but
     was never routed through `RecordFunctionBody` (an implicit special member
     synthesized on demand is the common case) has that body recorded on the
     spot. A closure is *complete* when every reachable `infer` function had a
     body to drive from; it is *incomplete* when one did not, which happens for
     an `infer` function forward-declared before the query and defined later, or
     defined in another TU.
  3. Resolves the disable-propagation fixpoint over just that closure's unfrozen
     `infer` functions. An inferred function with an unguarded edge to a
     `disable` callee resolves to `disable`, propagated backward through the
     closure's `called-by` graph. Every remaining member becomes `enable`.
     Mutually recursive `infer` functions are resolved together as one closure,
     so the path never returns `infer`.
  4. Freezes every closure member's result into `ResolvedModes`, immutably, *when
     the closure was complete*. A function's mode depends only on its transitive
     callee closure - a property of the source, not of instantiation or emission
     order - so a complete closure yields the same answer on every query: the
     mode is correct before it is assigned, identical at every optimization
     level, and never recomputed. When the closure was incomplete the resolved
     value is returned as a sound provisional answer but is *not* frozen, so a
     later query (once the missing body is recorded) or `Finalize` resolves it on
     the full closure. `Finalize` resolves and freezes the global remainder
     (functions never queried) before validation.

     The two answers freeze differently. `disable` always comes from a callee
     already known to be disabled, so nothing learned later can take it back.
     `enable` is the *absence* of any reachable disable, so it is only frozen on
     a complete closure. `ComputeIncompleteMembers` selects the members to leave
     unfrozen: those with an unguarded edge to a callee whose mode `GetMode`
     cannot decide or to an `infer` callee with no recorded body, plus
     everything reaching one of those through the called-by graph. This applies
     where the graph can still grow, meaning an on-demand query or a prefix. The
     `Finalize` of a complete translation unit freezes everything instead: its
     pending instantiations and `RecordReachableBodies` have run, so a callee it
     cannot decide is one nothing later can decide either, and leaving the
     member at `infer` would only hide it from the validators that skip `infer`.
- Applies external mapping files (`-autortfm-mappings`) lazily via
  `ApplyExternalMappings`. The same parser
  (`llvm/AutoRTFM/ParseExternalMappings.cpp`) is shared with the LLVM-side
  InstrumentationPass. Functions whose mangled name matches a `disable` entry
  are stamped to `disable` in `ResolvedModes`; the open-to-closed rewrite
  mappings are still applied by the LLVM-side InstrumentationPass.
- Distinguishes *frozen* from *decided*. `HasFrozenMode` means an answer has been
  written, into `ResolvedModes` or as an `AutoRTFMResolvedMode` attribute from an
  AST file. `IsDecidedMode` is that plus "the declaration fixes a non-`infer`
  mode", and is the test to use before relying on a mode, since most functions are
  decided without ever being frozen.
- Runs `Finalize` for a *prefix* translation unit, the precompiled-header
  compilation, as well as for a complete one. A prefix is the only point at which
  its bodies are visible, so validating there reports each violation once instead
  of once per consumer. Clangd's preamble is a prefix, so header violations
  surface as preamble diagnostics.

  A prefix has not read its main file, defined vtables, or, without
  `-fpch-instantiate-templates`, run pending instantiations, so its call graph is
  partial and only verdicts resting on settled facts are reached there. Infer
  resolution freezes `enable` only over a complete closure.
  `ValidateDisabledCalls` needs an `enable` caller, and an inferred caller with an
  unguarded `disable` edge resolves to `disable` by that edge and is exempt.
  `ValidateCallerMustBeEnabled` reads only unconditionally declared modes and
  `ValidateVirtualOverrideModes` skips `infer`. `ValidateInferBodies` is deferred
  to consumers, since a body the headers only declare is routinely defined by one.
- Stamps what this translation unit settled onto the declarations via
  `StampSettledFacts` when an AST file is about to be produced, so for a prefix or
  a clang module. This is sound because a mode depends only on the transitive
  callee closure, which cannot differ between translation units. Three implicit,
  spelling-less attributes carry the facts, and `Sema::InstantiateAttrs` skips all
  three so none travels from a template pattern to a specialization needing its
  own answer.
  - `AutoRTFMResolvedMode(mode)` carries the derived mode. `CurrentMode` adopts it
    after the external-mapping check, so a mapping still overrides it, and a mode
    that came *from* a mapping is never stamped.
  - `AutoRTFMInferredDisableReason(callee)` names the callee a derived `disable`
    came from. `InferredDisableReasonOf` falls back to it so the diagnostic names
    the explicitly disabled root rather than an `AUTORTFM_INFER` declaration.
  - `AutoRTFMValidated` records that every outgoing edge was decided, so a
    consumer neither re-records nor re-validates the body. It is transitive, since
    a consumer skips a marked body rather than walking through it. Guaranteed-open
    edges count, `ValidateCallerMustBeEnabled` and `ValidateInferBodies` both
    reading them. Nothing is marked if any validator was switched off.

  The marks assume a consumer is compiled with the same `-autortfm-mappings` set
  as the AST file was, and `AutoRTFMFunctionMappingFiles` is not a `LANGOPT` that
  `ASTReader` compares. A consumer that adds a `disable` entry the file lacks
  still reads the right *mode*, `CurrentMode` checking the mappings first, but
  does not re-validate a marked body against it.

- Validates the call graph at `Sema::ActOnEndOfTranslationUnit` (via
  `Finalize`). For each unguarded call edge from an AutoRTFM-enabled function to
  a disabled function, emits a primary `err_autortfm_call_disabled_from_enabled`
  diagnostic at the call-site source location, walks the
  `InferredDisableReason` chain to emit one
  `note_autortfm_call_chain_via_inferred` note per intermediate inferred
  function, and finally emits `note_autortfm_disabled_callee_declared_here` at
  the explicit-disable root. The `-mllvm -autortfm-no-validate-disabled-calls`
  switch suppresses the validator (the frontend looks up the LLVM-registered
  `cl::opt` of that name at runtime, so the flag controls both layers).
- Validates virtual-override mode contracts at the same `Finalize` step
  (after the disabled-call walk). For every `CXXMethodDecl` body in the
  call graph whose `overridden_methods()` is non-empty, it flags the
  single runtime-unsafe pair: an `AUTORTFM_ENABLE` base overridden by an
  `AUTORTFM_DISABLE` override. Closed code dispatches through an enable
  base virtual by calling `autortfm_lookup_function` on the vtable slot
  with no call-site mode bracketing; a disable override has no closed
  clone and no mode trampoline in its vtable entry, so the lookup
  returns null and the dispatch crashes. Every other base/override
  combination is safe and accepted:
    - **Disable base, any override.** A disable base virtual can't be
      called statically from closed code (`ValidateDisabledCalls`
      rejects the call site), so the override is unreachable from
      closed context. Open callers reach the override directly through
      the open vtable.
    - **Open / internal base, any override.** Closed callers of an
      open- or internal-mode base virtual are bracketed by
      `begin_mode(open)` / `begin_mode(internal)` at the call site
      (`BeginCallSiteMarker` in `CodeGen.cpp` uses the static target
      `FunctionDecl`, which exists for virtual calls), so the dispatch
      happens in that mode. The override body runs in the base's mode,
      regardless of its own declared mode.
    - **Enable base, enable / open / internal override.** Enable
      overrides have a closed clone. Open and internal overrides have a
      mode trampoline routed through their vtable slot by the
      EarlyPass's `EmitModeTrampolinesForAddressTakes`, so the
      closed-context lookup always succeeds. The mode trampoline is a
      synthesized enable-mode wrapper that brackets a direct call to
      the open / internal function with `begin_mode(M)` / `end_mode(M)`
      markers, where `M` is the wrapped function's own mode. This also
      closes the open-override-devirtualization,
      open-function-pointer, and analogous internal-mode hazards: if
      the optimizer devirtualizes a virtual call or constant-folds a
      function pointer to an open / internal function and then inlines
      the body, the body it sees is the trampoline's, and the markers
      come along with the inlined code. `ConvertModeMarkers` later
      converts the inlined `end_mode` to `autortfm_maybe_throw` in the
      closed clone (open transitions) or strips it (internal
      transitions), and `ClosedInstrumentationVisitor` /
      `OpenSanitizerVisitor` recognise the marker scope and skip
      `record_write` / `sanitizer_open_write` for the inlined writes.
      See `Lit/AutoRTFM/VirtualOverride/DevirtualizedOpenOverride.cpp` and
      `Lit/AutoRTFM/VirtualOverride/OpenFunctionPointer.cpp` for regression
      tests.

  Unresolved `infer` modes (typically bases declared in another TU
  with no body visible here) are skipped - the defining TU performs
  its own validation pass. A base virtual marked
  `[[clang::autortfm_override_may_disable]]`
  (`AUTORTFM_OVERRIDE_MAY_DISABLE`) explicitly permits disabled
  overrides of an enable base, on the contract that every call site of
  the base virtual is guarded (`AutoRTFM::UnreachableIfClosed`, an
  `IsClosed` branch, etc.) before the lookup. The opt-in is inherited
  transitively through the override chain - a deep hierarchy only
  needs the attribute on the topmost base virtual that wants to permit
  disabled overrides; intermediate (enable) overrides do not need to
  re-annotate. The attribute is also lexically scoped through enclosing
  class declarations the same way `[[clang::autortfm]]` is, so applying
  it to a class permits disabled overrides of every virtual that class
  declares. The `-mllvm -autortfm-no-validate-override-modes`
  switch suppresses this validator entirely, independently of the
  disabled-call switch.

- Validates caller-must-be-enabled contracts at the same `Finalize` step
  (via `ValidateCallerMustBeEnabled`, after the override-mode walk). This is
  the inverse of the disabled-call validator: the requirement is declared on
  the callee with `[[clang::autortfm_caller_must_be_enabled]]`
  (`AUTORTFM_CALLER_MUST_BE_ENABLED`), and it is the caller's mode that must be
  `enable`. For every recorded call edge whose callee (or an enclosing class,
  via the same lexical+semantic ancestry walk the mode attributes use) carries
  the attribute with a condition that is absent or evaluates true, the validator
  emits `err_autortfm_call_requires_enabled_caller` when the caller is
  *unconditionally* non-enabled. A caller is unconditionally non-enabled only
  when its mode is fixed to `disable`, `open`, or `internal` by an explicit,
  non-conditional `[[clang::autortfm(mode)]]` attribute on the function or an
  enclosing declaration (`GetUnconditionalAutoRTFMMode`). A caller whose mode is
  inferred (`AUTORTFM_INFER`, or the template/std default), set only by a
  conditional attribute (`AUTORTFM_DISABLE_IF` and friends), or set by an
  external `disable` mapping, is never flagged, even if it resolves to `disable`,
  because the author did not commit it unconditionally to a non-enabled mode.
  Unlike the disabled-call validator, call-site guards do not exempt the call,
  because the caller's mode is a whole-function property and the annotated APIs
  (`AutoRTFM::Open` / `OnCommit` / `OnAbort`, ...) still silently no-op when
  reached from non-enabled code even under a runtime guard. The callee's optional
  condition is template-dependent and re-instantiated per specialization by
  `instantiateDependentAutoRTFMCallerMustBeEnabledAttr`, so
  `AutoRTFM::OnCommit<EOpenBehavior::Default>` requires an enabled caller while
  the `SameAsClosed` instantiation, which is legitimately callable from open
  code, does not. The `-mllvm -autortfm-no-validate-caller-must-be-enabled`
  switch suppresses this validator entirely, independently of the other two.

`__autortfm_get_mode` constant-expression evaluation (`AutoRTFM.cpp`'s
`EvaluateAutoRTFMGetMode`) routes through `ModeTracker::ResolveMode`, so
queries against `infer` functions return the resolved mode (`enable` or
`disable`) at constant-eval time. This lets
`static_assert(__autortfm_get_mode(F) != autortfm_mode_infer)` and
`if constexpr` selection on `__autortfm_get_mode` work as expected.

**CodeGen attribute hooks** in `CodeGenModule.cpp` delegate to the out-of-tree
`AutoRTFM.cpp`:

- **`SetFunctionAttributes()`** -- called for function declarations. Calls
  `ModeTracker::ResolveMode` (via the `AutoRTFM.cpp` thin wrapper) and stamps the
  resolved mode in the `Attribute::AutoRTFM` integer attribute on the LLVM
  function. The stamped value is never `infer` -- the EarlyPass sees only
  `enable` / `disable` / `open` / `internal`. Does not add `noinline` -- mode
  region markers (see [Mode Region Markers](#mode-region-markers)) encode mode
  boundaries into the IR so inlined code retains its mode information.

- **`SetLLVMFunctionAttributesForDefinition()`** -- called for function
  definitions. Re-evaluates the mode now that the definition is available
  (template bodies may not have been instantiated when `SetFunctionAttributes`
  was first called). Also handles `autortfm_assume_safe` and
  `autortfm_ensure_safe` string attributes.

**Pass registration** in `BackendUtil.cpp`:

- Reads external mapping file paths from `LangOpts.AutoRTFMFunctionMappingFiles`
  and parses them via `AutoRTFM::ParseExternalMappings()`.
- Registers `EarlyPass` at pipeline-start.
- Registers `InstrumentationPass` at optimizer-last.
- Both passes receive a shared `FExternalMappings` object and the `AutoRTFM` /
  `AutoRTFMSanitizer` language option flags.

### Mode Region Markers

The frontend (`clang/AutoRTFM/CodeGen.cpp`) emits `autortfm_begin_mode(i32)` /
`autortfm_end_mode(ptr, i32)` markers around call sites and static-local
initializers whose effective mode differs from the surrounding scope. Markers
survive inlining and are converted to runtime calls (or stripped) later in the
LLVM `InstrumentationPass` by `ConvertModeMarkers()`. The frontend uses
standard Clang `EHScopeStack` cleanups so the unwind path emits `end_mode` in
LIFO order alongside ABI-pushed cleanups (`__cxa_guard_abort`, destructors).

**Call-site markers** (`BeginCallSiteMarker` / `AddMustTailBundle` /
`EndCallSiteMarker`, called from `CGCall.cpp`'s `EmitCall`) wrap a call when
the (caller, callee) mode matrix says a marker is needed:

```text
    callee →
caller    |  enable  |  disable |  open     |  internal |
↓ --------+----------+----------+-----------+-----------|
 enable   | skip (1) | skip (2) |  emit (3) |  emit (3) |
 disable  | skip (4) | skip (1) |  skip (5) |  emit (7) |
 open     | skip (4) | skip (6) |  skip (1) |  emit (7) |
 internal | skip (4) | skip (6) |  skip (5) |  skip (1) |
```

- (1) Same caller/callee mode -- marker would be a no-op.
- (2) Compile-time error from the disabled-call validator.
- (3) Marker required so `ClosedInstrumentationVisitor` recognises the inlined
  body and `ConvertModeMarkers` inserts `maybe_throw` at the
  `open -> enabled` transition.
- (4) Non-enabled callers call the open variant -- no transition.
- (5) `maybe_throw` is only emitted at an `open -> enabled` edge.
- (6) Already in open mode.
- (7) Sanitizer-only: marks the inlined internal body so
  `OpenSanitizerVisitor` sees it as internal and doesn't emit
  `autortfm_sanitizer_open_write` for its writes.

Caller mode is resolved from `CGF.CurCodeDecl` (not `CurFuncDecl`) so a
lambda's call operator resolves its own mode rather than its enclosing
function's. Direct calls only: virtual / indirect call sites have no callee
`FunctionDecl` and are left for the LLVM-side lookup wrapper. AutoRTFM C-API
status queries (`autortfm_get_context_status`, `autortfm_is_context_status`)
are skipped by name so the LLVM-side `PostProcessAutoRTFMCalls` constant-fold
still applies.

The IR shape of a wrapped call mirrors Clang's RAII call-to-invoke promotion:

```llvm
  ; CallInst (nounwind or exceptions disabled):
  %h = call ptr @autortfm_begin_mode(i32 MODE)
  call void @target(ARGS...)
  call void @autortfm_end_mode(ptr %h, i32 MODE)

  ; InvokeInst or promoted CallInst:
  %h = call ptr @autortfm_begin_mode(i32 MODE)
  invoke void @target(ARGS...)
    to label %normal unwind label %callsite_cleanup
  normal:
    call void @autortfm_end_mode(ptr %h, i32 MODE)
  callsite_cleanup:  ; WinEH: cleanuppad + cleanupret to original unwind
                     ; Itanium: cloned landingpad with end_mode inserted
    call void @autortfm_end_mode(ptr %h, i32 MODE)
```

The `i32 MODE` argument on `end_mode` prevents the optimizer from merging
`end_mode` calls of different modes: if two `begin_mode` handles of different
modes converged at a phi node, a single mode-less `end_mode` could otherwise
be hoisted to the join point and collapse two distinct mode pops into one.

`musttail call` + `ret` must stay adjacent, so `end_mode` cannot be placed
between them. Pending (handle, mode) pairs are attached as an
`"autortfm.end_modes"` operand bundle, which survives inlining:

```llvm
  musttail call void @target(ARGS...) [ "autortfm.end_modes"(ptr %h1, i32 M1, ptr %h2, i32 M2) ]
  ret void
```

`ConvertModeMarkers` in the InstrumentationPass strips the bundle if the call
is still musttail at conversion time, or emits explicit `end_mode` calls after
the call if it decayed to a regular call (e.g. an `alwaysinline` parent got
inlined and the musttail lost its tail position).

When the enclosing function is `noexcept`, Clang's `EHScopeStack::pushCleanup`
demotes EHCleanups inside the terminate scope and skips the cleanup body on
the EH path. `EndCallSiteMarker` detects this case at push time and, after
the call is emitted, splices a manual cleanup pad (`landingpad` + `resume`
on Itanium, `cleanuppad` + `cleanupret` on WinEH) onto the invoke's unwind
edge so `end_mode` still runs before terminate.

**Static-local-init markers** (`BeginStaticInitMarker` / `EndStaticInitMarker`,
called from `CGDeclCXX.cpp`'s `EmitCXXGuardedInit`) bracket each static-local
initializer body in an enable-mode caller with:

```llvm
  %h = call ptr @autortfm_begin_mode(i32 autortfm_mode_open)
  call void @autortfm_pre_static_local_initializer()
  ; <static-local init body>
  call void @autortfm_post_static_local_initializer()
  call void @autortfm_end_mode(ptr %h, i32 autortfm_mode_open)
```

`post_hook` runs BEFORE `end_mode` because
`autortfm_post_static_local_initializer` is `AUTORTFM_DISABLE` (only has an
open variant): calling it after `end_mode` switches us back to closed mode
where the lookup would miss. The guard-acquire/release calls
(`_Init_thread_header`/`_Init_thread_footer` on Windows,
`__cxa_guard_acquire`/`__cxa_guard_release` on Itanium) stay outside the
bracket; the LLVM-side closed instrumentation leaves them as direct calls
rather than redirecting to a closed clone. The same noexcept-demotion
patch-up as call-site markers applies: `EndStaticInitMarker` rewalks the
basic blocks emitted by the init body and splices end_mode blocks onto any
invoke whose unwind dest doesn't already carry one.

### Clangd IDE Integration

Clangd is enhanced to surface AutoRTFM mode information:

- **Hover** (`Hover.cpp`/`Hover.h`): Shows the AutoRTFM mode in the hover card
  header for functions and records that have an explicit mode.
- **Inlay hints** (`InlayHints.cpp`): Displays the mode as a designator-style hint
  before function declarations and lambda expressions.

---

## LLVM IR Changes

### Function Attribute

`Attributes.td` defines `AutoRTFM` as an `IntAttr` (integer-valued function
attribute) with `IntersectPreserve` merge behavior. The integer value is the
`autortfm_mode` enum cast to `uint64_t`.

`Attributes.cpp` imports `llvm/AutoRTFM/Utils.h` to convert the integer to a
human-readable string via `autortfm_mode_to_string()`.

### Calling Convention

`CallingConv.h` adds `AutoRTFM_Access = 1022`, a custom calling convention used for
AutoRTFM runtime API calls (e.g., `autortfm_lookup_function`). This convention
preserves nearly all registers (defined in `llvm/AutoRTFM/CallingConv.td`), minimizing
register pressure at instrumentation call sites.

The X86 backend registers this convention:
- `X86CallingConv.td` includes `llvm/AutoRTFM/CallingConv.td` from the out-of-tree sources.
- `X86RegisterInfo.cpp` returns the `CSR_64_AutoRTFM_Access` save list / reg mask
  for this calling convention.

The `CSR_64_AutoRTFM_Access` set preserves all registers except RAX, RCX, R11, RBP,
and XMM0-XMM5, which are used for passing arguments and return values.

### Bitcode Serialization

`LLVMBitCodes.h` assigns `ATTR_KIND_AUTORTFM = 500` (well-separated from upstream
attribute codes to avoid merge conflicts). `BitcodeReader.cpp` and
`BitcodeWriter.cpp` handle reading/writing the integer attribute value.

### Other IR Changes

- **`FunctionAttrs.cpp`**: Functions with `autortfm_mode_open` are excluded from
  the function-attribute inference SCC analysis. This prevents the optimizer
  from inferring `readonly` or similar attributes on open-mode functions, which
  would be incorrect because their closed trampolines do write to memory
  (recording writes).

- **`CodeExtractor.cpp`**: `Attribute::AutoRTFM` and `Attribute::AutoRTFMNoSanitize`
  are added to the list of attributes safe to propagate when extracting code
  regions into new functions.

- **`TargetLoweringObjectFileImpl.cpp`**: ELF section naming is adjusted so that
  closed functions (`__RTFM.<name>`) are placed in the same `.text` section as their
  open counterpart. This is required because prefix data (holding the relative
  address between open and closed functions) must be in the same section for
  relocations to work correctly.

---

## LLVM Passes

Both passes are registered in `PassRegistry.def` as `MODULE_PASS`:
- `autortfm-early` -> `AutoRTFM::EarlyPass()`
- `autortfm-instrumentation` -> `AutoRTFM::InstrumentationPass()`

### EarlyPass

Runs before optimization. Implemented by `AutoRTFMEarlyPassImpl` in `Passes.cpp`.
Reads frontend-resolved modes via the `autortfm` integer attribute and never
observes `infer`. Mode resolution, external `disable` mapping application,
disabled-call validation, and call-site / static-init marker emission all live
in the Clang frontend (see [CodeGen Integration](#codegen-integration) and
[Mode Region Markers](#mode-region-markers)).

#### 1. External Mapping Registration (`RegisterExternalMappings`)

Diagnoses non-inlinable open->closed mappings. As a safety net it also stamps
`autortfm_mode_disable` on disable-mapped functions; under the standard
`-fautortfm` flow the frontend has already applied disable via
`ModeTracker::ApplyExternalMappings` (see [CodeGen Integration](#codegen-integration)),
so this path matters only for opt-driven IR inputs that bypassed clang.

#### 2. Sanitizer Calls (`EmitSanitizerCalls`)

For functions carrying the `AutoRTFMNoSanitize` attribute, when the sanitizer is
enabled, inserts `autortfm_disable_sanitizer() -> ptr` at the function entry and
`autortfm_enable_sanitizer(ptr handle)` before every exit terminator. This is
independent of mode markers -- markers handle mode tracking, direct calls handle
sanitizer suspension.

The disable/enable bracket pair survives inlining, so it remains visible at the
correct boundaries when a no-sanitize function body is inlined into another
function. The OpenSanitizerVisitor performs a single RPOT pre-walk
(`PrepareBrackets()`) that maps every interior instruction to its innermost
disable_sanitizer, records each (disable, enable) pair, and pre-marks brackets
as "used" when their interior contains a non-no_sanitize call or an
instrumentable store/atomic. After the visitor walk,
`EraseUnusedBrackets()` drops any pair whose disable was never marked
used.

Exit terminators include `ret`, `resume` (Itanium unwind), `unreachable`, and
`cleanupret` to caller (WinEH unwind).  For musttail paths, `enable_sanitizer` is
placed before the musttail call (the sanitizer must be re-enabled before transferring
control, unlike mode markers which defer via bundles).

**Exception cleanup:** For `AutoRTFMNoSanitize` functions that can unwind (not
marked `nounwind`), potentially-throwing call instructions are converted to
`invoke` with a cleanup landing pad that calls `enable_sanitizer`. This ensures
the sanitizer is re-enabled on the unwind path.

- **Itanium EH** (Linux): `landingpad { ptr, i32 } cleanup` + `enable_sanitizer` +
  `resume`.
- **WinEH** (Windows MSVC): `cleanuppad within none []` + `enable_sanitizer` with
  `"funclet"` bundle + `cleanupret from %pad unwind to caller`.

### InstrumentationPass

Runs after optimization. Implemented by `AutoRTFMInstrumentationPassImpl` in
`Passes.cpp`. This is the core of the AutoRTFM compiler.

#### 1. External Mapping Registration

Processes external mapping files to register explicit open-to-closed mappings,
self-mappings (function maps to itself), and disabled functions in the
`InstrumentedFunctionMap`.

#### 2. Function Cloning (`CloneFunctions`)

For each eligible function:
- Creates a new function with the `__RTFM.` prefix, copying all attributes,
  personality, prefix/prologue data, and section assignment.
- **Enabled functions**: The closed clone's body will be instrumented.
- **Open-mode functions**: A trampoline is built that brackets the call with
  `begin_mode` / `end_mode` markers:

  ```llvm
  __RTFM.foo:
    %h = call ptr @autortfm_begin_mode(i32 MODE)
    call foo(ARGS...)
    call void @autortfm_end_mode(ptr %h, i32 MODE)
    ret
  ```

  The trampoline is an enabled-mode function, so `ConvertModeMarkers()` converts
  those markers to `maybe_throw()`. The open function body itself is left
  **unmodified**.

  The call-site markers the frontend places around calls to the open function
  (see [Mode Region Markers](#mode-region-markers)) serve a separate purpose:
  they survive inlining, so that when an open function is inlined directly
  into a closed clone (bypassing the trampoline), `ConvertModeMarkers()` still
  inserts `maybe_throw()` at the correct point within the closed clone.
  Sanitizer suspension for `AutoRTFMNoSanitize` functions is handled by direct
  `disable_sanitizer`/`enable_sanitizer` calls emitted by `EmitSanitizerCalls()`,
  not by mode markers.
- **Linkage mapping**: `internal`, `linkonce_odr`, `weak_odr`, and
  `available_externally` all map to `internal` linkage for closed variants.
  External linkage is preserved.

Functions excluded from cloning:
- Global constructors/destructors
- Disabled, internal, or open-mode functions
- Functions only registered via `atexit` / `__cxa_atexit`
- Functions only passed as the lambda argument to `autortfm_open`,
  `autortfm_open_no_sanitize`, or `autortfm_transact_then_open` (they run in
  an open context and need no closed variant)
- Internal/linkonce_odr functions whose only callers are themselves excluded
  (iterative fixed-point)

#### 3. Post-Processing AutoRTFM Runtime Calls (`PostProcessAutoRTFMCalls`)

Simplifies runtime calls after optimization:

| Runtime Call | Converted to |
|-------------|--------------|
| `autortfm_is_closed()` in closed code | `true` (unless inside an inlined open region — then `false`) |
| `autortfm_is_closed()` in open code | `false` |
| `autortfm_get_context_status()` in closed code | `autortfm_status_on_track` constant |
| `autortfm_get_context_status()` in open code | Left as-is |
| `autortfm_begin_mode(M)` | Stripped |
| `autortfm_end_mode(h, M)` where IsOpen(M) and outermost open in closed context | `autortfm_maybe_throw()` |
| `autortfm_end_mode(h, M)` otherwise | Stripped |
| `autortfm_open(lambda)` in closed code | Left as-is (runtime transition) |
| `autortfm_open(lambda)` in open code | Inlined: direct call to lambda |
| `autortfm_open_no_sanitize(lambda)` in open code | Inlined: direct call to lambda |
| `autortfm_transact_then_open(lambda)` in open code | Left as-is (runtime call) |
| `autortfm_lookup_function(fn)` | Replaced with known closed pointer |

#### 4. Closed Instrumentation (`ClosedInstrumentationVisitor`)

Visits every instruction in closed function bodies. This is the core transactional
instrumentation.

**Store instructions:**
- Skipped for stack allocas and freshly heap-allocated memory (these don't need
  transaction logging).
- For 1/2/4/8-byte stores: calls fast-path `autortfm_record_write_N(ptr)`.
- For other sizes: calls generic `autortfm_record_write(ptr, size)`.
- For masked stores (e.g. AVX `_mm_maskstore`): calls
  `autortfm_record_masked_write(ptr, mask, num_mask_bits, value_size_bytes)`.
- If address-space redirection is enabled: splits into conditional paths based on
  pointer sign bit (negative = redirect to `autortfm_redirected_store`).

**Load instructions:**
- For address space 0 with redirection: conditional redirect similar to stores.
- For non-zero address spaces: unconditional redirect to `autortfm_redirected_load`.

**Memory intrinsics:**
- `memcpy`, `memmove`, `memset` are replaced with `autortfm_memcpy`,
  `autortfm_memmove`, `autortfm_memset` (or `_redirectable` variants).

**Atomics:**
- `AtomicCmpXchgInst` and `AtomicRMWInst` are flagged as unsupported instructions
  (atomics are a transactional hazard).

**Calls:**
- Calls are deferred to avoid modifying the CFG during iteration.
- Certain inline assembly is allowed (empty, `nop`, `prfm`, `mrs`).
- Known safe functions (ASan intrinsics, AutoRTFM runtime functions) are skipped.
- For ASan memory functions, a `record_write` is injected before the call.
- Read-only / no-access functions are skipped.
- All other calls are processed in the deferred-call phase.

**Deferred call processing:**
- Calls to disabled functions: skipped (validation is handled by the frontend).
- Calls to internal-mode functions: left as direct calls.
- Calls to open-annotated functions: not deferred -- the frontend wraps these
  call sites with `begin_mode`/`end_mode` markers (see
  [Mode Region Markers](#mode-region-markers)), placing them in the mode skip
  set so `ClosedInstrumentationVisitor` never defers them. `ConvertModeMarkers()`
  converts the markers to `maybe_throw()`.
- Calls to AEM-mapped functions: rewired to their explicit closed variants.
- Calls with a known closed clone in the map: rewired directly.
- Unknown calls: a lookup mechanism is generated (see below).

#### 5. Function Lookup Generation

For function pointers and virtual calls, `autortfm_lookup_function()` is inserted
inline to resolve the closed variant at runtime.

For known named **non-variadic** functions without a closed variant in the current
TU, a two-function `linkonce_odr` pair is generated that avoids call-site register
pressure on the common (cache-hit) path via must-tail calls:

```
__RTFM.$cached_var.<name>  (global, weak ref to __RTFM.<name> or null)

__RTFM.$lookup_and_call_slow.<mangled_name>(ARGS):
  result = autortfm_lookup_function(@<name>)
  store result -> @__RTFM.$cached_var.<name>
  musttail call result(ARGS)

__RTFM.$lookup_and_call.<mangled_name>(ARGS):
  cached = load @__RTFM.$cached_var.<name>
  if (unlikely cached == null):
    musttail call __RTFM.$lookup_and_call_slow.<name>(ARGS)
  else:
    musttail call cached(ARGS)
```

For known named **variadic** functions (where must-tail forwarding of `...` args is
not possible), the simpler pointer-returning wrapper is used instead:

```
__RTFM.$lookup.<mangled_name>:
  cached = load @__RTFM.$cached_var.<name>
  if (cached != null) return cached
  result = autortfm_lookup_function(@<name>)
  store result -> @__RTFM.$cached_var.<name>
  return result
```

The global cache variable is initialized with a weak reference to `__RTFM.<name>`
(or on Windows, uses `/alternatename` linker metadata to fall back to
`autortfm_llvm_missing_function`).

#### 6. Redundant Store Recording Elimination

After instrumentation, `RemoveRedundantStoreRecordings()` uses dominator and
post-dominator trees to eliminate `autortfm_record_write` calls that are dominated
by another call to the same pointer with equal or greater size.

#### 7. Redundant Lookup Elimination

`RemoveRedundantLookupCalls()` uses dominator trees to eliminate repeated
`autortfm_lookup_function()` calls for the same function pointer within a function.

#### 8. Magic Prefix Data (`ApplyMagicConstant`)

Prefix data enables O(1) open-to-closed lookup at runtime. It is only emitted
when AutoRTFM instrumentation is enabled for the translation unit (`-fautortfm`).
A translation unit compiled with EpicClang but without `-fautortfm` receives no
prefix data on any function, so merely switching a module to EpicClang does not
bloat the binary with per-function prefix words.

For an instrumented translation unit, `ApplyMagicConstant` runs over every
function:
- If the function has a closed variant: stores the closed function pointer (Windows)
  or a relative offset (Linux) with a magic constant in the upper bits. The
  function is also recorded in the `PrefixTiedToClosed` set: the embedded
  reference structurally ties the open function to its closed variant for
  linker ICF purposes, making the unique-asm ICF defeat unnecessary (see
  [ICF Defeat](#9-icf-defeat-defeatthedreadedicf)).
- If the function has no closed variant: no prefix data is attached. The runtime
  therefore treats the absence of the magic prefix in the bytes preceding an open
  function as "no closed variant" (see the collision-risk note below).
- `-autortfm-no-magic-prefix` overrides both cases and stores a zero 64-bit prefix
  on every function instead. This is used for shared objects where relocating an
  absolute closed pointer is not feasible, and it reserves space so the prefix can
  still be updated at runtime without shifting function addresses.

On Windows, the patched `IMAGE_COMDAT_SELECT_ANY` selector in
`lld/COFF/InputFiles.cpp` (see [Platform Differences](#platform-differences))
makes this prefix data sufficient on its own to recover every closed variant
at runtime: when two `linkonce_odr` template instantiations with the same name
collide, the linker keeps the one whose prefix bytes are non-zero. The Windows
build therefore skips emitting the global open-to-closed table that the Linux
build still relies on (see [Global Constructor Injection](#10-global-constructor-injection)).

**Magic constant collision risk.** When closed code calls a function pointer
whose target has no AutoRTFM prefix, `FunctionMapLookupUsingMagicPrefix` (in
`Engine/Source/Runtime/AutoRTFM/Private/FunctionMapInlines.h`) still reads the
eight bytes immediately preceding the entry and inspects the top sixteen bits.
Because the target is stored little-endian, those sixteen bits are the two bytes
that physically precede the entry, so a false positive requires the byte at
`entry-1` to equal `0xA2` and the byte at `entry-2` to be one of `0x71`, `0x72`,
or `0x73` (see the `MagicPrefix` family in `AutoRTFM/Constants.h`). In practice
the byte at `entry-1` is either linker alignment padding (`0xCC` on Windows LLD,
`0x00` or a NOP on ELF) or the last byte of the preceding function's terminating
instruction (`0xC3` for an x86-64 `ret`, `0xD6` for an AArch64 `ret`, `0x14`
through `0x17` for an AArch64 tail branch), none of which is `0xA2`, so a
collision is very unlikely. It is not impossible, because a preceding function
can abut the entry with no padding and end on an arbitrary immediate or
displacement byte. A false positive is always a false *positive* rather than a
missed lookup, since the fast path only ever adds hits; the exhaustive fallback
in `FunctionMapLookup` recovers the correct answer whenever the magic is absent.
The high byte `0xA2` is deliberately chosen to avoid the common padding and
terminator bytes above, and any future change to the constant should preserve
that property.

#### 9. ICF Defeat (`DefeatTheDreadedICF`)

Linker Identical Code Folding (ICF) could merge open functions with identical
bodies, breaking the open-to-closed mapping (two open functions that happen to
have the same body would share a single address, but map to different closed
variants). A common shape of this hazard: an `if (AutoRTFM::IsClosed()) { ... }`
branch constant-folds away in the open compilation, producing identical open
bodies whose closed clones differ (see `Lit/AutoRTFM/Linkage/ICFFoldSafety.cpp`
for the end-to-end link-time verification).

The defeat is unique inline assembly injected at the start of a function,
using a Fibonacci hash of the function name:
- x86: `mov $hash, %eax`
- AArch64: `movz x9, $lo` / `movk x9, $hi, lsl 16`

It is only applied where a closed mapping exists **without** a structural tie
the linker can see (a blanket defeat on every uninstrumented function is not
needed, and restricting it reduced a large server binary by 10.5%). Every
defined function falls into one of these cases:

- **Instrumented clones and synthesized lookup wrappers** (the
  `SkipICFDefeating` set): never receive the defeat asm.
- **No closed mapping** (`MapOpenToClosed` returns null): can fold freely. A
  lookup on the folded address misses for every function that folded into it,
  which is exactly the behavior each of them had individually.
- **Prefix tied to closed** (the `PrefixTiedToClosed` set, populated by
  `ApplyMagicConstant` when it embeds a reference to the closed variant in the
  prefix data): safe to fold without the defeat asm. The reference is part of
  the section contents that linker ICF compares, so two opens can only fold
  when their closed variants are themselves ICF-equivalent - in which case
  folding preserves both the mapping and the behavior. Same-module closed
  clones are additionally emitted into the same ELF section as their open
  function (see [Platform Differences](#platform-differences)), making the
  [open+closed] pair a single atomic unit for ICF.
- **Closed mapping without a structural tie**: receives the unique defeat asm.
  This covers `-autortfm-no-magic-prefix` modules (e.g. Linux shared objects)
  and functions whose prefix data was already claimed by another feature.

**ASan fake-stack suppression (`SuppressAsanFakeStack`).** The AutoRTFM runtime
requires address-taken locals to live on the physical thread stack: it tracks
per-transaction stack ranges to elide write recording for transaction-local
stack memory, and asserts that the frames it inspects lie within the thread's
stack range (e.g. `FContext::Transact`'s `TransactStackStart`).
AddressSanitizer's use-after-return detection (the runtime default on Linux
since compiler-rt 16) breaks that assumption by moving address-taken locals
into a heap-allocated "fake stack" frame - but ASan disables the fake stack
for any function containing inline assembly (`FunctionStackPoisoner`:
`DoStackMalloc &= !HasInlineAsm`), so the blanket defeat asm used to provide
that suppression incidentally. Where the defeat asm is no longer emitted (the
no-closed-mapping and prefix-tied cases above), the pass instead inserts an
empty `asm sideeffect ""` into functions carrying `Attribute::SanitizeAddress`:
it emits zero code bytes and is identical in every function, so linker ICF
folding is unaffected, but it keeps ASan's fake stack disabled. Instrumented
clones are deliberately left alone: they never received the defeat asm, so
they have always been eligible for the fake stack.

#### 10. Global Constructor Injection

A global constructor `__RTFM.$ctor` is created that:
1. Calls `autortfm_check_abi()` with compiler version constants.
2. **Linux only**: Calls `autortfm_register_open_to_closed_functions()` with a
   table of all open-to-closed function pointer pairs. On Windows the
   registration step is skipped entirely: the combination of magic prefix data
   plus the custom `IMAGE_COMDAT_SELECT_ANY` handling in
   `lld/COFF/InputFiles.cpp` (see [Platform Differences](#platform-differences))
   guarantees the linker keeps the prefix-bearing COMDAT variant, so the
   runtime can always recover the closed function via the open function's
   prefix data, with no global fallback table needed.

#### 11. Open Sanitizer (`OpenSanitizerVisitor`)

When `-fsanitize=autortfm` is enabled, the open sanitizer instruments write
operations with calls to `autortfm_sanitizer_open_write(ptr, size)`. This allows the
runtime to detect when the same memory is written in both open and closed code within
a single transaction (a common source of silent rollback failures).

Every function is visited, including closed clones, internal-mode bodies, and
`AutoRTFMNoSanitize` bodies. For each function, the visitor uses one analysis
plus an in-pass bracket walker to determine which instructions need sanitizer
instrumentation:

- `ComputeInstructionModes()` finds instructions in `open` or `disable` mode
  regions (sanitizer-relevant scope).
- `OpenSanitizerVisitor::PrepareBrackets()` walks F in reverse post-order to
  build a per-instruction map identifying the innermost
  `autortfm_disable_sanitizer()` enclosing each instruction (sanitizer-suspended
  scope), and pre-marks brackets as "used" when their interior contains a
  non-no_sanitize call or an instrumentable store/atomic.

An instruction is instrumented iff it is in the first set AND not inside any
bracket. After the visitor walk, `EraseUnusedBrackets()` drops any
`(disable, enable)` pair whose disable was never marked used, so the
runtime-cost of unneeded brackets is paid only when the bracket is doing real
sanitizer-suspension work.

Mode-region scoping:

- **Uninstrumented (open) function variants**: the base mode is `open`, so all
  instructions outside any marker are instrumented. Instructions in `open` or
  `disable` mode regions (from call-site markers or inlined code) are also
  instrumented.
- **Closed clones**: the base mode is `enable`, so instructions outside any
  marker (closed code) are NOT instrumented. Only instructions inside inlined
  `open` or `disable` mode regions (from call-site markers) are instrumented.

No-sanitize bracket pairs are emitted by `EmitSanitizerCalls()` at the
entry/exits of every `AutoRTFMNoSanitize` function. The bracket calls survive
inlining, so when a no-sanitize function body is inlined into another
function, the brackets remain at the inlined boundaries and naturally exclude
the inlined code from sanitizer instrumentation.

Internal-mode functions do not get bracketed. Two complementary
mechanisms keep their writes from being instrumented:
- Each non-inlined internal-mode function is visited with
  `BaseMode=internal`, which is not in `TargetModes={open, disable}`, so
  `ComputeInstructionModes()` returns no instructions for the body.
- For inlined internal bodies, the frontend wraps every
  non-internal -> internal call site (sanitizer-only cells `D x I` and
  `O x I`, in addition to the always-on `E x I`) with
  `begin_mode(internal)` / `end_mode(internal)` markers (see
  [Mode Region Markers](#mode-region-markers)). Once the callee is
  inlined, the markers wrap the inlined region so
  `ComputeInstructionModes()` classifies its instructions as internal
  mode and the visitor skips them.

A nested `open` region inside an `internal` function is still
instrumented (its effective mode is `open`, which is in `TargetModes`).

The open sanitizer is simpler than the closed visitor:
- Only instruments writes (not reads).
- Does not replace instructions, only adds monitoring calls before them.
- Handles stores, atomic operations, and memory intrinsics.
- Skips stack allocas and freshly heap-allocated memory.

---

## Out-of-Tree Sources

All substantive implementation lives under `Engine/Source/Programs/EpicClang/`:

| Path | Purpose |
|------|---------|
| `Source/clang/AutoRTFM/AutoRTFM.h` | Clang-side API: attribute handling, mode queries, CodeGen hooks |
| `Source/clang/AutoRTFM/AutoRTFM.cpp` | Implementation of the above |
| `Source/clang/AutoRTFM/CodeGen.h/.cpp` | Mode region marker emission (call-site and static-local-init brackets) |
| `Source/clang/AutoRTFM/ModeResolution.h/.cpp` | `ModeTracker`: per-TU call-graph harvest, infer resolution, external `disable` mapping, validator |
| `Source/llvm/AutoRTFM/Passes.h` | Pass class declarations (`EarlyPass`, `InstrumentationPass`) |
| `Source/llvm/AutoRTFM/Passes.cpp` | Main pass implementations (~3200 lines) |
| `Source/llvm/AutoRTFM/BasicTypes.h/.cpp` | Cached LLVM type references (`Int8`, `Ptr`, etc.) |
| `Source/llvm/AutoRTFM/CallingConv.td` | X86 callee-saved register set for `AutoRTFM_Access` CC |
| `Source/llvm/AutoRTFM/ClosedInstrumentationVisitor.h/.cpp` | `InstVisitor` for closed function instrumentation |
| `Source/llvm/AutoRTFM/OpenSanitizerVisitor.h/.cpp` | `InstVisitor` for open sanitizer instrumentation |
| `Source/llvm/AutoRTFM/ImportedFunctions.h/.cpp` | Lazy declarations of 40+ runtime API functions |
| `Source/llvm/AutoRTFM/InstrumentedFunctionMap.h/.cpp` | Open<->closed function map: pairs originals with closed variants and classifies each by role (instrumented clone / trampoline / external / self) |
| `Source/llvm/AutoRTFM/ModeStackWalker.h` | RPOT walker that tracks the active mode-marker stack per instruction |
| `Source/llvm/AutoRTFM/ParseExternalMappings.h/.cpp` | Parser for external function mapping files |
| `Source/llvm/AutoRTFM/ForceFixupCall.h/.cpp` | Ensures correct calling convention/attributes on runtime calls |
| `Source/llvm/AutoRTFM/Utils.h/.cpp` | Shared utilities: mode get/set, demangling, allocation analysis |
| `Source/llvm/AutoRTFM/Diagnostics.h` | RAII-based diagnostic emission infrastructure |
| `Lit/` | Compiler test suite (FileCheck-based lit tests) |

The Source files are compiled into the LLVM tree via `PARTIAL_SOURCES_INTENDED`
directives in `llvm/lib/Transforms/Instrumentation/CMakeLists.txt` and
`clang/lib/AST/CMakeLists.txt`.

---

## Naming Conventions

| Pattern | Example | Meaning |
|---------|---------|---------|
| `__RTFM.<name>` | `__RTFM._Z3foov` | Closed variant of function `foo` |
| `__RTFM.$lookup.<name>` | `__RTFM.$lookup._Z3barv` | Lookup-and-cache wrapper for `bar` (variadic functions only; returns a function pointer) |
| `__RTFM.$lookup_and_call.<name>` | `__RTFM.$lookup_and_call._Z3barv` | Fast lookup-and-call wrapper for non-variadic `bar`; uses a must-tail call so the cached-hit path has zero overhead |
| `__RTFM.$lookup_and_call_slow.<name>` | `__RTFM.$lookup_and_call_slow._Z3barv` | Slow path of the above; performs the actual `autortfm_lookup_function` call, stores the result, then tail-calls it |
| `__RTFM.$cached_var.<name>` | `__RTFM.$cached_var._Z3barv` | Global cache for looked-up closed pointer |
| `__RTFM.$ctor` | | Per-TU global constructor |
| `__RTFM.$abi` | | ABI version check function |
| `$autortfm_static_init` | | Extracted static local initializer |
| `autortfm_*` | `autortfm_record_write` | Runtime API function (implemented in the runtime) |
| `autortfm_debug_dump_ir` | | Debug utility: dumps containing function's IR at each pipeline stage |

---

## Platform Differences

| Concern | Windows | Linux / Other |
|---------|---------|---------------|
| Static local init guards | `_Init_thread_header` / `_Init_thread_footer` | `__cxa_guard_acquire` / `__cxa_guard_release` |
| Missing function fallback | `/alternatename` linker directive | `ExternalWeakLinkage` (null check) |
| Magic prefix data | Absolute pointer to closed function | Relative offset (PC-relative) |
| Open-to-closed registration in `__RTFM.$ctor` | Skipped (see Comdat::Any handling below) | `autortfm_register_open_to_closed_functions` with a fallback table |
| Comdat groups | Used for `linkonce_odr` lookup wrappers; `IMAGE_COMDAT_SELECT_ANY` is patched in `lld/COFF/InputFiles.cpp` to prefer the section whose magic prefix data is non-zero, so an instrumented TU's open function wins over a competing uninstrumented copy of the same `linkonce_odr` instantiation | Used on ELF, not on Mach-O |
| ELF section placement | N/A | Closed functions share open function's `.text` section (for prefix data relocations) |

---

## Command-Line Options (LLVM Pass)

| Option | Default | Description |
|--------|---------|-------------|
| `-autortfm-verify` | off | Runs LLVM module verification after each pass phase |
| `-autortfm-no-magic-prefix` | off | Disables prefix data for open-to-closed lookup (for shared objects); the prefix's structural tie to the closed variant is then absent, so functions with a closed mapping receive the unique-asm ICF defeat (see [ICF Defeat](#9-icf-defeat-defeatthedreadedicf)) |
| `-autortfm-closed-static-linkage` | off | Uses static linkage for known closed functions (errors on missing) |
| `-autortfm-error-on-unsupported` | off | Turns unsupported-instruction warnings into errors |
| `-autortfm-enable-redirection-instrumentation` | off | Enables load/store redirection for non-zero address space pointers |
| `-autortfm-no-validate-disabled-calls` | off | Disables compile-time validation of enabled functions calling disabled functions |
| `-autortfm-no-validate-override-modes` | off | Disables compile-time validation that a virtual override's AutoRTFM mode matches its base virtual's mode |
| `-autortfm-no-validate-caller-must-be-enabled` | off | Disables compile-time validation that `AUTORTFM_CALLER_MUST_BE_ENABLED` functions are called only from AutoRTFM-enabled functions |

