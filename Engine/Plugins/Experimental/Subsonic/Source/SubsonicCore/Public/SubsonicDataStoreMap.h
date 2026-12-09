// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Algo/ForEach.h"
#include "Containers/Map.h"
#include "SubsonicExecutor.h"
#include "Templates/Function.h"


namespace UE::Subsonic::Core
{
	/**
	 * The map a data store keeps its named objects in: one name-to-ValueType map per
	 * FExecutorScopeKey, so a named object is visible only to sibling actions fired through the same
	 * executor. Two executors using the same name address two different objects.
	 *
	 * Remove(Key, Name) prunes the executor's map when its last entry goes, so an unregistered
	 * executor leaves no empty bucket. Empty(ReleaseFunc) runs a release function over every value
	 * before destruction.
	 */
	template <typename ValueType>
	class TDataStoreMap
	{
	private:
		using FDataMap = TMap<FName, ValueType>;
		using FNameDataPair = TPair<FName, ValueType>;
		using FKeyDataMapPair = TPair<FExecutorScopeKey, FDataMap>;

		TMap<FExecutorScopeKey, FDataMap> Entries;

	public:
		// Empties every executor's map
		void Empty()
		{
			Entries.Empty();
		}

		// Empties every executor's map, running the provided release function
		// on all data values prior to destruction.
		void Empty(TFunctionRef<void(FName, ValueType&)> ReleaseFunc)
		{
			auto IterPairs = [this, &ReleaseFunc](FKeyDataMapPair& Pair)
			{
				ForEach(Pair.Key, ReleaseFunc);
			};
			Algo::ForEach(Entries, IterPairs);
			Empty();
		}

		// Finds data associated with a given executor and name
		ValueType* Find(const FExecutorScopeKey& Key, FName Name)
		{
			if (FDataMap* Map = Entries.Find(Key))
			{
				return Map->Find(Name);
			}

			return nullptr;
		}

		// Finds data associated with a given executor and name
		const ValueType* Find(const FExecutorScopeKey& Key, FName Name) const
		{
			if (const FDataMap* Map = Entries.Find(Key))
			{
				return Map->Find(Name);
			}

			return nullptr;
		}


		// Finds or adds data associated with a given executor & name.
		ValueType& FindOrAdd(const FExecutorScopeKey& Key, FName Name)
		{
			FDataMap& Map = Entries.FindOrAdd(Key);
			return Map.FindOrAdd(Name);
		}

		// Iterate on all data values associated with the given key with all names.
		void ForEach(const FExecutorScopeKey& InKey, TFunctionRef<void(FName, ValueType&)> InFunc)
		{
			if (FDataMap* Map = Entries.Find(InKey))
			{
				auto FuncOnValues = [&InFunc](FNameDataPair& Pair) { InFunc(Pair.Key, Pair.Value); };
				Algo::ForEach(*Map, FuncOnValues);
			}
		}

		// Iterate on all data values associated with the given key with all names.
		void ForEach(const FExecutorScopeKey& InKey, TFunctionRef<void(FName, ValueType&)> InFunc) const
		{
			if (const FDataMap* Map = Entries.Find(InKey))
			{
				auto FuncOnValues = [&InFunc](const FNameDataPair& Pair) { InFunc(Pair.Key, Pair.Value); };
				Algo::ForEach(*Map, FuncOnValues);
			}
		}

		// Iterate on all executor-scoped data maps with their associated keys.
		void ForEach(TFunctionRef<void(const FExecutorScopeKey&, const FName&, ValueType&)> InFunc)
		{
			auto FuncOnPairs = [&InFunc](FKeyDataMapPair& MapPair)
			{
				Algo::ForEach(MapPair.Value, [&](TPair<FName, ValueType>& DataPair)
				{
					InFunc(MapPair.Key, DataPair.Key, DataPair.Value);
				});
			};
			Algo::ForEach(Entries, FuncOnPairs);
		}

		// Iterate on all executor-scoped data with their associated keys.
		void ForEach(TFunctionRef<void(const FExecutorScopeKey&, const FName&, const ValueType&)> InFunc) const
		{
			auto FuncOnPairs = [&InFunc](const FKeyDataMapPair& MapPair)
			{
				Algo::ForEach(MapPair.Value, [&](const TPair<FName, ValueType>& DataPair)
				{
					InFunc(MapPair.Key, DataPair.Key, DataPair.Value);
				});
			};
			Algo::ForEach(Entries, FuncOnPairs);
		}

		// Removes data associated with the given executor and name.
		int32 Remove(const FExecutorScopeKey& Key, FName Name)
		{
			int32 NumRemoved = 0;
			if (FDataMap* Data = Entries.Find(Key))
			{
				NumRemoved = Data->Remove(Name);
				if (Data->IsEmpty())
				{
					Entries.Remove(Key);
				}
			}

			return NumRemoved;
		}

		// Removes all named data associated with the given executor.
		int32 Remove(const FExecutorScopeKey& Key)
		{
			return Entries.Remove(Key);
		}
	};
} // namespace UE::Subsonic::Core
