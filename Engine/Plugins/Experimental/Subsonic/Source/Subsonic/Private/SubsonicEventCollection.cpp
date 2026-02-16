// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEventCollection.h"

#include "Engine/Engine.h"
#include "NativeGameplayTags.h"
#include "StructUtils/StructView.h"
#include "SubsonicHandles.h"
#include "SubsonicLog.h"
#include "SubsonicSubsystem.h"


namespace UE::Subsonic
{
	UE_DEFINE_GAMEPLAY_TAG(TAG_SubsonicEventCorePlay, "Subsonic.Event.Play");
	UE_DEFINE_GAMEPLAY_TAG(TAG_SubsonicEventCoreStop, "Subsonic.Event.Stop");

	namespace CollectionPrivate
	{
		constexpr uint32 InvalidId = static_cast<uint32>(INDEX_NONE);
	} // namespace CollectionPrivate


	void FSubsonicEvent::Execute(const FSubsonicExecutor& InExecutor, const FEventHandle& InHandle) const
	{
		checkf(InExecutor.GetCollectionHandle().CollectionId == InHandle.Collection.CollectionId, TEXT("Invalid execution context: executor CollectionId must match that of the given event handle"));

		FActionHandle ActionHandle { .Event = InHandle };
		for (int32 Index = 0; Index < Actions.Num(); ++Index)
		{
			ActionHandle.Index = Index;

			TConstStructView<FSubsonicEventActionBase> Action = Actions[Index];
			if (const FSubsonicEventActionBase* ActionPtr = Action.GetPtr())
			{
				ActionPtr->Execute(InExecutor, ActionHandle);
			}
			else
			{
				UE_LOG(LogSubsonic, Warning, TEXT("Action not specified: Skipping action at '%s'"), *ActionHandle.ToString());
			}
		}
	}

	FSubsonicEventCollectionDefinition::FSubsonicEventCollectionDefinition(FSubsonicEventCollectionDefinition&& InOther)
	{
		Unregister();

		CollectionId = InOther.CollectionId;
		InOther.CollectionId = GetInvalidId();

		Events = MoveTemp(InOther.Events);
		InOther.Events.Reset();

#if WITH_EDITORONLY_DATA
		Parameters = MoveTemp(InOther.Parameters);
		InOther.Parameters.Reset();
#endif // WITH_EDITORONLY_DATA
	}

	FSubsonicEventCollectionDefinition& FSubsonicEventCollectionDefinition::operator =(FSubsonicEventCollectionDefinition&& InOther)
	{
		Unregister();

		CollectionId = InOther.CollectionId;
		InOther.CollectionId = GetInvalidId();

		Events = MoveTemp(InOther.Events);
		InOther.Events.Reset();

#if WITH_EDITORONLY_DATA
		Parameters = MoveTemp(InOther.Parameters);
		InOther.Parameters.Reset();
#endif // WITH_EDITORONLY_DATA

		return *this;
	}

	void FSubsonicEventCollectionDefinition::AssignId()
	{
		static uint32 MaxId = CollectionPrivate::InvalidId;
		CollectionId = ++MaxId;
	}

	FSubsonicEventCollectionDefinition FSubsonicEventCollectionDefinition::Create(FName Name, TMap<FGameplayTag, FSubsonicEvent> InEvents)
	{
		FSubsonicEventCollectionDefinition NewDefinition;
		NewDefinition.AssignId();

		const FCollectionHandle NewHandle
		{
	#if WITH_EDITORONLY_DATA
				.CollectionName = Name,
	#endif // WITH_EDITORONLY_DATA
				.CollectionId = NewDefinition.GetCollectionId(),
		};

		NewDefinition.Events = MoveTemp(InEvents);
		NewDefinition.Register(NewHandle);
		return MoveTemp(NewDefinition);
	}

	FSubsonicEventCollectionDefinition::~FSubsonicEventCollectionDefinition()
	{
		Unregister();
		CollectionId = GetInvalidId();
	}

	bool FSubsonicEventCollectionDefinition::IsValid() const
	{
		return CollectionId != INDEX_NONE;
	}

	uint32 FSubsonicEventCollectionDefinition::GetCollectionId() const
	{
		return CollectionId;
	}

	const TMap<FGameplayTag, FSubsonicEvent>& FSubsonicEventCollectionDefinition::GetEvents() const
	{
		return Events;
	}

	uint32 FSubsonicEventCollectionDefinition::GetInvalidId()
	{
		return UE::Subsonic::CollectionPrivate::InvalidId;
	}

#if WITH_EDITOR
	FName FSubsonicEventCollectionDefinition::GetEventsPropertyName()
	{
#if WITH_EDITORONLY_DATA
		return GET_MEMBER_NAME_CHECKED(FSubsonicEventCollectionDefinition, Events);
#else
		return { };
#endif // !WITH_EDITORONLY_DATA
	}

	FName FSubsonicEventCollectionDefinition::GetParametersPropertyName()
	{
#if WITH_EDITORONLY_DATA
		return GET_MEMBER_NAME_CHECKED(FSubsonicEventCollectionDefinition, Parameters);
#else
		return { };
#endif // !WITH_EDITORONLY_DATA
	}
#endif // WITH_EDITOR

	void FSubsonicEventCollectionDefinition::Register(const FCollectionHandle& InHandle)
	{
		if (GEngine && IsValid())
		{
			if (USubsonicSubsystem* Subsystem = GEngine->GetEngineSubsystem<USubsonicSubsystem>())
			{
				Subsystem->OnCollectionRegistered(InHandle);
			}
		}
	}

	void FSubsonicEventCollectionDefinition::Unregister()
	{
		if (GEngine && IsValid())
		{
			if (USubsonicSubsystem* Subsystem = GEngine->GetEngineSubsystem<USubsonicSubsystem>())
			{
				Subsystem->OnCollectionUnregistered(FCollectionHandle { .CollectionId = CollectionId });
			}
		}

		CollectionId = CollectionPrivate::InvalidId;
	}

	const FSubsonicEventCollectionDefinition& USubsonicEventCollection::GetDefinition() const
	{
		return CollectionDefinition;
	}

#if WITH_EDITOR
	FName USubsonicEventCollection::GetDefinitionPropertyName()
	{
		return GET_MEMBER_NAME_CHECKED(USubsonicEventCollection, CollectionDefinition);
	}
#endif // WITH_EDITOR

	FCollectionHandle USubsonicEventCollection::GetHandle() const
	{
#if WITH_EDITORONLY_DATA
		FName CollectionName;
		if (const UPackage* CollectionPackage = GetPackage())
		{
			const FTopLevelAssetPath AssetPath(CollectionPackage);
			CollectionName = AssetPath.GetPackageName();
		}
#endif // WITH_EDITORONLY_DATA

		return FCollectionHandle
		{
#if WITH_EDITORONLY_DATA
			.CollectionName = CollectionName,
#endif // WITH_EDITORONLY_DATA
			.CollectionId = CollectionDefinition.GetCollectionId(),
		};
	}

	void USubsonicEventCollection::SetDefinition(FSubsonicEventCollectionDefinition&& Definition)
	{
		CollectionDefinition = MoveTemp(Definition);
	}

	void USubsonicEventCollection::PostInitProperties()
	{
		Super::PostInitProperties();
		CollectionDefinition.AssignId();
	}

	void USubsonicEventCollection::PostLoad()
	{
		checkf(CollectionDefinition.IsValid(), TEXT("Definition should have an assigned Id by this point (via PostInitProperties)"));

		Super::PostLoad();
		CollectionDefinition.Register(GetHandle());
	}

	void USubsonicEventCollection::BeginDestroy()
	{
		CollectionDefinition.Unregister();
		Super::BeginDestroy();
	}

	void USubsonicEventCollectionExecutor::BeginDestroy()
	{
		Executor.Unregister();
		Super::BeginDestroy();
	}

	const USubsonicEventCollection& USubsonicEventCollectionExecutor::GetCollectionChecked() const
	{
		check(Collection.Get());
		return *Collection.Get();
	}

	const USubsonicEventCollection* USubsonicEventCollectionExecutor::GetCollection() const
	{
		return Collection.Get();
	}

	const FSubsonicExecutor& USubsonicEventCollectionExecutor::GetExecutor() const
	{
		return Executor;
	}

	bool USubsonicEventCollectionExecutor::IsValid() const
	{
		return Executor.IsValid() && GetCollection() != nullptr;
	}
} // namespace UE::Subsonic
