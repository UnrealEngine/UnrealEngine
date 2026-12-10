// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Kismet/BlueprintAsyncActionBase.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BlueprintAsyncActionBase)

#if DO_ENSURE

#include "Async/TransactionallySafeMutex.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/NotNull.h"
#include "UObject/NameTypes.h"

namespace UE::BlueprintAsyncAction::Private
{
	DEFINE_LOG_CATEGORY_STATIC(LogBlueprintAsyncAction, Log, All);

	static TAutoConsoleVariable<int32> CVarMaxActionCount(
		TEXT("bp.MaxAsyncActionCount"),
		10000,
		TEXT("The maximum number of async actions of a that can be active at a time before triggering an ensure. Set to <= 0 to disable")
	);

	struct FClassCounts
	{
		/** Constructed and not yet destroyed. Includes actions that are ready to destroy but still waiting on GC */
		int32 Alive = 0;

		/** Subset of Alive that has not had SetReadyToDestroy called, so may still be registered with a game instance */
		int32 NotReady = 0;
	};

	/** Total number of async actions that are active */
	static int32 GlobalAsyncActionCount = 0;
	static int32 GlobalNotReadyCount = 0;
	static TMap<FName, FClassCounts> GlobalClassCounts;
	static bool bReportedOverflow = false;
	static UE::FTransactionallySafeMutex GlobalActionCountMutex;

	/** Must be called with GlobalActionCountMutex held */
	static FString BuildTopClassesSummary(int32 MaxClassesToShow)
	{
		TArray<TPair<FName, FClassCounts>> SortedCounts;
		SortedCounts.Reserve(GlobalClassCounts.Num());
		for (const TPair<FName, FClassCounts>& Pair : GlobalClassCounts)
		{
			SortedCounts.Add(Pair);
		}
		SortedCounts.Sort([](const TPair<FName, FClassCounts>& A, const TPair<FName, FClassCounts>& B)
		{
			return A.Value.Alive > B.Value.Alive;
		});

		FString Summary;
		const int32 NumToShow = FMath::Min(MaxClassesToShow, SortedCounts.Num());
		for (int32 Index = 0; Index < NumToShow; ++Index)
		{
			Summary += FString::Printf(TEXT("%s%s(Alive=%d NotReady=%d)"),
				Index > 0 ? TEXT(", ") : TEXT(""),
				*SortedCounts[Index].Key.ToString(),
				SortedCounts[Index].Value.Alive,
				SortedCounts[Index].Value.NotReady);
		}
		return Summary;
	}

	static void DebugRecordAsyncActionCreated(TNotNull<const UBlueprintAsyncActionBase*> Action)
	{
		UE::TScopeLock Lock(GlobalActionCountMutex);
		GlobalAsyncActionCount++;
		GlobalNotReadyCount++;

		FClassCounts& ClassCounts = GlobalClassCounts.FindOrAdd(Action->GetClass()->GetFName());
		ClassCounts.Alive++;
		ClassCounts.NotReady++;

		const int32 MaxActionCount = CVarMaxActionCount.GetValueOnAnyThread();
		if (MaxActionCount > 0 && GlobalAsyncActionCount > MaxActionCount && !bReportedOverflow)
		{
			// The ensure only fires once per process, so building the summary once is enough
			bReportedOverflow = true;

			const FString TopClasses = BuildTopClassesSummary(5);
			const FString LastClassName = GetNameSafe(Action->GetClass());
			UE_LOGF(LogBlueprintAsyncAction, Warning,
				"Async action count %d exceeded max %d (%d not yet SetReadyToDestroy, the rest awaiting GC). Last created class: %ls. Top classes: %ls",
				GlobalAsyncActionCount, MaxActionCount, GlobalNotReadyCount, *LastClassName, *TopClasses);

			ensureMsgf(false,
				TEXT("Exceeded the maximum number of allowed async actions (%d, %d not ready to destroy). Last created action class was %s. Top classes: %s"),
				GlobalAsyncActionCount, GlobalNotReadyCount, *LastClassName, *TopClasses);
		}
	}

	static void DebugRecordAsyncActionReady(TNotNull<const UBlueprintAsyncActionBase*> Action)
	{
		UE::TScopeLock Lock(GlobalActionCountMutex);
		--GlobalNotReadyCount;
		if (FClassCounts* ClassCounts = GlobalClassCounts.Find(Action->GetClass()->GetFName()))
		{
			--ClassCounts->NotReady;
		}
	}

	static void DebugRecordAsyncActionDestroyed(TNotNull<const UBlueprintAsyncActionBase*> Action, bool bWasReadyToDestroy)
	{
		UE::TScopeLock Lock(GlobalActionCountMutex);
		--GlobalAsyncActionCount;
		if (!bWasReadyToDestroy)
		{
			--GlobalNotReadyCount;
		}

		const FName ClassName = Action->GetClass()->GetFName();
		if (FClassCounts* ClassCounts = GlobalClassCounts.Find(ClassName))
		{
			--ClassCounts->Alive;
			if (!bWasReadyToDestroy)
			{
				--ClassCounts->NotReady;
			}
			if (ClassCounts->Alive <= 0)
			{
				GlobalClassCounts.Remove(ClassName);
			}
		}
	}
}
#endif // DO_ENSURE

//////////////////////////////////////////////////////////////////////////
// UBlueprintAsyncActionBase

UBlueprintAsyncActionBase::UBlueprintAsyncActionBase(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		SetFlags(RF_StrongRefOnFrame);

#if DO_ENSURE
		UE::BlueprintAsyncAction::Private::DebugRecordAsyncActionCreated(this);
#endif // DO_ENSURE
	}
}

void UBlueprintAsyncActionBase::BeginDestroy()
{
#if DO_ENSURE
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		// RF_StrongRefOnFrame is cleared by SetReadyToDestroy, so a set flag means it was never called
		UE::BlueprintAsyncAction::Private::DebugRecordAsyncActionDestroyed(this, !HasAnyFlags(RF_StrongRefOnFrame));
	}
#endif // DO_ENSURE

	Super::BeginDestroy();
}

void UBlueprintAsyncActionBase::Activate()
{
}

void UBlueprintAsyncActionBase::RegisterWithGameInstance(const UObject* WorldContextObject)
{
	UWorld* FoundWorld = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull);

	if (FoundWorld && FoundWorld->GetGameInstance())
	{
		RegisterWithGameInstance(FoundWorld->GetGameInstance());
	}
}

void UBlueprintAsyncActionBase::RegisterWithGameInstance(UGameInstance* GameInstance)
{
	if (GameInstance)
	{
		UGameInstance* OldGameInstance = RegisteredWithGameInstance.Get();
		if (OldGameInstance)
		{
			OldGameInstance->UnregisterReferencedObject(this);
		}

		GameInstance->RegisterReferencedObject(this);
		RegisteredWithGameInstance = GameInstance;
	}
}

void UBlueprintAsyncActionBase::SetReadyToDestroy()
{
#if DO_ENSURE
	if (HasAnyFlags(RF_StrongRefOnFrame) && !HasAnyFlags(RF_ClassDefaultObject))
	{
		UE::BlueprintAsyncAction::Private::DebugRecordAsyncActionReady(this);
	}
#endif // DO_ENSURE

	ClearFlags(RF_StrongRefOnFrame);

	UGameInstance* OldGameInstance = RegisteredWithGameInstance.Get();
	if (OldGameInstance)
	{
		OldGameInstance->UnregisterReferencedObject(this);
		RegisteredWithGameInstance.Reset();
	}
}

