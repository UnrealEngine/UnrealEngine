// Copyright Epic Games, Inc. All Rights Reserved.

#include "Kismet/BlueprintAsyncActionBase.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/NotNull.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BlueprintAsyncActionBase)

#if DO_ENSURE

#include <atomic>

namespace UE::BlueprintAsyncAction::Private
{
	static TAutoConsoleVariable<int32> CVarMaxActionCount(
		TEXT("bp.MaxAsyncActionCount"),
		10000,
		TEXT("The maximum number of async actions of a that can be active at a time before triggering an ensure. Set to <= 0 to disable")
	);

	/** Total number of async actions that are active */
	static std::atomic<int32> GlobalAsyncActionCount = 0;

	static void DebugRecordAsyncActionCreated(TNotNull<const UBlueprintAsyncActionBase*> Action)
	{
		const int32 CurrentAsyncActionCount = GlobalAsyncActionCount.fetch_add(1, std::memory_order_relaxed) + 1;
		const int32 MaxActionCount = CVarMaxActionCount.GetValueOnAnyThread();
		if (MaxActionCount > 0)
		{
			const UClass* ActionClass = Action->GetClass();
			ensureMsgf(CurrentAsyncActionCount <= MaxActionCount,
				TEXT("Exceeded the maximum number of allowed async actions. Last created action class was %s"),
				*GetNameSafe(ActionClass));
		}
	}

	static void DebugRecordAsyncActionDestroyed()
	{
		GlobalAsyncActionCount.fetch_sub(1, std::memory_order_relaxed);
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
	Super::BeginDestroy();

#if DO_ENSURE
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		UE::BlueprintAsyncAction::Private::DebugRecordAsyncActionDestroyed();
	}
#endif // DO_ENSURE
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
	ClearFlags(RF_StrongRefOnFrame);

	UGameInstance* OldGameInstance = RegisteredWithGameInstance.Get();
	if (OldGameInstance)
	{
		OldGameInstance->UnregisterReferencedObject(this);
		RegisteredWithGameInstance.Reset();
	}
}

