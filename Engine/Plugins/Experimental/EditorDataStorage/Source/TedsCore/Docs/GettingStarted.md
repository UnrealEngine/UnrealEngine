# Getting Started with TEDS

TEDS is column-oriented storage for editor data, built on the Mass Entity system. It is not
a database, but it borrows the structure of one: data lives in rows made of typed columns,
and you retrieve it by declaring which column types a row must carry.

Read `CodingGuide.md` before writing much code. It covers the rules that are easy to break
without noticing.

## The four units

- **Row** - a single record, identified by a `RowHandle`.
- **Column** - a typed payload. A `UScriptStruct` deriving from `FEditorDataStorageColumn`
  carries data; one deriving from `FEditorDataStorageTag` is a zero-size marker.
  A row can hold any combination.
- **Table** - a registered schema: the fixed set of columns every row in it starts with,
  identified by a `TableHandle`. Columns can still be added to or removed from a row
  afterwards.
- **Query** - a filter selecting rows whose column composition matches a declared
  condition. Queries compile once, re-run efficiently, and can be bound to a callback that
  runs on tick or in response to events.

Everything goes through `UE::Editor::DataStorage::ICoreProvider`.

## 1. Define columns

```cpp
#include "Elements/Framework/TypedElementData.h"

// Tag column: marks a row. Zero size, no data.
USTRUCT(meta = (DisplayName = "My Plugin Item"))
struct FMyPluginItemTag final : public FEditorDataStorageTag
{
    GENERATED_BODY()
};

// Data column. Sortable and Searchable metadata get you sorting and text
// filtering in TEDS-driven UI with no extra code.
USTRUCT(meta = (DisplayName = "My Plugin Label"))
struct FMyPluginLabelColumn final : public FEditorDataStorageColumn
{
    GENERATED_BODY()

    UPROPERTY(meta = (Searchable, Sortable))
    FString Label;
};
```

Keep column structs small and focused on one concern. Columns are meant to be mixed across
tables, so engine columns such as `FTypedElementLabelColumn` compose with your own.

Derive from the TEDS bases, never from a Mass fragment or tag directly.

## 2. Register tables and queries from a factory

Subclass `UEditorDataStorageFactory` and override the registration passes you need. TEDS
discovers factory subclasses through reflection, so there is no module wiring to add.

```cpp
void UMyPluginTedsFactory::RegisterTables(ICoreProvider& DataStorage)
{
    ItemTableHandle = DataStorage.RegisterTable<
        FMyPluginItemTag,
        FMyPluginLabelColumn>("MyPlugin_ItemTable");
}
```

`RegisterTable` is not idempotent. Call `FindTable` first if the same name may already be
registered.

Registration runs in three groups, each a global barrier. `PreRegister` runs on every
factory before any of them.

1. `RegisterTables`, `RegisterTickGroups`, `RegisterHierarchies`, and the compatibility and
   UI registrations.
2. `RegisterQueries` and `RegisterWidgetConstructors`, which can rely on anything registered
   in group one.
3. `PostRegister`.

Within a group, each factory runs all of its hooks before the next factory starts, so
factory B's `RegisterTables` runs after factory A's `RegisterWidgetPurposes`. Only the group
boundaries order hooks across factories.

Override `GetOrder()` and return below the default of 127 to sequence your factory ahead of
others that consume its tables. `PreShutdown` runs in reverse `GetOrder()` at teardown.

The full hook set, including the compatibility registration filters and dealiaser, the
property searchers and sorters, and the `RegisterTables` overload that also takes an
`ICompatibilityProvider&`, is on `UEditorDataStorageFactory`.

## 3. Get the provider

```cpp
ICoreProvider* DataStorage =
    GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
if (!DataStorage)
{
    return; // TEDS unavailable: TEDS.Enable off, or not an editor process
}
```

The lookup can fail, so always null-check. `TEDS.Enable` is a read-only CVar that disables
the storage outright.

## 4. Add rows and read columns

```cpp
const UMyPluginTedsFactory* Factory = DataStorage->FindFactory<UMyPluginTedsFactory>();
RowHandle NewRow = DataStorage->AddRow(Factory->GetItemTableHandle());

if (FMyPluginLabelColumn* Label = DataStorage->GetColumn<FMyPluginLabelColumn>(NewRow))
{
    Label->Label = TEXT("My first TEDS item");
}

DataStorage->RemoveRow(NewRow);
```

This is outside a query callback, so random access is legal here. Inside a callback it is
not - see `CodingGuide.md`.

## 5. Run a query

```cpp
QueryHandle MyQuery = DataStorage->RegisterQuery(
    Select()
        .ReadOnly<FMyPluginLabelColumn>()
    .Where(TColumn<FMyPluginItemTag>())
    .Compile());

DataStorage->RunQuery(MyQuery, CreateDirectQueryCallbackBinding(
    [](RowHandle Row, const FMyPluginLabelColumn& Label)
    {
        UE_LOG(LogTemp, Log, TEXT("Row: %s"), *Label.Label);
    }));

DataStorage->UnregisterQuery(MyQuery);
```

Conditions use `TColumn<T>()` combined with `&&` for all-required and `||` for
at-least-one, from `DataStorage/Queries/Conditions.h`.

See `Queries.md` for processors, observers, and subqueries.

## Debugging

Open `Tools > TEDS Debugger` to browse registered tables and their column schemas, run
ad-hoc queries against live rows, and see which processors are registered and how often
they fire. Settings live under `Editor > Advanced > The Editor Data Storage`.

## See also

- `CodingGuide.md` - conventions and API contracts.
- `Queries.md` - processors, observers, and subqueries.
- `Compatibility.md` - working with existing UObjects and Actors.
