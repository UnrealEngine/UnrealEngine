---
name: 'TedsCore'
purpose: 'Implements the editor-only TEDS providers backed by Mass.'
status: 'experimental'
status_remark: 'Provider interfaces are still changing.'
---

## Status

The EditorDataStorage is in use heavily in the editor.  Some example tools that the EditorDataStorage system is used:
* Outliner
* ChaosVisualDebugger
* Drag-Drop operations
* Subobject Editor
* Verse Editor Integration
* Source Control
* Content Browser
* Interactive Tools Framework

The provider interfaces are still changing. Expect source changes when moving between engine versions.

## Usage Notes

Use the provider interfaces in `TypedElementFramework`. TedsCore implements them. Other modules shouldn't include its implementation types.

A provider lookup can return null when `TEDS.Enable` is off or when the process is a commandlet. Check before use.

Don't call the random-access `ICoreProvider` API from inside a query callback. A processor, observer, or subquery lambda reads through its context instead: `Context.GetColumn<T>()` and `Context.HasColumn<T>()`. Capturing the provider and calling `GetColumn` or `HasColumns` on a row usually appears to work, but it bypasses the column access footprint TEDS and Mass schedule against. Declare optional access as `.ReadOnly<T>(EOptional::Yes)`; presence-only checks often need no declaration at all. To reach a different row, run a subquery and capture the resulting value forward rather than passing a row handle and the provider down. Code that isn't a scheduled callback, such as a widget constructor or a context-menu builder, may use the random-access API freely.

Adding a column type is idempotent, adding a column value is not. `AddColumn<FMyColumn>(Row)` on a row that already has the column does nothing, so a `HasColumns` guard in front of it is dead code. `AddColumn(Row, FMyColumn{...})` writes its value over whatever was there, so guard that one when you only want to fill in a default. Value tags go the other way: adding a different value for a type that's already set does nothing and logs a warning, so changing one requires `RemoveColumn` first.

Watch the naming split. `ICoreProvider` exposes the variadic `HasColumns`. A query context exposes the singular `HasColumn`, which resolves against the current table rather than the individual row. The capability-composed `TQueryContext` and `TConstQueryContext` have neither; they use `CurrentTableHasColumns`.

Adding or removing columns and rows from inside a query callback is deferred to the end of the phase. It never takes effect inline.

Operations on invalid rows are silent no-ops rather than assertions. Check `IsRowAvailable()` or `IsRowAssigned()` when your logic depends on a row existing.

Garbage collection and level unloading can remove rows for compatible objects. Revalidate cached row handles before use. `AddCompatibleObject` also defers most of its work, so the handle is usable immediately but the row isn't assigned to a table until the next compatibility tick.

Scope rows have no automatic cleanup, so whoever adds one removes it. Scope lives in thread-local storage behind an RAII guard, so it isn't set inside Slate input handlers, tick and paint callbacks, ticker delegates, or task graph jobs. Reads there return null without warning. Capture the row handle and push it again inside the callback.

Every column and table a query declares, including those reached through its subqueries, widens that query's scheduling footprint and reduces how much TEDS runs concurrently. Declare the minimum set and use `ReadOnly` where a callback doesn't write.

## Testing

Tests live in `Tests/` and compile when `WITH_TESTS` is enabled.

For editor tests, open `Tools > Session Frontend > Automation` and run the `Editor.DataStorage` filter.

The command buffer and scratch buffer tests use Catch2. Run them with a low-level test target that includes TedsCore.

There's no module test coverage for compatibility registration against live actors. Those tests need editor automation and a live editor world.

## Dependencies

TedsCore is editor-only. If code must run in a cooked build, put it in `TypedElementFramework` or another runtime module.

## Adding new code

- Changing a provider interface or shared TEDS type? Make the change in `TypedElementFramework`. Keep the implementation here.
- Used only by TedsCore? Put it in `Private/`.
- Sharing an implementation detail with named engine modules? Use `Internal/` only when `Private/` cannot serve them. TedsCore doesn't have an `Internal/` directory today.
- Adding a column or tag type? Derive from the TEDS column and tag bases, not from a Mass fragment or tag. A new base type also has to be registered where TedsCore rewrites reflected base types at startup, or Mass will reject it.
- Adding a Slate widget or widget factory? Put it in TedsUI.

## Deviations

- TEDS columns and tags don't inherit from Mass types in C++. TedsCore changes their reflected base types at startup so Mass recognizes them. Reason: the public TEDS types shouldn't depend on Mass.

## See also

- `Docs/CodingGuide.md` - Conventions and API contracts to follow when writing TEDS code.
- `Docs/GettingStarted.md` - Columns, tables, factories, and a first working integration.
- `Docs/Queries.md` - Processors, observers, direct queries, and subqueries.
- `Docs/Relations.md` - Typed edges between rows, and the hierarchy backends.
- `Docs/Compatibility.md` - Bringing UObjects and Actors into TEDS rows.
- `Docs/Scopes.md` - Contextual data propagation over a scope hierarchy.
- `Engine/Source/Runtime/TypedElementFramework` - Public provider interfaces and shared TEDS types.
- `Engine/Plugins/Experimental/EditorDataStorage/Source/TedsUI` - Slate widgets and widget factories for TEDS data.
