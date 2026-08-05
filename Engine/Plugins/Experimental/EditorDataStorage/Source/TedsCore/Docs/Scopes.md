# Editor Data Scope

Scopes let an editor subsystem, widget, or tool publish and consume contextual data without
holding references to its peers. It is the editor's answer to React context: a producer
announces data at its level in a hierarchy, and any consumer below reads it, or reads the
nearest ancestor that provides it, without knowing where it came from.

## How it resolves

Scope rows are ordinary TEDS rows in a dedicated table, connected by a named hierarchy.
Any USTRUCT can be stored on one.

When a consumer asks for a column type, the system walks up the parent chain until it finds
a row carrying that column. Nearest ancestor wins, the same inheritance as CSS custom
properties. A value published on an ancestor is visible to every descendant until an inner
scope shadows it with its own value.

There is no registration step. The column type is its own key, and any scope row can hold
any column type.

## The ambient cursor

A thread-local handle holds the current scope, so code that has no row handle still
participates. Producers push their row onto that cursor with `FPushScopeGuard` before
calling into child construction or tick code. The guard restores the previous value when it
is destroyed, so nesting works and scopes do not leak.

`FPushScopeGuard` is non-copyable and non-movable. That is deliberate: it enforces stack
discipline, because the cursor is only coherent if every entry is paired with an exit on the
same thread. Cross-thread scope inheritance is not supported.

## Publishing and reading

```cpp
// Producer, whenever context changes.
Storage->SetScopeData<FActiveToolScope>(MyRow, Data);

// Consumer, ambient form: resolves from the thread-local cursor.
const FActiveToolScope* Data = Scope::GetScopeData<FActiveToolScope>(Storage);

// Consumer, explicit form: resolves from a known row.
const FActiveToolScope* Data = Storage->GetScopeData<FActiveToolScope>(KnownRow);
```

`GetScopeData` returns `const T*`. A consumer cannot mutate scope data through the pointer
it reads; writing requires owning the row handle and calling `SetScopeData`.

## Two things that bite

### Scope does not survive a deferred callback

Because the cursor is thread-local and the guard is tied to a call-stack frame, scope is
active only for the duration of that synchronous stack. Anything invoked later runs with no
scope set, and `GetScopeData` returns null **without warning or assertion**. It surfaces as
missing context, wrong results, or a silent no-op rather than an error.

This affects Slate input handlers (`OnMouseButtonDown`, `OnKeyDown`, and friends) on any
widget inside a scoped panel, Slate `Tick` and `OnPaint` overrides, `FTSTicker` delegates,
and task graph or parallel-for jobs.

The fix is to capture and restore. A `RowHandle` is a plain 64-bit value, so copying it into
the capture list is safe:

```cpp
FRowHandle CapturedScope = GetCurrentScope();

MySlateWidget->OnMouseButtonDown = FPointerEventHandler::CreateLambda(
    [CapturedScope, &Storage](const FGeometry&, const FPointerEvent&) {
        FPushScopeGuard ScopeGuard(CapturedScope); // restore scope for this call
        const auto* Data = Scope::GetScopeData<FEditingVerseScope>(Storage);
        // ...
        return FReply::Handled();
    });
```

### Producers must remove their own rows

There is no automatic cleanup, at panel close or at module shutdown. A producer that adds a
scope row owns the handle and must remove it in its destructor. Failing to do so leaves an
orphaned row behind.

Rows created at construction time are parented to whatever scope is current at that moment,
which is how a leaf widget inherits its containing panel's topology without any explicit
coupling.

## Change detection

Each scope row has a monotonically increasing version counter, bumped on any write to the
row. Consumers poll it to detect changes; there is no push notification.

The counter is per row, not per column, so it fires when *any* column on the row changes,
not only the one you care about. On rows holding many column types this is noisy, and there
is no per-column alternative today.

## Adding a contextual interface

1. Declare a USTRUCT column for the payload.
2. Call `SetScopeData<T>()` from the producer whenever the context changes.
3. Consumers call `GetScopeData<T>()`, ambient or explicit. The walk happens on demand.

## Debugging

The TEDS Debugger has a Scope Hierarchy tab. The left pane renders the live scope tree; the
right pane shows, for the selected row, both the list of visible columns - own and
inherited, flagged so you can tell which is which - and the callstack captured when the row
was added. Every scope row records up to 64 frames at creation, so an unexpected row is
traceable to its call site without attaching a debugger.

A missing or wrongly parented row for the scope that should be active during a callback
confirms the callback is not pushing scope before reading.

## See also

- `Relations.md` - the hierarchy that scope parenting is built on.
- `GettingStarted.md` - scope rows obey all the ordinary row lifecycle rules.
