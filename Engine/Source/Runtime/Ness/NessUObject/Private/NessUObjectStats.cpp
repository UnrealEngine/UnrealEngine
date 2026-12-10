// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessUObjectStatsInternal.h"
#include "NessIndexUE.h"
#include "NessLog.h"
#include "NessUObjectSave.h"
#include "Algo/Sort.h"
#include "Logging/StructuredLog.h"
#include "UObject/Class.h"
#include "UObject/Object.h"

namespace Ness::UE
{

////////////////////////////////////////////////////////////////////////////////
// {,,UnrealEditor-NessUObject.dll}Ness::UE::GUObjectLoadStats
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

void FUObjectPacketReport::AddIncomplete(const TSet<FBindId>& UnsupportedStructs, const UObject* Object)
{
	++NumIncompleteObjects;

	for (FBindId Struct : UnsupportedStructs)
	{
		int32& Count = UnsupportedStructObjectCounts.FindOrAdd(Struct);
		if (Count == 0)
		{
			UnsupportedStructExampleOwners.Add(Struct, Object->GetPathName());
		}
		++Count;
	}
}

void FUObjectPacketReport::AddSaved(const FExportClass& Export, const FSerializeMethod& Method, EObjectPayloadType PayloadType)
{
	FClassCounts* Counts = ClassCounts.Find(Export.Id);
	if (!Counts)
	{
		Counts = &ClassCounts.Add(Export.Id);
		Counts->Method = Method.Method;
		if (Method.Class && Method.Class != Export.Class)
		{
			Counts->MethodSuper = Method.Class->GetFName();
		}
	}
	if (Export.Object->HasAnyFlags(RF_ClassDefaultObject))
	{
		++Counts->NumDefaultObjects;
	}
	else if (PayloadType == EObjectPayloadType::Full)
	{
		++Counts->NumFull;
	}
	else
	{
		++Counts->NumProperties;
	}
}

// Per effective class, most exports first, the biggest classes on the console and the rest in the log file
static void PrintClassifiedExports(const TCHAR* Header, const TMap<FBindId, FUObjectPacketReport::FClassCounts>& ClassCounts, bool bFull)
{
	struct FRow
	{
		FBindId										Class;
		const FUObjectPacketReport::FClassCounts*	Counts;
		int32										Num;
	};

	constexpr int32 NumMethods = static_cast<int32>(ESerializeMethod::Serialize) + 1;
	constexpr int32 NumConsoleRows = 15;

	TArray<FRow> Rows;
	int32 Total = 0;
	int32 NumDefaultObjects = 0;
	int32 MethodTotals[NumMethods] = {};
	int32 MethodClasses[NumMethods] = {};
	for (const TPair<FBindId, FUObjectPacketReport::FClassCounts>& Pair : ClassCounts)
	{
		const FUObjectPacketReport::FClassCounts& Counts = Pair.Value;
		const int32 NumByMethod = bFull ? Counts.NumFull : Counts.NumProperties;
		const int32 NumDefaults = bFull ? 0 : Counts.NumDefaultObjects;
		const int32 Num = NumByMethod + NumDefaults;
		if (Num == 0)
		{
			continue;
		}
		Rows.Add({ Pair.Key, &Counts, Num });
		Total += Num;
		NumDefaultObjects += NumDefaults;
		MethodTotals[static_cast<int32>(Counts.Method)] += NumByMethod;
		MethodClasses[static_cast<int32>(Counts.Method)] += NumByMethod ? 1 : 0;
	}
	if (Total == 0)
	{
		return;
	}
	Algo::Sort(Rows, [](const FRow& A, const FRow& B) { return A.Num > B.Num; });

	UE_LOGFMT(LogNessUObject, Display, "");
	UE_LOGFMT(LogNessUObject, Display, "----------------------------------------");
	UE_LOGF(LogNessUObject, Display, "%ls: %d exports in %d classes", Header, Total, Rows.Num());
	UE_LOGFMT(LogNessUObject, Display, "----------------------------------------");
	for (int32 MethodIdx = 0; MethodIdx < NumMethods; ++MethodIdx)
	{
		UE_CLOGF(MethodTotals[MethodIdx], LogNessUObject, Display, "  %8d %-12ls (%d classes)",
			MethodTotals[MethodIdx], LexToString(static_cast<ESerializeMethod>(MethodIdx)), MethodClasses[MethodIdx]);
	}
	UE_CLOGF(NumDefaultObjects, LogNessUObject, Display, "  %8d default objects", NumDefaultObjects);
	UE_LOGFMT(LogNessUObject, Display, "----------------------------------------");

	for (int32 Idx = 0; Idx < Rows.Num(); ++Idx)
	{
		const FRow& Row = Rows[Idx];
		const FString MethodSuper = Row.Counts->MethodSuper.IsNone() ? FString() : FString::Printf(TEXT(" (%s)"), *Row.Counts->MethodSuper.ToString());
		const FString Line = FString::Printf(TEXT("  %8d %-60s %s%s"), Row.Num, *GIds.Debug.Print(Row.Class), LexToString(Row.Counts->Method), *MethodSuper);
		if (Idx < NumConsoleRows)
		{
			UE_LOGF(LogNessUObject, Display, "%ls", *Line);
		}
		else
		{
			UE_LOGF(LogNessUObject, Log, "%ls", *Line);
		}
	}
	UE_CLOGF(Rows.Num() > NumConsoleRows, LogNessUObject, Display, "  ... %d more classes in the log file", Rows.Num() - NumConsoleRows);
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
				GIds.Debug.Print(Class), PropertyLessClassObjectCounts[Class]);
		}
		UE_LOGFMT(LogNessUObject, Display, "Save skipped {NumUnbound} object(s) ({NumClasses} unbound property-less classes)",
			NumPropertyLessObjects, PropertyLessClassObjectCounts.Num());
	}

	if (UnsupportedStructObjectCounts.Num())
	{
		// Report each distinct unsupported struct once, most-blocking first.
		TArray<FBindId> UnsupportedStructs;
		UnsupportedStructObjectCounts.GetKeys(UnsupportedStructs);
		Algo::Sort(UnsupportedStructs, [this](FBindId A, FBindId B)
		{
			return UnsupportedStructObjectCounts[A] > UnsupportedStructObjectCounts[B];
		});

		UE_LOGFMT(LogNessUObject, Display, "");
		UE_LOGFMT(LogNessUObject, Display, "----------------------------------------");
		UE_LOGFMT(LogNessUObject, Display, "Unsupported Ness struct bindings ({Num})", UnsupportedStructs.Num());
		UE_LOGFMT(LogNessUObject, Display, "----------------------------------------");
		for (FBindId Struct : UnsupportedStructs)
		{
			UE_LOGFMT(LogNessUObject, Display, "  {Struct} - {Count} incomplete object(s), e.g. {Example}",
				GIds.Debug.Print(Struct), UnsupportedStructObjectCounts[Struct], UnsupportedStructExampleOwners[Struct]);
		}
	}

	UE_LOGFMT(LogNessUObject, Display, "Saved {NumIncomplete} incomplete object(s) ({NumStructs} unsupported struct bindings)",
		NumIncompleteObjects, UnsupportedStructObjectCounts.Num());

	PrintClassifiedExports(TEXT("Exports saved as Full"), ClassCounts, /* bFull */ true);
	PrintClassifiedExports(TEXT("Exports saved as Properties"), ClassCounts, /* bFull */ false);
}

} // namespace Ness::UE
