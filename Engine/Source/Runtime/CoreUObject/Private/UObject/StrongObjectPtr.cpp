// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "UObject/StrongObjectPtr.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Object.h"

#if UE_WITH_STRONGOBJECTPTR_TRACKING
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/SourceLocation.h"
#endif

namespace UEStrongObjectPtr_Private
{
	void ReleaseUObject(const UObject* InObject)
	{
		if (!GExitPurge)
		{
			InObject->ReleaseRef();
		}
	}

#if UE_WITH_STRONGOBJECTPTR_TRACKING
	// The side table and its lock are intentionally heap-allocated and never freed: TStrongObjectPtrs
	// can be destroyed during static destruction, after a conventional global would already be gone.
	FCriticalSection& GetStrongObjectPtrTableLock()
	{
		static FCriticalSection* Lock = new FCriticalSection();
		return *Lock;
	}

	// Held object -> source locations of the strong references currently holding it.
	TMultiMap<const UObject*, UE::FSourceLocation>& GetStrongObjectPtrTable()
	{
		static TMultiMap<const UObject*, UE::FSourceLocation>* Table =
			new TMultiMap<const UObject*, UE::FSourceLocation>();
		return *Table;
	}

	void NotifyStrongReferenceAdded(const UObject* Object, const UE::FSourceLocation& Location)
	{
		if (Object)
		{
			FScopeLock Lock(&GetStrongObjectPtrTableLock());
			// Note: Adds duplicate entries on purpose for same call location
			GetStrongObjectPtrTable().Add(Object, Location);
		}
	}

	void NotifyStrongReferenceRemoved(const UObject* Object, const UE::FSourceLocation& Location)
	{
		if (Object)
		{
			FScopeLock Lock(&GetStrongObjectPtrTableLock());
			for (TMultiMap<const UObject*, UE::FSourceLocation>::TKeyIterator It = GetStrongObjectPtrTable().CreateKeyIterator(Object); It; ++It)
			{
				// Remove one matching entry recorded for this strong reference, there can be multiple matches but only remove one
				const UE::FSourceLocation& Existing = It.Value();
				if (Existing.GetFileName() == Location.GetFileName()
					&& Existing.GetLine() == Location.GetLine()
					&& Existing.GetFunctionName() == Location.GetFunctionName())
				{
					It.RemoveCurrent();
					break;
				}
			}
		}
	}

	FAutoConsoleCommandWithOutputDevice GListStrongObjectPtrReferencersByFileCommand(
		TEXT("gc.StrongObjectPtr.ListReferencersByFile"),
		TEXT("Lists the number of tracked TStrongObjectPtr strong references grouped by source .cpp file, most first."),
		FConsoleCommandWithOutputDeviceDelegate::CreateLambda([](FOutputDevice& Ar)
		{
			TMap<FString, int32> CountByFile;
			{
				FScopeLock Lock(&GetStrongObjectPtrTableLock());
				for (const TPair<const UObject*, UE::FSourceLocation>& Pair : GetStrongObjectPtrTable())
				{
					const ANSICHAR* FilePtr = Pair.Value.GetFileName();
					const FString FileName = (FilePtr && FilePtr[0]) ? FPaths::GetCleanFilename(FString(FilePtr)) : FString(TEXT("<unknown>"));
					CountByFile.FindOrAdd(FileName)++;
				}
			}

			// Most strong references first.
			CountByFile.ValueSort([](const int32& Lhs, const int32& Rhs) { return Lhs > Rhs; });

			int32 Total = 0;
			Ar.Logf(TEXT("Tracked TStrongObjectPtr strong references by file (%d file(s)):"), CountByFile.Num());
			for (const TPair<FString, int32>& Pair : CountByFile)
			{
				Ar.Logf(TEXT("  %5d  %s"), Pair.Value, *Pair.Key);
				Total += Pair.Value;
			}
			Ar.Logf(TEXT("  Total: %d strong reference(s)."), Total);
		}));

	FAutoConsoleCommandWithOutputDevice GListStrongObjectPtrReferencersCommand(
		TEXT("gc.StrongObjectPtr.ListReferencers"),
		TEXT("Lists every tracked TStrongObjectPtr strong reference (held object and source location)."),
		FConsoleCommandWithOutputDeviceDelegate::CreateLambda([](FOutputDevice& Ar)
		{
			FScopeLock Lock(&GetStrongObjectPtrTableLock());
			const TMultiMap<const UObject*, UE::FSourceLocation>& Table = GetStrongObjectPtrTable();

			Ar.Logf(TEXT("Tracked TStrongObjectPtr strong references (%d):"), Table.Num());
			int32 Index = 0;
			for (const TPair<const UObject*, UE::FSourceLocation>& Pair : Table)
			{
				const UObject* Object = Pair.Key;
				const ANSICHAR* FilePtr = Pair.Value.GetFileName();
				const ANSICHAR* FuncPtr = Pair.Value.GetFunctionName();
				Ar.Logf(TEXT("  [%d] %s  <-  %hs(%u) [%hs]"),
					Index++,
					Object ? *Object->GetFullName() : TEXT("<null>"),
					FilePtr ? FilePtr : "?",
					Pair.Value.GetLine(),
					FuncPtr ? FuncPtr : "?");
			}
		}));
#endif // UE_WITH_STRONGOBJECTPTR_TRACKING
}

#if UE_WITH_STRONGOBJECTPTR_TRACKING
namespace UE::StrongObjectPtr
{
	void GetReferencerSourceLocations(const UObject* Object, TArray<UE::FSourceLocation>& OutLocations)
	{
		if (Object)
		{
			FScopeLock Lock(&UEStrongObjectPtr_Private::GetStrongObjectPtrTableLock());
			UEStrongObjectPtr_Private::GetStrongObjectPtrTable().MultiFind(Object, OutLocations);
		}
	}
}
#endif // UE_WITH_STRONGOBJECTPTR_TRACKING
