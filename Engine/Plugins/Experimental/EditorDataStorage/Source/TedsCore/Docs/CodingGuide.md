# TEDS Coding Guide

Conventions for writing TEDS integrations, grounded in the `ICoreProvider` API contract.
Each section states a rule, why it holds, and what to write instead.

## Column access inside query callbacks

**Rule:** inside a query callback - a processor, observer, or subquery lambda - never use
the random-access `ICoreProvider` API. Do not capture the provider and call
`DataStorage->GetColumn<T>(Row)` or `DataStorage->HasColumns<T>(Row)`. Read through the
callback's context instead: `Context.GetColumn<T>()` and `Context.HasColumn<T>()`.

**Why:** a query declares its column access up front so TEDS and Mass can schedule it and
parallelize chunks safely. Random access from inside the callback reads memory the
scheduler was never told about. It usually appears to work, which is what makes it
dangerous: the resulting bugs are timing-dependent and hard to trace. The engine team
intends to close this hole, so code relying on it will break.

**What to write instead:**

- **Current row:** `Context.GetColumn<T>()` / `Context.HasColumn<T>()`. Declare the access
  on the query as `.ReadOnly<T>(EOptional::Yes)` when the column may be absent. A
  presence-only check often needs no declaration at all - a processor can call
  `Context.HasColumn<FSomeTag>()` for a tag it never selected. Note that the no-argument
  `HasColumn<T>()` resolves against the *table* the current chunk belongs to, not the
  individual row, so every row in the chunk answers the same. That is what makes it cheap:
  it is a single Mass archetype probe.
- **A different row:** run a subquery against that row and read through its
  `ISubqueryContext`. Do the read there and capture the resulting *value* forward, rather
  than threading a row handle and the provider down into the next stage.
- **Something no context can express:** push a command. See below.

**Exception:** code that is not a scheduled query callback may use the random-access API
freely. Widget constructors (`CreateWidget`, `FinalizeWidget`), context-menu builders, and
one-off UI helpers are all fine. The rule is specific to processor, observer, and query
execution.

### Worked example

A widget-sync processor decides per row whether to show an icon, based on tags on the
*object* row, then reads a state column on a different *package* row.

Illegal - random access inside the callback:

```cpp
Context.RunSubquery(1, SCCRowHandle, CreateSubqueryCallbackBinding(
    [&Widget, &DataStorage, ObjectRowHandle](ISubqueryContext& Context)
    {
        if (Context.HasColumn<FSccStateDirtyTag>())
        {
            // DataStorage->HasColumns(...) inside a query callback - illegal
            const bool bShow = DataStorage->HasColumns<FTedsPrimaryPackageObjectTag>(ObjectRowHandle)
                             || DataStorage->HasColumns<FWorldTag>(ObjectRowHandle);
            UpdateWidget(Widget, bShow ? Context.GetColumn<FSccStateColumn>() : nullptr);
        }
    }));
```

Legal - decide on the object row through its own subquery context, then capture the result:

```cpp
Context.RunSubquery(0, ObjectRowHandle, CreateSubqueryCallbackBinding(
    [&Context, &Widget](ISubqueryContext& ObjectContext, RowHandle, const FTypedElementPackageReference& PackageReference)
    {
        // Presence-only checks on the subquery's current (object) row - no provider needed
        const bool bShow = ObjectContext.HasColumn<FTedsPrimaryPackageObjectTag>()
                        || ObjectContext.HasColumn<FWorldTag>();

        Context.RunSubquery(1, PackageReference.Row, CreateSubqueryCallbackBinding(
            [&Widget, bShow](ISubqueryContext& Context)
            {
                if (Context.HasColumn<FSccStateDirtyTag>())
                {
                    UpdateWidget(Widget, bShow ? Context.GetColumn<FSccStateColumn>() : nullptr);
                }
            }));
    }));
```

### Deferring work a context cannot express

Some operations exist only on `ICoreProvider`. A context can walk *up* a hierarchy with
`GetParentRow`, but there is no context equivalent of `IterateChildren` or `WalkDepthFirst`.
For those, push a command. `PushCommand` is declared on `ICommonQueryContext`, so it is
available from `IQueryContext`, `ISubqueryContext`, and `IDirectQueryContext`. TEDS runs the
command later, outside any query callback, where the random-access API is legal again.

```cpp
Context.PushCommand([Row, &DataStorage]()
{
    if (!DataStorage.IsRowAvailable(Row))
    {
        return;
    }
    const FHierarchyHandle Hierarchy = DataStorage.FindHierarchyByName(HierarchyName);
    DataStorage.IterateChildren(Hierarchy, Row,
        [&DataStorage](const ICoreProvider&, RowHandle Child)
        {
            DataStorage.AddColumn<FMyTag>(Child);
            return true;
        });
});
```

Four things to get right:

1. **It is a deferral, not an escape hatch.** The command does not run inside the callback,
   so you cannot read a result back into it. For a processor it runs at the end of the tick
   phase, after Mass has applied that phase's deferred column changes, so other processors
   in the same phase will not see its effects. For a direct query or an observer fired by an
   `ICoreProvider` call, it runs as soon as the outermost TEDS call unwinds.
2. **The command takes no arguments.** It gets no context and no provider. Capture an
   `ICoreProvider&` that outlives the frame, or re-resolve inside the command with
   `GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName)`.
3. **Re-validate everything.** Rows can be destroyed between the push and the flush. Start
   with `IsRowAvailable` or `IsRowAssigned`, and hold UObjects through `TWeakObjectPtr`.
4. **Do not use it to dodge a declaration you could make.** If the column is on the current
   row or reachable through a subquery, declare it. Commands are for work a context
   genuinely cannot express.

It is safe because it runs with no query executing, not despite it. Both flush points
guarantee that: the scope-exit path only flushes once the outermost call unwinds, and phase
finalization asserts no TEDS work is in flight and holds the global exclusive lock. Touching
undeclared rows and columns there cannot race the scheduler.

TEDS uses the pattern on itself. `Context.SetParentRow` and `Context.SetRelation` are
implemented as pushed commands, and TedsAlerts ships an `IQueryContext&` overload of every
alert function that just defers to the `ICoreProvider&` overload.

## Adding a column type is idempotent, adding a value is not

TEDS' column API is declarative. You tell a row which columns it should carry and TEDS
reconciles the row to that state. What "reconcile" means depends on whether the add supplies
data:

- `AddColumn(Row, ColumnType)` and `AddColumn<FMyColumn>(Row)` add the column type only. If
  the row already has it, nothing happens and the existing value is left alone.
- `AddColumn(Row, FMyColumn{...})` adds the column *and writes the value*. If the row
  already has the column, your value replaces the one that was there.
- `RemoveColumn` removes a column, or does nothing if it is already removed.
- The batch forms `AddColumns` / `RemoveColumns` carry no data, so re-adding a set the row
  already has is a cheap no-op.

So do not guard a type-only add with an existence check:

```cpp
// Redundant - the check does no useful work.
if (!DataStorage.HasColumns<FMyColumn>(Row))
{
    DataStorage.AddColumn<FMyColumn>(Row);
}

// Idiomatic - just write the column.
DataStorage.AddColumn<FMyColumn>(Row);
```

### When a guard is warranted

Reach for `HasColumns` only when re-adding would disrupt data you want to keep.

**A data-bearing add overwrites.** `AddColumn(Row, FMyColumn{...})` re-initializes the
column if it already exists, writing your new value over the old one. That holds on every
path: from the provider, and from a query context, where the write lands when the deferred
commands flush. Guard it when you want to add only if absent:

```cpp
if (!DataStorage.HasColumns<FMyColumn>(Row))
{
    DataStorage.AddColumn(Row, FMyColumn{ .Value = Default });
}
```

Adding just the type, `AddColumn<FMyColumn>(Row)`, never touches existing data, so it
needs no guard.

**One exception to that, on dynamic columns.** The query-context form
`Context.AddColumn<FMyTemplate>(Row, Identifier)` takes no value and reads like a type-only
add, but it resets an existing column to a default-constructed value when the deferred
commands flush. The identically spelled provider call,
`DataStorage.AddColumn<FMyTemplate>(Row, Identifier)`, preserves the data.

**Value tags do not overwrite.** A row holds at most one value per value-tag type.
`AddColumn(Row, ValueTag, NewValue)` on a type already set to a different value does
nothing and logs `Changing shared fragment value of entities is not supported`. Changing a
value tag today means `RemoveColumn` on the tag first, then adding the new value. The enum
forms, `AddColumn(Row, EMyEnum::Value)`, are value tags underneath and behave the same. The
API notes this replace-transparently behavior is likely to change, so keep such code easy
to simplify later.

### Naming split

- On `ICoreProvider` the existence check is the variadic `HasColumns`:
  `HasColumns<FA, FB>(Row)`. There is no singular `HasColumn` there.
- Inside a query or subquery callback, the context exposes the singular `HasColumn`, both
  no-argument and row-taking.

Callbacks written against the newer capability-composed contexts, `TQueryContext<...>` and
`TConstQueryContext<...>`, have no `HasColumn` at all. Filter predicates built with
`BuildConstQueryFunction` land here. Add the `CurrentTableInfo` capability and call
`Context.CurrentTableHasColumns<FSomeTag>()` instead; it is the same archetype probe under a
clearer name. `TableInfo`'s `TableHasColumns<T>(TableHandle)` is the arbitrary-table form and
needs a handle. `CurrentRowHasColumns` and `CurrentBatchTableHasColumns` are deprecated as of
5.8 in favor of `CurrentTableHasColumns`.

## Deferred structural changes

Adding or removing columns and rows from inside any query or subquery callback is deferred
to the end of the phase. It is never applied inline. Code that adds a column and then
immediately reads it back in the same callback will not see it.

## Invalid rows are silent

Operations on an invalid row are no-ops by design, not assertions. That keeps callers free
of defensive checks on the hot path, but it also means a stale handle produces no
diagnostic. Where your logic depends on a row actually being present, test it:

- `IsRowAvailable()` - the handle is reserved and valid.
- `IsRowAssigned()` - the row is in a table and its columns are accessible.

The two differ during deferred registration. See `Compatibility.md`.

## Declare the minimum access

Every column and table a query declares is folded into its scheduling footprint, and so is
everything its subqueries declare. A wide footprint reduces how many other processors TEDS
can run concurrently. Declare only the columns you use, and mark them `ReadOnly` unless
the callback writes. Const-ness in the callback signature must match the declared access:
`const T&` against `ReadOnly<T>`, `T&` against `ReadWrite<T>`.

## See also

- `Queries.md` - query construction, subquery forms, and the failure modes.
- `GettingStarted.md` - a first integration end to end.
