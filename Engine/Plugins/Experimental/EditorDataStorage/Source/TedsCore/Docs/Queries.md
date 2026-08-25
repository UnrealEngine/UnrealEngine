# Queries, Processors and Subqueries

A query filters rows by column composition. What you attach to it decides when it runs.

- **Direct query** - runs synchronously when you call `RunQuery`.
- **Processor** (`FProcessor`) - runs every tick, for every matching row.
- **Observer** (`FObserver`) - fires once when a column is added to or removed from a row.
- **Subquery** - has no schedule of its own. It runs only when a parent query invokes it.

## Declaring access

`Select()` declares which columns the callback may touch. That declaration is the contract
the scheduler uses to order processors and to parallelize chunks, so it must be accurate
and minimal.

- `ReadOnly<T>()` for columns the callback only reads, `ReadWrite<T>()` for ones it writes.
- Const-ness in the callback signature must match: `const T&` against `ReadOnly<T>`,
  `T&` against `ReadWrite<T>`. The batch forms are `const T*` and `T*`.
- `.ReadOnly<T>(EOptional::Yes)` declares access to a column that may be absent.
- A presence-only check usually needs no declaration. A processor can call
  `Context.HasColumn<FSomeTag>()` for a tag it never selected.

Every declared column and table widens the query's scheduling footprint and reduces how
much TEDS can run concurrently. Declare the minimum.

`Where()` filters which rows match. Conditions compose with `&&` for all-required and `||`
for at-least-one, from `DataStorage/Queries/Conditions.h`. There is no negation operator, so
an exclusion filter needs the older `Where().None<T>()` chain, which also carries the value
tag and `UEnum` filter overloads. That chain is not deprecated and you will see it
throughout the engine.

## Processors and observers

```cpp
// Observer: fires once when the tag is first added to a row.
DataStorage.RegisterQuery(
    Select(
        TEXT("MyPlugin: Watch items"),
        FObserver::OnAdd<FMyPluginItemTag>(),
        [](IQueryContext& Context, RowHandle Row, const FMyPluginLabelColumn& Label)
        {
            UE_LOGF(LogTemp, Log, "New item: %ls", *Label.Label);
        })
    .Where(TColumn<FMyPluginItemTag>())
    .Compile());

// Processor: runs every tick for all matching rows.
DataStorage.RegisterQuery(
    Select(
        TEXT("MyPlugin: Tick items"),
        FProcessor(EQueryTickPhase::PrePhysics,
            DataStorage.GetQueryTickGroupName(EQueryTickGroups::Default)),
        [](IQueryContext& Context, RowHandle Row, const FMyPluginLabelColumn& Label)
        {
            // ...
        })
    .Where(TColumn<FMyPluginItemTag>())
    .Compile());
```

If a callback touches Slate or other state that is not thread-safe, pin it with
`.SetExecutionMode(EExecutionMode::GameThread)` on the `FProcessor`.

Structural changes issued from a callback - adding or removing columns and rows - are
deferred to the end of the phase. They never apply inline.

## Subqueries

A callback may only touch columns on the row it is currently iterating. Reaching a
different row - a referenced row, a parent, the next node in a chain - requires declaring
that second access up front as a subquery. This is the only legal way to do it; capturing
the provider and calling `GetColumn` on another row bypasses the scheduler's contract.

```cpp
// 1. Register the access you need on the other row as a plain Select query.
//    No FProcessor or FObserver: a subquery is never scheduled on its own.
QueryHandle ReadRef = DataStorage.RegisterQuery(
    Select()
        .ReadOnly<FMyDataColumn>()
    .Where(TColumn<FMyDataTag>())
    .Compile());

// 2. Attach it to the parent. The ORDER of SubQuery() calls defines the runtime index.
DataStorage.RegisterQuery(
    Select(TEXT("Fill widget from referenced row"),
        FProcessor(EQueryTickPhase::FrameEnd,
            DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncWidgets))
            .SetExecutionMode(EExecutionMode::GameThread),
        [](IQueryContext& Context, FMyWidgetColumn& Widget,
           const FTypedElementRowReferenceColumn& Ref)
        {
            // 3. Run subquery index 0 against the exact referenced row.
            Context.RunSubquery(0, Ref.Row, CreateSubqueryCallbackBinding(
                [&Widget](ISubqueryContext&, RowHandle, const FMyDataColumn& Data)
                {
                    Widget.Update(Data.Value);
                }));
        })
    .Where(TColumn<FMyWidgetTag>())
    .DependsOn().SubQuery(ReadRef)               // index 0
    .Compile());
```

Subqueries run synchronously and inline, on the same thread as the parent chunk. They are
never scheduled separately.

### The three forms of RunSubquery

All three are on `IQueryContext` and return `FQueryResult`.

| Form | Behavior |
| --- | --- |
| `RunSubquery(Index)` | Counts matching rows. No callback, no column access. The cheapest probe. |
| `RunSubquery(Index, Callback)` | Iterates every matching row. A full scan of the result set. |
| `RunSubquery(Index, Row, Callback)` | Targets one row, and only if its table matches the subquery. The join form, and the workhorse. |

The single-row form rejects cheaply: a non-matching table short-circuits without invoking
the callback, at roughly the cost of a table check.

### Callback signatures

`CreateSubqueryCallbackBinding` accepts any of these, validated at compile time:

```
void([const]Column&...)
void(RowHandle, [const]Column&...)
void(ISubqueryContext&, [const]Column&...)
void(ISubqueryContext&, RowHandle, [const]Column&...)
void(ISubqueryContext&, [const]Column*...)               // batch form
void(ISubqueryContext&, const RowHandle*, [const]Column*...)
```

The leading `ISubqueryContext&` and `RowHandle` are both optional. The callback's column set
must be a subset of what the subquery declared. Columns are matched by type, not by position,
so they may appear in any order and need not start from the query's first selected column.

### ISubqueryContext is narrower

`ISubqueryContext` has the common environment operations: `AddColumns` / `RemoveColumns`,
`AddRow` / `RemoveRow`, `HasColumn`, `IsRowAvailable` / `IsRowAssigned`, `GetParentRow` /
`SetParentRow`, `PushCommand`, `GetColumn`.

It does not have `GetDependency`, `RunQuery`, or `RunSubquery`. Subqueries cannot nest, and
you cannot fetch subsystem dependencies inside one. Restructure into sibling subqueries on
the parent instead.

## FQueryResult

```cpp
struct FQueryResult final
{
    enum class ECompletion
    {
        Fully,            // ran to completion
        Partially,        // hit a problem partway through
        Unsupported,      // back-end can't run this query here
        Unavailable,      // the query handle is no longer valid
        Incompatible,     // callback columns or access don't match the subquery
        MissingDependency // a declared dependency couldn't be retrieved
    };

    std::atomic<uint32> Count{ 0 };
    ECompletion Completed{ ECompletion::Unavailable };
};
```

For the single-row form `Count` is 0 or 1 and tells you whether the row matched.

## Failure modes

- **The callback silently never fires.** Almost always `ECompletion::Incompatible`: the
  callback asked for a column the subquery didn't declare, or took `T&` against a
  `ReadOnly<T>` declaration. Check `Result.Completed` and `Result.Count` rather than
  assuming the callback ran.
- **Wrong subquery runs.** The index is the registration order in `DependsOn()`. Use named
  `constexpr int32` constants; an off-by-one either runs the wrong subquery or returns
  `Incompatible`.
- **O(N*M) scans.** The all-rows form scans the subquery's entire result set. Calling it
  once per parent row multiplies out. Use the single-row form for joins and reserve the
  all-rows form for genuine visit-everything passes.
- **No parallelism inside a subquery.** A parent using `ParallelizeChunks` still runs its
  subqueries serially within each chunk. The declared access is what keeps that safe.
- **Stashed column pointers.** References and pointers handed to a callback are valid only
  for that callback. Copy the value out if you need it later.
- **A processor attached to a subquery.** Never attach `FProcessor` or `FObserver` to a
  query intended as a subquery. It is driven solely by its parent.

## See also

- `CodingGuide.md` - the rule against random-access reads inside callbacks.
- `GettingStarted.md` - defining columns and registering tables.
