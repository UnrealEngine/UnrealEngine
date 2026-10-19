// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessUObjectStatsInternal.h"
#include "NessIndexUE.h"
#include "NessUObjectBindingsInternal.h"
#include "Algo/Sort.h"
#include "Logging/StructuredLog.h"
#include "UObject/Object.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////
// {,,UnrealEditor-NessUObject.dll}UE::Ness::GUObjectLoadStats
static FUObjectLoadStats GUObjectLoadStats;

FUObjectLoadStats& GetUObjectLoadStats()
{
	return GUObjectLoadStats;
}

////////////////////////////////////////////////////////////////////////////////
void FUObjectPacketReport::AddPropertyLessSkip(FBindId Class)
{
	++PropertyLessClassObjectCounts.FindOrAdd(Class);
	++NumPropertyLessObjects;
}

void FUObjectPacketReport::AddUnsupportedStructSkip(const TSet<FBindId>& UnsupportedStructs, const UObject* Object)
{
	++NumSkippedObjects;

	for (FBindId Struct : UnsupportedStructs)
	{
		int32& Count = StructObjectCounts.FindOrAdd(Struct);
		if (Count == 0)
		{
			StructExampleOwners.Add(Struct, Object->GetPathName());
		}
		++Count;
	}
}

void FUObjectPacketReport::Print() const
{
	if (PropertyLessClassObjectCounts.Num())
	{
		// Report each distinct unbound property-less class once, most objects first.
		TArray<FBindId> PropertyLessClasses;
		PropertyLessClassObjectCounts.GetKeys(PropertyLessClasses);
		Algo::Sort(PropertyLessClasses, [this](FBindId A, FBindId B)
		{
			return PropertyLessClassObjectCounts[A] > PropertyLessClassObjectCounts[B];
		});

		UE_LOGFMT(LogNessUObject, Display, "");
		UE_LOGFMT(LogNessUObject, Display, "----------------------------------------");
		UE_LOGFMT(LogNessUObject, Display, "Unbound property-less classes ({Num})", PropertyLessClasses.Num());
		UE_LOGFMT(LogNessUObject, Display, "----------------------------------------");
		for (FBindId Class : PropertyLessClasses)
		{
			UE_LOGFMT(LogNessUObject, Display, "  {Class} - skipped {Count} object(s)",
				GUEIds.Debug.Print(Class), PropertyLessClassObjectCounts[Class]);
		}
		UE_LOGFMT(LogNessUObject, Display, "Save skipped {NumUnbound} object(s) ({NumClasses} unbound property-less classes)",
			NumPropertyLessObjects, PropertyLessClassObjectCounts.Num());
	}

	if (StructObjectCounts.Num())
	{
		// Report each distinct unsupported struct once, most-blocking first.
		TArray<FBindId> UnsupportedStructs;
		StructObjectCounts.GetKeys(UnsupportedStructs);
		Algo::Sort(UnsupportedStructs, [this](FBindId A, FBindId B)
		{
			return StructObjectCounts[A] > StructObjectCounts[B];
		});

		UE_LOGFMT(LogNessUObject, Display, "");
		UE_LOGFMT(LogNessUObject, Display, "----------------------------------------");
		UE_LOGFMT(LogNessUObject, Display, "Unsupported Ness struct bindings ({Num})", UnsupportedStructs.Num());
		UE_LOGFMT(LogNessUObject, Display, "----------------------------------------");
		for (FBindId Struct : UnsupportedStructs)
		{
			UE_LOGFMT(LogNessUObject, Display, "  {Struct} - skipped {Count} object(s), e.g. {Example}",
				GUEIds.Debug.Print(Struct), StructObjectCounts[Struct], StructExampleOwners[Struct]);
		}
	}

	UE_LOGFMT(LogNessUObject, Display, "Skipped {NumSkipped} object(s) ({NumStructs} unsupported struct bindings)",
		NumSkippedObjects, StructObjectCounts.Num());
}

} // namespace UE::Ness
