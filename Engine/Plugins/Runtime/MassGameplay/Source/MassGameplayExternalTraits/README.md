---
name: MassGameplayExternalTraits
purpose: 'Deprecated compatibility shim: a single forwarding header redirecting the legacy `MassGameplayExternalTraits.h` include to `Mass/ExternalSubsystemTraits.h` in MassCore.'
status: deprecating
status_remark: 'header deprecated as of 5.6; the module carries no implementation'
---

## Status

The module exists only to keep an old include path compiling. Its sole forwarding header, `MassGameplayExternalTraits.h`, is marked `UE_DEPRECATED_HEADER(5.6, ...)` and forwards to `Mass/ExternalSubsystemTraits.h` (now owned by MassCore). The module object is an empty `IModuleInterface`. The deprecation message names `MassExternalSubsystemTraits.h` (a separate MassEntity shim), but the header forwards to the MassCore path; the canonical include is `Mass/ExternalSubsystemTraits.h`, not either shim. The module can be removed once no consumer includes the shim header.

## Usage Notes

- This module is a removal target and should not gain new code. The trait templates (`TMassExternalSubsystemTraits`, `TMassSharedFragmentTraits`, `TMassFragmentTraits`) live in MassCore; new specializations belong there or next to the type they describe, against a `MassCore` dependency.
- Several modules still list this module as a dependency (`MassSmartObjects`, `MassAIBehavior`, `MassZoneGraphNavigation`); those are stale links to be removed by migrating the include to MassCore, not a reason to keep the module alive.

## Dependencies

Depends only on `Core`, `MassCore`, and `MassEntity`. No dependency should be added; the module is meant to disappear once its consumers move onto `MassCore`.

## See also

- `Engine/Source/Runtime/Mass/MassCore` - canonical home of the trait templates this module's header forwards to.
