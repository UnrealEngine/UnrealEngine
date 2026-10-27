// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Algo/ForEach.h"
#include "Containers/Map.h"
#include "SubsonicExecutor.h"
#include "Templates/Function.h"


namespace UE::Subsonic::Core
{
	/**
	 * Executor-keyed data store: one name-to-DataType map per FExecutorScopeKey, so a named object
	 * is visible only to sibling actions fired through the same executor. Two executors using the
	 * same name address two different objects.
	 *
	 * Remove(Key, Name) prunes the executor's map when its last entry goes, so an unregistered
	 * executor leaves no empty bucket. Empty(ReleaseFunc) runs a release function over every value
	 * before destruction.
	 */
	template <typename DataType>
	class TSubscriberDataStore
	{
	private:
		using FDataMap = TMap<FName, DataType>;
		using FNameDataPair = TPair<FName, DataType>;
		using FKeyDataMapPair = TPair<FExecutorScopeKey, FDataMap>;

		TMap<FExecutorScopeKey, FDataMap> ExecutorDataStore;

	public:
		// Empties every executor's map
		void Empty()
		{
			ExecutorDataStore.Empty();
		}

		// Empties every executor's map, running the provided release function
		// on all data values prior to destruction.
		void Empty(TFunctionRef<void(FName, DataType&)> ReleaseFunc)
		{
			auto IterPairs = [this, &ReleaseFunc](FKeyDataMapPair& Pair)
			{
				ForEach(Pair.Key, ReleaseFunc);
			};
			Algo::ForEach(ExecutorDataStore, IterPairs);
			Empty();
		}

		// Finds data associated with a given executor and name
		DataType* Find(const FExecutorScopeKey& Key, FName Name)
		{
			if (FDataMap* Map = ExecutorDataStore.Find(Key))
			{
				return Map->Find(Name);
			}

			return nullptr;
		}

		// Finds data associated with a given executor and name
		const DataType* Find(const FExecutorScopeKey& Key, FName Name) const
		{
			if (const FDataMap* Map = ExecutorDataStore.Find(Key))
			{
				return Map->Find(Name);
			}

			return nullptr;
		}


		// Finds or adds data associated with a given executor & name.
		DataType& FindOrAdd(const FExecutorScopeKey& Key, FName Name)
		{
			FDataMap& Map = ExecutorDataStore.FindOrAdd(Key);
			return Map.FindOrAdd(Name);
		}

		// Iterate on all data values associated with the given key with all names.
		void ForEach(const FExecutorScopeKey& InKey, TFunctionRef<void(FName, DataType&)> InFunc)
		{
			if (FDataMap* Map = ExecutorDataStore.Find(InKey))
			{
				auto FuncOnValues = [&InFunc](FNameDataPair& Pair) { InFunc(Pair.Key, Pair.Value); };
				Algo::ForEach(*Map, FuncOnValues);
			}
		}

		// Iterate on all data values associated with the given key with all names.
		void ForEach(const FExecutorScopeKey& InKey, TFunctionRef<void(FName, DataType&)> InFunc) const
		{
			if (const FDataMap* Map = ExecutorDataStore.Find(InKey))
			{
				auto FuncOnValues = [&InFunc](const FNameDataPair& Pair) { InFunc(Pair.Key, Pair.Value); };
				Algo::ForEach(*Map, FuncOnValues);
			}
		}

		// Iterate on all executor-scoped data maps with their associated keys.
		void ForEach(TFunctionRef<void(const FExecutorScopeKey&, const FName&, DataType&)> InFunc)
		{
			auto FuncOnPairs = [&InFunc](FKeyDataMapPair& MapPair)
			{
				Algo::ForEach(MapPair.Value, [&](TPair<FName, DataType>& DataPair)
				{
					InFunc(MapPair.Key, DataPair.Key, DataPair.Value);
				});
			};
			Algo::ForEach(ExecutorDataStore, FuncOnPairs);
		}

		// Iterate on all executor-scoped data with their associated keys.
		void ForEach(TFunctionRef<void(const FExecutorScopeKey&, const FName&, const DataType&)> InFunc) const
		{
			auto FuncOnPairs = [&InFunc](const FKeyDataMapPair& MapPair)
			{
				Algo::ForEach(MapPair.Value, [&](const TPair<FName, DataType>& DataPair)
				{
					InFunc(MapPair.Key, DataPair.Key, DataPair.Value);
				});
			};
			Algo::ForEach(ExecutorDataStore, FuncOnPairs);
		}

		// Removes data associated with the given executor and name.
		int32 Remove(const FExecutorScopeKey& Key, FName Name)
		{
			int32 NumRemoved = 0;
			if (FDataMap* Data = ExecutorDataStore.Find(Key))
			{
				NumRemoved = Data->Remove(Name);
				if (Data->IsEmpty())
				{
					ExecutorDataStore.Remove(Key);
				}
			}

			return NumRemoved;
		}

		// Removes all named data associated with the given executor.
		int32 Remove(const FExecutorScopeKey& Key)
		{
			return ExecutorDataStore.Remove(Key);
		}
	};
} // namespace UE::Subsonic::Core
