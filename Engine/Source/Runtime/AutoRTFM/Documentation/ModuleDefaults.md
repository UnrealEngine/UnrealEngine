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

## Modes

### `AutoRTFMMode.Enabled`

The module is compiled with AutoRTFM instrumentation, and a declaration nothing
else decides the mode of is
[AutoRTFM-enabled](ModesAndAttributes.md#autortfm-enabled). Each such function
gets a closed variant, so it can be called from inside a transaction.

This is what a module gets when it says nothing, unless the rule below applies.

### `AutoRTFMMode.Disabled`

Calling into the module from a transaction is a compile-time error rather than a
runtime failure.

The module is compiled without instrumentation, and the default reaches the
module's consumers through an `AUTORTFM_DISABLE` attribute that UnrealBuildTool
injects into the module's `*_API` define. That covers the module's exports rather
than everything the module declares, so a declaration the module does not export
is still [AutoRTFM-enabled](ModesAndAttributes.md#autortfm-enabled) to a consumer
that can see it, and an `AUTORTFM_ENABLE` or `AUTORTFM_OPEN` annotation inside the
module is silently dead because the passes that would honour it never run.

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
2. An `AUTORTFM_*` attribute on the declaration or on an enclosing class,
   function or namespace.
3. The template and `std::` heuristic, which makes an unannotated function in a
   template context
   [AutoRTFM-inferred](ModesAndAttributes.md#autortfm-inferred) so that its mode
   follows the types it was instantiated with.
4. **The module default.**

Rule 3 sitting above rule 4 is deliberate. A template's mode is a property of its
arguments rather than of where it was written, so a template in a `Disabled`
module still infers, and still lands on disabled wherever it reaches one of that
module's own defaulted functions.

## UnrealBuildTool integration

The mode reaches the compiler in two pieces, neither of which is a description of
the module as a whole.

`Enabled` is the only mode that compiles the module with instrumentation, so
`Disabled` and `Uninstrumented` both turn `-fautortfm` off for it. A module
compiled that way emits no closed variant for anything it defines.

`Disabled` additionally puts `__attribute__((autortfm(disable)))` into the
module's `*_API` define, which is how the mode reaches the consumers that include
the module's headers. A declaration carrying the define is
[AutoRTFM-disabled](ModesAndAttributes.md#autortfm-disabled) wherever it is seen,
so calling it from AutoRTFM-enabled code is a compile-time error. A declaration
without the define is not covered.

## Overall default

`AutoRTFMModuleSettings.GlobalDefaultMode` is the mode that applies wherever nothing more
specific decides one, and it is `Enabled` today. A module whose `.Build.cs` does not
set `AutoRTFM.DefaultMode` reads it, so there is one constant to change when that
answer moves.

One rule sits in front of it. A module that does not set `AutoRTFM.DefaultMode`
gets `AutoRTFMMode.Uninstrumented` when no server target can be deduced for it,
which is the case when any of the following holds:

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
