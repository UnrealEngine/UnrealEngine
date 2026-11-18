# AutoRTFM module default modes

## About

Every function compiled with AutoRTFM instrumentation has an
[AutoRTFM mode](ModesAndAttributes.md#autortfm-modes). Most code carries no
`AUTORTFM_*` attribute, so its mode comes from a default, and that default is a
property of the module the code was written in.

A module chooses its default with the `AutoRTFM.DefaultMode` property in its
`.Build.cs`:

```c#
AutoRTFM.DefaultMode = AutoRTFMMode.Disabled;
```

The default is published to every module that includes the module's headers, so
the mode a declaration ends up with is the same wherever it is compiled from.

Everything below describes a target that sets
`AutoRTFM.EnableModuleDefaults`. A target that does not gets the narrower
mechanism described under
[Targets that have not enabled module defaults](#targets-that-have-not-enabled-module-defaults).

## Modes

### `AutoRTFMMode.Enabled`

The module is compiled with AutoRTFM instrumentation, and a declaration nothing
else decides the mode of is
[AutoRTFM-enabled](ModesAndAttributes.md#autortfm-enabled). Each such function
gets a closed variant, so it can be called from inside a transaction.

This is what a module gets when it says nothing, unless the rule below applies.

### `AutoRTFMMode.Disabled`

The module is compiled with AutoRTFM instrumentation, and a declaration nothing
else decides the mode of is
[AutoRTFM-disabled](ModesAndAttributes.md#autortfm-disabled). No closed variant is
generated for it, and calling it from AutoRTFM-enabled code is a compile-time
error rather than a runtime failure.

Instrumentation stays on, which is the point of the value rather than an
incidental detail. The default only decides what *unannotated* code means, and a
module is free to mark individual functions and classes `AUTORTFM_ENABLE` or
`AUTORTFM_OPEN`. Those exceptions only work if the module is instrumented,
because an `AUTORTFM_ENABLE` function needs its closed variant emitted and an
address-taken `AUTORTFM_OPEN` one needs its mode trampoline. The frontend
validators also run over the module's own code, so mistakes inside the module are
reported where they are made.

Pick this for a module that transactional code has no business calling into.

### `AutoRTFMMode.Uninstrumented`

**Deprecated. Do not use for new code.**

The module is compiled *without* AutoRTFM instrumentation, and its declarations
still publish
[AutoRTFM-enabled](ModesAndAttributes.md#autortfm-enabled) to every module that
includes its headers, even though no closed variant of any of them exists. Two
things follow, and both are bugs waiting to be found:

- Calling into the module from a transaction compiles, then fails at runtime when
  the closed-variant lookup finds nothing.
- Any `AUTORTFM_ENABLE` or `AUTORTFM_OPEN` annotation inside the module is
  silently dead, because the passes that would honour it never run.

The value exists only so that modules can be moved to `Disabled` one at a time
instead of the whole tree at once, and it will be removed once none are left.
Moving a module off it means switching to `Disabled` and fixing the compile
errors that surfaces.

## What the default applies to

The default decides the mode of a declaration only when nothing else does. In
full, the mode of a declaration is settled by the first of these that applies:

1. A lambda's compiler-synthesized special members, which are always
   [AutoRTFM-inferred](ModesAndAttributes.md#autortfm-inferred).
2. An `AUTORTFM_*` attribute on the declaration itself.
3. The template and `std::` heuristic, which makes an unannotated function in a
   template context
   [AutoRTFM-inferred](ModesAndAttributes.md#autortfm-inferred) so that its mode
   follows the types it was instantiated with. It applies only where the outer
   mode, the mode rule 4 would give, is enable.
4. **The outer mode**, which is the mode of an `AUTORTFM_*` attribute on the
   nearest enclosing class, function or namespace, or **the module default**
   where there is none.

Inference can only move a function from its outer mode towards disable, so it
has nothing to offer where the outer mode is already disable. A template written
in a `Disabled` module is disabled like the rest of the module's code, whatever
it is instantiated with, unless it or an enclosing class or function says
otherwise. A template written in a module that defaults to `Enabled`, or in the
standard library, still infers its mode from the types it is instantiated with,
and so lands on disabled wherever it reaches a disabled function. So does a
template member of a class marked `AUTORTFM_ENABLE` in a `Disabled` module,
because the class gives it an enabled outer mode.

An explicit specialization (`template<> ...`) is the exception, because it is
written for one concrete set of arguments and has nothing to adapt to. Rule 3
does not apply to it, so an unannotated one takes its outer mode like
any other code. The same goes for the members of an explicitly specialized class
and for an explicitly specialized member of a class template. This also keeps
the mode identical in every translation unit, since an explicit specialization
is often declared in a header and defined in a single `.cpp`, and only that
translation unit could infer anything from its body.

The default covers everything the module owns, including its generated code. A
declaration produced by UnrealHeaderTool or by the Verse native interface
generator gets the same default as the hand-written code it belongs with.

Compiler builtins sit outside all of this. A builtin such as `__builtin_va_start`
belongs to no module, so it keeps the [overall default](#overall-default) wherever
the code that uses it was written. A `Disabled` module can therefore use one from
an `AUTORTFM_ENABLE` function of its own, and its using one does not make that
builtin something the rest of the build can no longer call.

Where a function or class is declared more than once, it is the *first*
declaration that decides which module's default applies. That keeps a header's
answer and its `.cpp`'s answer the same, and it means a type forward-declared in
one module and defined in another takes the default of the module holding the
forward declaration.

## UnrealBuildTool integration

UnrealBuildTool writes one `.adm` file per module into the module's intermediate
directory, next to its `Definitions.h`. Each file lists, for every module whose
headers the module can include, the AutoRTFM mode that module publishes and the
directories it owns. The file is passed to the compiler with
`-autortfm-module-defaults`, alongside the
[external mapping files](ExternalMappings.md), and is a build dependency of every
compile action in the module, so changing a module's default rebuilds the modules
that can see it.

Each directory is written the way UnrealBuildTool writes it in the include-path
arguments, since that is how the compiler names the files it matches against the
list. Under Unreal Build Accelerator's virtual filesystem that means a directory
under the project directory is written through the project's own virtual roots,
because every compile environment that reaches it maps those roots. The project
has a root for the project directory and roots for the target's intermediate and
generated code directories in it. A directory
under a module's `ExtraRootPath` appears twice, once through that root and once
by its host path, because a module can reach it either way.

A file that no listed module owns, and that is not a system header, is a build
error: the compiler was told what this translation unit can see and the file is
not in it, which almost always means a module dependency is missing from a
`.Build.cs`. Without the check, such a declaration would quietly take the
`Enabled` default and disagree with the mode published by the module that really
owns it. `CppCompileWarningSettings.AutoRTFMUndeclaredDefaultModeWarningLevel`
controls the severity, on a target or on an individual module, and
`-Wno-autortfm-undeclared-default-mode` switches the diagnostic off.

A declaration in such a file still needs a mode, and it takes the `Enabled`
default as a stand-in. A build reports the mode errors that follow from it along
with the undeclared file, since the file is the fault to fix.

Toolchain headers and the platform SDK reach the compiler through `-isystem` or
`/imsvc`, so they are system headers, belong to no module, and are exempt. A
module whose own public headers are exposed as a system include path is still
covered by its own entry, because a declared directory is matched before the
exemption is considered.

Third-party code is a category of its own. A library under a `ThirdParty` source
directory normally has a `.Build.cs`, and its module owns its directories like any
other module, but a header-only drop has none. There is then no module to
attribute its declarations to, and yet the `Engine/Source` include path that every
module is given makes it includable from anywhere. UnrealBuildTool therefore lists
every third-party library directory that holds no `.Build.cs` in every `.adm` it
writes, at the mode described under [Overall default](#overall-default) below.
Giving the library a `.Build.cs` is what it takes to publish something else for it,
and doing so takes the directory out of that list, because it then has a module
like any other.

`Engine/Source/Programs/EpicClang/Docs/AutoRTFM.md` documents the file format and
how the compiler matches a file against it.

### Directories a `.Build.cs` puts on the include path

A module's own directories are not the only place its translation units read
headers from. A `.Build.cs` can add anything it likes to `PublicIncludePaths`,
`InternalIncludePaths` or `PrivateIncludePaths`, and those directories need
covering too. UnrealBuildTool looks at all three, treating them alike, and each
one leads to one of three outcomes.

**The directory has a module somewhere beneath it, so nothing is written.** Such
a path is larger than the module that added it, and a line for it would answer
for files that module does not own. The `Engine/Source` path every module is
given is the case that matters, since one line for it would cover the whole
engine, and a multi-module plugin's `Source` directory is the same shape. This is
the outcome that keeps the diagnostic useful, because an `#include` that reaches
another module's header by spelling out a path under `Engine/Source` still has
nothing to resolve to and is still reported.

**The directory is inside some module's tree, so that module's own line is
written into this module's `.adm`.** The line is the one the owning module's own
file carries, character for character, so a header reached this way has the same
mode as it does anywhere else. Writing a line of the adding module's own instead
would let the two disagree, which is the thing this whole mechanism exists to
prevent. This is what lets a module read another's headers through an explicit
include path without declaring a dependency on it, which is how an optional
plugin is picked up when its source happens to be present. What it gives up is
using the AutoRTFM diagnostic to notice an undeclared dependency of that shape,
which is a fair trade, because putting the path in a `.Build.cs` is a deliberate
act rather than an oversight.

**No module owns it and it spans none, so the module that added it owns it.**
This covers a plugin's own third-party tree, an SDK's include directory, and
headers shared with the shader compiler. The module that added the path is the
right answer rather than an arbitrary one, because a public include path travels
exactly as far as a dependency on the module declaring it does, so every
translation unit the directory reaches already has that module in its `.adm`.

Where two modules add the same directory and publish different modes, or where
one such directory sits inside another that publishes a different mode,
UnrealBuildTool fails the build rather than pick one, because the mode would
otherwise change partway down a tree that no `.Build.cs` describes.

### Compile databases

`-Mode=GenerateClangDatabase` writes one `.adm` file per target instead of one per
module. It is named after the target, sits in the target's intermediate directory,
and holds the lines of every module in the target. Every command the target
contributes to the database names it.

The reason is how a language server such as clangd treats a header. A header has
no entry of its own in the database, so clangd borrows the command of a file that
it has seen include the header, or failing that, of whichever source file has the
most similar path. The second can belong to a module that cannot see the header,
and that module's own `.adm` would have no line for it. The target's file has a
line for every directory the target owns, so the header gets its own module's mode
whichever of the target's commands was borrowed. A directory never has two modes
within a target, so combining the target's lines cannot introduce a disagreement.

The files are kept per target rather than merged across the targets of a database,
because the checks that keep a directory to one mode only run within a target. Two
targets can legitimately describe the same tree differently, so a header compiled
under a command borrowed from another target can still find no line for its
directory.

The database lowers the undeclared-mode diagnostic to a warning, because a header
can still be compiled under a command that cannot see it, as above. The diagnostic
gives up its other job here, since the target's file cannot tell which modules a
given translation unit is allowed to see, so a missing `.Build.cs` dependency is
only reported by a real build. A mode error that rests on the stand-in default
says nothing about the code in that case, so Clangd does not report it, and the
diagnostic carries a note saying so. That covers a call to a
disabled function from a function the stand-in enables, and a virtual override
check where either side's mode is the stand-in. A mode written as an
`AUTORTFM_*` attribute on the declaration or an enclosing one is not a stand-in,
and is checked as usual.

## Targets that have not enabled module defaults

`TargetRules.AutoRTFM.EnableModuleDefaults` is what turns the `.adm` files and the
`-autortfm-module-defaults` switch on for a target, and it is off by default while
targets are moved over one at a time. It goes away once every target that sets
`bUseAutoRTFMCompiler` sets it too.

Without it a module's default still comes from `AutoRTFM.DefaultMode`, but it
reaches the compiler through two narrower mechanisms and no `.adm` file is written.

`Enabled` is then the only mode compiled with instrumentation, so `Disabled` turns
`-fautortfm` off for the module along with `Uninstrumented`. A module compiled that
way emits no closed variant for anything it defines, and an `AUTORTFM_ENABLE` or
`AUTORTFM_OPEN` annotation inside it is silently dead.

`Disabled` additionally puts `__attribute__((autortfm(disable)))` into the module's
`*_API` define, which is how the mode reaches the consumers that include the
module's headers. That covers what the module exports rather than everything it
declares, so a declaration without the define is still
[AutoRTFM-enabled](ModesAndAttributes.md#autortfm-enabled) to a consumer that can
see it.

## Overall default

`AutoRTFMModuleSettings.GlobalDefaultMode` is the mode that applies wherever nothing more
specific decides one, and it is `Enabled` today. A module whose `.Build.cs` does not
set `AutoRTFM.DefaultMode` reads it, and so does a third-party directory that has no
`.Build.cs` to set it, so an undeclared module and an undeclared directory always
answer alike and there is one constant to change when that answer moves.

One rule sits in front of it for modules. A module that does not set
`AutoRTFM.DefaultMode` gets `AutoRTFMMode.Uninstrumented` when no server
target can be deduced for it, which is the case when any of the following holds:

- The module has `SupportedTargetTypes` specified and `TargetType.Server` is not
  one of them.
- The module is part of a plugin where the module has a `"Type"` that is one of
  `"Editor"`, `"EditorAndProgram"`, `"EditorNoCommandlet"` or `"UncookedOnly"`.
- The module is part of a plugin where the module has a `"TargetAllowList"` that
  does not include `"Server"`.
- The module is part of a plugin where the module has a `"TargetDenyList"` that
  includes `"Server"`.

Otherwise it gets `GlobalDefaultMode`. That rule goes away with `Uninstrumented`,
which is the value it exists to select, and `GlobalDefaultMode` is then the whole
of the answer for anything that declares nothing.
