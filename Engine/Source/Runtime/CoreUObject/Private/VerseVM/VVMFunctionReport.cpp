// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMFunctionReport.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Map.h"
#include "Containers/Utf8String.h"
#include "CoreGlobals.h"
#include "Templates/UniquePtr.h"
#include "VerseVM/VVMStructuredArchiveVisitor.h"

namespace Verse
{
namespace
{
// Locked because codegen may run on several threads.
UE::FMutex Mutex;
TMap<TPair<FName, FName>, TUniquePtr<FReportedFunction>> ReportedFunctions;
} // namespace

FReportedFunction& FReportedFunctions::FindOrAdd(FName Name, FName Qualifier)
{
	UE::TUniqueLock Lock(Mutex);
	TUniquePtr<FReportedFunction>& Function = ReportedFunctions.FindOrAdd({Name, Qualifier});
	if (!Function)
	{
		Function = MakeUnique<FReportedFunction>(Name, Qualifier);
	}
	return *Function;
}

void FReportedFunctions::Harvest(TFunctionRef<void(FName Name, FName Qualifier, uint64 NumCalls)> Visitor)
{
	UE::TUniqueLock Lock(Mutex);
	for (TPair<TPair<FName, FName>, TUniquePtr<FReportedFunction>>& Pair : ReportedFunctions)
	{
		FReportedFunction& Function = *Pair.Value;
		if (const uint64 NumCalls = Function.NumCalls.exchange(0, std::memory_order_relaxed))
		{
			Visitor(Function.Name, Function.Qualifier, NumCalls);
		}
	}
}

void FReportedFunctions::ResetNumCalls()
{
	UE::TUniqueLock Lock(Mutex);
	for (TPair<TPair<FName, FName>, TUniquePtr<FReportedFunction>>& Pair : ReportedFunctions)
	{
		Pair.Value->NumCalls.store(0, std::memory_order_relaxed);
	}
}

void FReportedFunctions::Serialize(FStructuredArchiveVisitor& Visitor, FReportedFunction*& Function)
{
	// Only procedures codegen gave an entry carry a key; every other procedure saves just this flag.
	bool bHasReportedFunction = Function != nullptr;
	FUtf8String NameString;
	FUtf8String QualifierString;
	if (!Visitor.IsLoading() && Function)
	{
		NameString = FUtf8String(Function->Name.ToString());
		QualifierString = FUtf8String(Function->Qualifier.ToString());
	}
	Visitor.Visit(bHasReportedFunction, TEXT("bHasReportedFunction"));
	if (!bHasReportedFunction)
	{
		return;
	}
	Visitor.Visit(NameString, TEXT("ReportedName"));
	Visitor.Visit(QualifierString, TEXT("ReportedQualifier"));
	if (Visitor.IsLoading())
	{
		Function = &FindOrAdd(FName(FString(NameString)), FName(FString(QualifierString)));
	}
}
} // namespace Verse

#endif // WITH_VERSE_VM
