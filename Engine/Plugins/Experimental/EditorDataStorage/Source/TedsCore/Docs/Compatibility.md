# Compatibility: UObjects and Actors

TEDS stores data in rows, but much of the editor still works in UObjects: actors, assets,
components, levels. The compatibility layer maps those objects onto rows so they can be
queried, filtered, and displayed through TEDS-driven UI like any other TEDS data.

Most of what goes wrong here is lifetime. Read the two lifetime sections below even if you
skip the rest.

## Registering an object

```cpp
ICompatibilityProvider* Compat =
    GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);

RowHandle Row = Compat->AddCompatibleObject(MyObject);
```

`RemoveCompatibleObject(MyObject)` is the matching removal. `FindRowWithCompatibleObject()`
tells you whether an object is already registered.

Actors need none of this. They are registered automatically when added to a level and
removed when destroyed.

## Registration is deferred

`AddCompatibleObject` reserves a row and records the object-to-handle mapping, then queues
the real work - table assignment and column setup - for the next compatibility tick. So a
fresh handle has two distinct states:

```cpp
RowHandle Row = Compat->AddCompatibleObject(MyObject);

DataStorage->IsRowAvailable(Row); // true  - the row is reserved
DataStorage->IsRowAssigned(Row);  // false - not yet in a table
```

Columns are not accessible until `IsRowAssigned()` returns true.

`FObjectCompatibilityImmediateScope` bypasses the deferral: while it is active,
`AddCompatibleObject` completes synchronously. It defeats the batching and distribution the
layer normally does, so use it only for a handful of objects in direct response to a user
action - placing an object in the world, for instance. It is wrong for bulk registration.

## Rows disappear on their own

Three things remove a row without the consumer doing anything:

- **Garbage collection.** A post-GC callback compares each registered object's stored GC
  serial number against the current state and removes rows for anything collected or
  unreachable.
- **Actor destruction.** Handled automatically.
- **Loss of a level.** An actor's row is removed whenever `Actor->GetLevel()` returns null,
  which is not the same as being destroyed. A streamed level unloading or a World Partition
  sector paging out will do it while the actor object is still in memory.

Guard cached handles with `IsRowAvailable()` before use. Where you know an object is
finished with, remove it explicitly rather than waiting for GC. Some UObject types manage
this themselves.

## Columns added automatically

Every registered UObject gets:

| Column | Contents |
| --- | --- |
| `FTypedElementUObjectColumn` | The `TObjectPtr<UObject>` |
| `FTypedElementUObjectIdColumn` | Unique ID and GC serial number, used to detect stale handles |
| `FTypedElementClassTypeInfoColumn` | The object's `UClass`, for type-aware queries and display |
| `FTypedElementSyncFromWorldTag` | Added on registration and whenever external state changes; triggers sync processors to pull world state into columns |

Two more tags drive the update cycle:

- `FTypedElementSyncFromWorldInteractiveTag` is added during `OnPrePropertyChanged` and
  removed when the edit completes, so processors can treat an in-progress user edit
  differently from a settled one.
- `FTypedElementSyncBackToWorldTag` is added when a column change needs pushing back to the
  underlying object.

Actors additionally get their display label and a cached label hash, mobility read from the
root component, and their owning level. Visibility and mobility are bidirectional: changing
the column changes the actor, and vice versa. Detachment, World Partition pinning, data
layers, content bundles, and sub-packages are tracked too.

## Giving a type extra columns

By default every registered UObject lands in the standard UObject table. To add columns for
your own type, register a table that extends it and associate it with your `UClass`. Do this
in the `RegisterTables` overload taking both providers:

```cpp
void UMyPluginFactory::RegisterTables(
    ICoreProvider& DataStorage,
    ICompatibilityProvider& DataStorageCompatibility)
{
    TableHandle UObjectTable = DataStorage.FindTable(
        FName("Editor_StandardUObjectTable"));

    TableHandle MyPluginTable = DataStorage.RegisterTable<
        FMyPluginLabelColumn,
        FMyPluginPriorityColumn>(
            FName("MyPlugin_ObjectTable"),
            FTableRegistrationOptions{ .SourceTable = UObjectTable });

    DataStorageCompatibility.RegisterTypeTableAssociation(
        UMyPluginObject::StaticClass(), MyPluginTable);

    Super::RegisterTables(DataStorage, DataStorageCompatibility);
}
```

Using the UObject table as `SourceTable` inherits all the standard columns. Routing uses
class-hierarchy matching: the closest registered type wins, and anything unregistered falls
back to the standard table.

## Filtering registration

Override `RegisterRegistrationFilters()` on your factory and supply a predicate. Return
false to reject an object.

```cpp
DataStorageCompatibility.RegisterRegistrationFilter(
    [](const ICompatibilityProvider& Compat, const UObject* Object) -> bool
    {
        const UMyPluginObject* PluginObject = Cast<UMyPluginObject>(Object);
        if (PluginObject == nullptr)
        {
            return true; // not our type, allow through
        }
        return PluginObject->IsFullyInitialized();
    });
```

Filters run for every `AddCompatibleObject` call, including the ones the layer makes
internally for actors. A rejected object produces no row and no handle. Always let
non-matching types through.

## Non-UObject structs

A plain C++ struct can be registered explicitly:

```cpp
RowHandle Row = Compat->AddCompatibleObjectExplicit(
    &MyStruct, FMyExternalStruct::StaticStruct());

Compat->RemoveCompatibleObjectExplicit(&MyStruct);
```

These rows get `FTypedElementExternalObjectColumn` (the raw pointer) and
`FTypedElementScriptStructTypeInfoColumn` instead of the UObject columns. There is no GC
integration, because TEDS has no way to know when the memory stops being valid. Removal is
entirely your responsibility, before the struct is destroyed or leaves scope.

## See also

- `Queries.md` - the sync tags above are usually consumed by processors and observers.
- `CodingGuide.md` - reading columns from the right place inside a callback.
