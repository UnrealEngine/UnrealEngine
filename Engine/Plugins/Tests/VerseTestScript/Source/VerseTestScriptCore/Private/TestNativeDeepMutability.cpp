// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestNativeDeepMutability.h"
#include "VerseStm.h"

#include "VerseTestScriptCmd.mutable_array_struct.gen.ipp"
#include "VerseTestScriptCmd.mutable_struct.gen.ipp"
#include "VerseTestScriptCmd.mutable_wrapper_struct.gen.ipp"
#include "VerseTestScriptCmd.native_deeply_mutable.gen.ipp"
#include "VerseTestScriptCmd.native_persistable_fields.gen.ipp"
#include "VerseTestScriptCmd.mutable_map_struct.gen.ipp"
#include "VerseTestScriptCmd.native_map_override.gen.ipp"

void verse::native_deeply_mutable::MakeStructWithUnreflectedValue(int64 Value, mutable_struct& Result)
{
    Result.X = Value;
    Result.UnreflectedValues = {Value};
}

int64 verse::native_deeply_mutable::GetUnreflectedValue(const mutable_struct& Value)
{
    return Value.UnreflectedValues.Num() == 1 ? Value.UnreflectedValues[0] : -1;
}

// An array removal keeps the container's storage, so a reference held into the array sees the same block with the
// element gone.

void verse::native_deeply_mutable::RemoveArrayElement(int64 Index)
{
    if (Verse::Stm::StmActive())
    {
        Verse::Stm::OnRollback([this, Old = Array.Get()]() mutable { Array.Set(MoveTemp(Old), this); });
    }
    Array.Mutate(
        this, [Index](TArray<int64>& Values) { Values.RemoveAt(IntCastChecked<int32>(Index), EAllowShrinking::No); });
}

// A string is copy-on-write: writing it clones a payload another string shares, so the removal keeps the storage only
// when the string owns its payload alone. A reference held into the string is invalid either way.
void verse::native_deeply_mutable::RemoveStringChar(int64 Index)
{
    if (Verse::Stm::StmActive())
    {
        Verse::Stm::OnRollback([this, Old = String.Get()]() mutable { String.Set(MoveTemp(Old), this); });
    }
    String.Mutate(this, [Index](verse::string& Value) {
        FUtf8String Shortened(FUtf8StringView(GetData(std::as_const(Value)), GetNum(Value)));
        Shortened.RemoveAt(IntCastChecked<int32>(Index), EAllowShrinking::No);
        Value = verse::string(MoveTemp(Shortened));
    });
}

// Verse maps iterate in insertion order, which TMap::Remove breaks (a hole the next insertion fills, or the last pair
// moved into it), so native code removes a key by rebuilding the map. A reference held into the map sees new storage.
template <typename KeyType, typename ValueType>
static void RemoveKeyPreservingOrder(TMap<KeyType, ValueType>& Map, const KeyType& Key)
{
    TMap<KeyType, ValueType> Rebuilt;
    Rebuilt.Reserve(Map.Num());
    for (TPair<KeyType, ValueType>& Pair : Map)
    {
        if (Pair.Key != Key)
        {
            Rebuilt.Add(Pair.Key, MoveTemp(Pair.Value));
        }
    }
    Swap(Map, Rebuilt);
}

void verse::native_deeply_mutable::RemoveMapKey(int64 Key)
{
    if (Verse::Stm::StmActive())
    {
        Verse::Stm::OnRollback([this, Old = Map.Get()]() mutable { Map.Set(MoveTemp(Old), this); });
    }
    Map.Mutate(this, [Key](TMap<int64, int64>& Values) { RemoveKeyPreservingOrder(Values, Key); });
}

void verse::native_deeply_mutable::RemoveArrayArrayElement(int64 Index)
{
    if (Verse::Stm::StmActive())
    {
        Verse::Stm::OnRollback([this, Old = ArrayArray.Get()]() mutable { ArrayArray.Set(MoveTemp(Old), this); });
    }
    ArrayArray.Mutate(this, [Index](TArray<TArray<int64>>& Values) {
        Values.RemoveAt(IntCastChecked<int32>(Index), EAllowShrinking::No);
    });
}

void verse::native_deeply_mutable::RemoveMapArrayKey(int64 Key)
{
    if (Verse::Stm::StmActive())
    {
        Verse::Stm::OnRollback([this, Old = MapArray.Get()]() mutable { MapArray.Set(MoveTemp(Old), this); });
    }
    MapArray.Mutate(this, [Key](TMap<int64, TArray<int64>>& Values) { RemoveKeyPreservingOrder(Values, Key); });
}

void verse::native_deeply_mutable::ReserveArray(int64 Capacity)
{
    Array.Mutate(this, [Capacity](TArray<int64>& Values) { Values.Reserve(IntCastChecked<int32>(Capacity)); });
}

void verse::native_deeply_mutable::AppendArrayElement(int64 Value, bool Reallocate)
{
    Array.Mutate(this, [Value, Reallocate](TArray<int64>& Values) {
        const int64* OldStorage = Values.GetData();
        if (Reallocate)
        {
            // Allocate while the old storage is still live: Reserve alone may grow it in place.
            TArray<int64> NewValues;
            NewValues.Reserve(Values.Num() + 1);
            NewValues.Append(Values);
            Swap(Values, NewValues);
            check(Values.GetData() != OldStorage);
        }
        check(Values.Num() < Values.Max()); // The test must reserve before taking the reference.
        Values.Add(Value);
        check(Reallocate || Values.GetData() == OldStorage);
    });
}
