// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityStats.h"

#if (CSV_PROFILER_STATS && !UE_BUILD_SHIPPING)

#include "Component.h"
#include "Entity.h"
#include "Engine/World.h"
#include "VerseVM/VVMVerseClass.h"

#include "ProfilingDebugging/CsvProfiler.h"

CSV_DEFINE_CATEGORY_MODULE(ENTITY_API, SceneGraphCount, true);
CSV_DEFINE_CATEGORY_MODULE(ENTITY_API, SceneGraphComponent, true);

namespace UE::Entity::CSVStats
{

namespace Private
{

//------------------------------------------------------------------------
// Private Variables
//------------------------------------------------------------------------

/** Mutex to make the stats thread-safe */
static FCriticalSection CSVEntityStatsLock;

/** Count the total entities in existance */
static TSAN_ATOMIC(int32) CSVTotalEntityCount = 0;

/** Count the total number of components in existance */
static TSAN_ATOMIC(int32) CSVTotalComponentCount = 0;

/** Count the component by their native classes */
static TMap<FName, int32> CSVComponentClassMap;

/** Delegate handle that handles writing CSV data every tick */
static FDelegateHandle HandleWorldTickEnd;

static bool bRecordComponentClasses = false;
static FAutoConsoleVariableRef CVarRecordComponentClasses(
	TEXT("Entity.Stats.RecordComponentClasses"),
	bRecordComponentClasses,
	TEXT("When true we store and count the component classes of every component created"),
	ECVF_Default);


//------------------------------------------------------------------------
// Private functions
//------------------------------------------------------------------------

static UClass* FindFirstNativeVerseClass(UClass* InClass)
{
	for (UClass* Current = InClass; Current; Current = Current->GetSuperClass())
	{
		if (UVerseClass* VerseClass = Cast<UVerseClass>(Current))
		{
			if (VerseClass->IsNativeBound())
			{
				return VerseClass;
			}
		}
	}
	return nullptr;
}

static void OnWorldTickEnd(UWorld* InWorld, ELevelTick InTickType, float InDeltaSeconds)
{
	// Entity stats
	{
		static FName TotalEntityCount("TotalEntityCount");
		FCsvProfiler::Get()->RecordCustomStat(TotalEntityCount, CSV_CATEGORY_INDEX(SceneGraphCount), CSVTotalEntityCount, ECsvCustomStatOp::Set);
	}

	// Component stats
	{
		static FName TotalComponentCount("TotalComponentCount");
		FCsvProfiler::Get()->RecordCustomStat(TotalComponentCount, CSV_CATEGORY_INDEX(SceneGraphCount), CSVTotalComponentCount, ECsvCustomStatOp::Set);

		if (bRecordComponentClasses)
		{
			FScopeLock Lock(&CSVEntityStatsLock);
			for (auto It = CSVComponentClassMap.CreateConstIterator(); It; ++It)
			{
				FCsvProfiler::Get()->RecordCustomStat(It->Key, CSV_CATEGORY_INDEX(SceneGraphComponent), It->Value, ECsvCustomStatOp::Set);
			}
		}
	}
}

} // end namespace Private

//------------------------------------------------------------------------
// Public-internal functions
//------------------------------------------------------------------------

void RegisterCSVWriter()
{
	using namespace UE::Entity::CSVStats::Private;
	HandleWorldTickEnd = FWorldDelegates::OnWorldTickEnd.AddStatic(OnWorldTickEnd);
}

void UnregisterCSVWriter()
{
	using namespace UE::Entity::CSVStats::Private;
	FWorldDelegates::OnWorldTickEnd.Remove(HandleWorldTickEnd);
	HandleWorldTickEnd.Reset();
}

void OnEntityCreated(verse::entity* Entity)
{
	using namespace UE::Entity::CSVStats::Private;
	if (!Entity->HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject))
	{
		FScopeLock Lock(&CSVEntityStatsLock);
		++CSVTotalEntityCount;
	}
}
void OnEntityDestroyed(verse::entity* Entity)
{
	using namespace UE::Entity::CSVStats::Private;
	if (!Entity->HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject))
	{
		FScopeLock Lock(&CSVEntityStatsLock);
		--CSVTotalEntityCount;
	}
}

void OnComponentCreated(verse::component* Component)
{
	using namespace UE::Entity::CSVStats::Private;
	if (!Component->HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject))
	{
		FScopeLock Lock(&CSVEntityStatsLock);

		++CSVTotalComponentCount;

		if (bRecordComponentClasses)
		{
			const UClass* NativeClass = FindFirstNativeVerseClass(Component->GetClass());
			const FName NativeClassName = NativeClass ? NativeClass->GetFName() : NAME_None;
			int32& CurrentCount = CSVComponentClassMap.FindOrAdd(NativeClassName);
			++CurrentCount;
		}
	}
}

void OnComponentDestroyed(verse::component* Component)
{
	using namespace UE::Entity::CSVStats::Private;
	if (!Component->HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject))
	{
		FScopeLock Lock(&CSVEntityStatsLock);

		--CSVTotalComponentCount;

		if (bRecordComponentClasses)
		{
			const UClass* NativeClass = FindFirstNativeVerseClass(Component->GetClass());
			const FName NativeClassName = NativeClass ? NativeClass->GetFName() : NAME_None;
			int32* CurrentCount = CSVComponentClassMap.Find(NativeClassName);
			if (CurrentCount)
			{
				--(*CurrentCount);
			}
		}
	}
}


} // end namespace UE::Entity::CSVStats

#endif //#if (CSV_PROFILER_STATS && !UE_BUILD_SHIPPING)
