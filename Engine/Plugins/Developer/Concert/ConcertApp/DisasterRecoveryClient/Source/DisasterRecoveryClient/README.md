---
name: DisasterRecoveryClient
purpose: 'Editor plugin that records transactions to a private Concert session and offers a recovery UI on next editor launch after an unclean shutdown.'
status: deprecated
status_remark: 'plugin ships `IsBetaVersion=true`'
---

## Status

This component is deprecated and not intended for use. It may be removed in the future.

## Dependencies

- Public: `Core`, `CoreUObject`, `Engine`. Private: `ConcertSyncClient` and friends, plus editor / UI modules (`UnrealEd`, `Slate`, `DesktopPlatform`, `ToolWidgets`).
- Must not be depended on by other Concert plugins. The dependency direction is `DisasterRecoveryClient → ConcertSync*`, never the reverse.

## Adding new code

- Any new code? No — the module is deprecated; add only what is needed for build health.
- Fixing a build break? Keep the change minimal and local to this module.
- New recovery functionality? Do not build on this plugin — it may be removed; coordinate with the Concert owners on where it should live instead.

## See also

- `../../../ConcertSync/ConcertSyncClient/README.md` — the sync client that this plugin drives.
- `../../MultiUserClient/Source/MultiUserClient/README.md` — sibling editor plugin that hosts a different role of the same sync client.
