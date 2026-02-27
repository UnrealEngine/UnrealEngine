// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEventCollection.h"

#include "Engine/Engine.h"
#include "NativeGameplayTags.h"
#include "StructUtils/StructView.h"
#include "SubsonicHandles.h"
#include "SubsonicLog.h"
#include "SubsonicSubsystem.h"
#include "UObject/UnrealType.h"


namespace UE::Subsonic
{
	UE_DEFINE_GAMEPLAY_TAG(TAG_SubsonicCore, "Subsonic");
	UE_DEFINE_GAMEPLAY_TAG(TAG_SubsonicCore_Event_Play, "Subsonic.Event.Play");
	UE_DEFINE_GAMEPLAY_TAG(TAG_SubsonicCore_Event_Stop, "Subsonic.Event.Stop");

	namespace CollectionPrivate
	{
		constexpr bool bErrorOnMissingTag =
#if WITH_EDITOR
		// Validation will catch missing tags. While fixing up tags or
		// creating new events with an unset tag, this messaging is too pervasive.
		false;
#else // !WITH_EDITOR
		true;
#endif // !WITH_EDITOR
		constexpr uint32 InvalidId = static_cast<uint32>(INDEX_NONE);
	} // namespace CollectionPrivate

	const TInstancedStruct<FSubsonicEventActionBase>& FSubsonicEventActionDefinition::GetAction() const
	{
		return Action;
	}

#if WITH_EDITOR
	void FSubsonicEventActionDefinition::SetAction(TInstancedStruct<FSubsonicEventActionBase> NewAction)
	{
		Action = MoveTemp(NewAction);
	}

	void FSubsonicEvent::BindParameter(const FInstancedPropertyBag& InSourceParameters, FName ParamName)
	{
		for (FSubsonicEventActionDefinition& ActionDefinition : ActionCollection)
		{
			if (FSubsonicEventActionBase* ActionPtr = ActionDefinition.Action.GetMutablePtr())
			{
				ActionPtr->BindParameter(InSourceParameters, ParamName);
			}
		}
	}
#endif // WITH_EDITOR

	void FSubsonicEvent::Execute(const FSubsonicExecutor& InExecutor, const FEventHandle& InHandle) const
	{
		checkf(InExecutor.GetCollectionHandle().CollectionId == InHandle.Collection.CollectionId, TEXT("Invalid execution context: executor CollectionId must match that of the given event handle"));

		FActionHandle ActionHandle { .Event = InHandle };
		for (int32 Index = 0; Index < ActionCollection.Num(); ++Index)
		{
			ActionHandle.Index = Index;

			TConstStructView<FSubsonicEventActionBase> Action = ActionCollection[Index].Action;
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

	const TArray<FSubsonicEventActionDefinition>& FSubsonicEvent::GetActionCollection() const
	{
		return ActionCollection;
	}

#if WITH_EDITOR
	FName FSubsonicEvent::GetActionCollectionPropertyName()
	{
		return GET_MEMBER_NAME_CHECKED(FSubsonicEvent, ActionCollection);
	}
#endif // WITH_EDITOR

#if WITH_EDITOR
	bool FSubsonicEvent::GetAutoAudition() const
	{
		return bAutoAudition;
	}
#endif // WITH_EDITOR

	bool FSubsonicEvent::GetIsPublic() const
	{
		return bIsPublic;
	}

#if WITH_EDITOR
	TArray<FSubsonicEventActionDefinition>& FSubsonicEvent::GetMutableActionCollection()
	{
		return ActionCollection;
	}

	void FSubsonicEvent::SetIsPublic(bool bInIsPublic)
	{
		bIsPublic = bInIsPublic;
	}
#endif // WITH_EDITOR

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

#if WITH_EDITOR
	FSubsonicEventActionDefinition* FSubsonicEventCollectionDefinition::AddAction(const FEventHandle& InHandle, int32 InsertIndex)
	{
		if (FSubsonicEvent* Event = FindMutableEvent(InHandle))
		{
			TArray<FSubsonicEventActionDefinition>& ActionCollection = Event->GetMutableActionCollection();
			if (!ActionCollection.IsValidIndex(InsertIndex))
			{
				return &ActionCollection.AddDefaulted_GetRef();
			}

			return &ActionCollection.InsertDefaulted_GetRef(InsertIndex);
		}

		return nullptr;
	}

	FSubsonicEvent* FSubsonicEventCollectionDefinition::AddEvent(const FGameplayTag& InTag, FSubsonicEvent NewEvent)
	{
		if (ContainsEvent(InTag))
		{
			return nullptr;
		}

		return &Events.Add(InTag, MoveTemp(NewEvent));
	}

	void FSubsonicEventCollectionDefinition::BindParameter(FName ParamName)
	{
		for (TPair<FGameplayTag, FSubsonicEvent>& Pair : Events)
		{
			Pair.Value.BindParameter(Parameters, ParamName);
		}
	}
#endif // WITH_EDITOR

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

#if WITH_EDITOR
	bool FSubsonicEventCollectionDefinition::ClearActions(const FEventHandle& InHandle)
	{
		if (FSubsonicEvent* Event = FindMutableEvent(InHandle))
		{
			Event->GetMutableActionCollection().Empty();
			return true;
		}

		return false;
	}

	void FSubsonicEventCollectionDefinition::ClearEvents()
	{
		Events.Empty();
	}
#endif // WITH_EDITOR

	bool FSubsonicEventCollectionDefinition::ContainsEvent(const FGameplayTag& EventTag) const
	{
		return Events.Contains(EventTag);
	}

	bool FSubsonicEventCollectionDefinition::ContainsEvent(FName Name) const
	{
		const FGameplayTag EventTag = FGameplayTag::RequestGameplayTag(Name, CollectionPrivate::bErrorOnMissingTag);
		if (EventTag.GetTagName().IsValid() || Name.IsNone())
		{
			return ContainsEvent(EventTag);
		}

		return false;

	}

	bool FSubsonicEventCollectionDefinition::ContainsEvent(const FEventHandle& InHandle) const
	{
		if (InHandle.Collection.CollectionId == CollectionId)
		{
			return ContainsEvent(InHandle.EventName);
		}

		return false;
	}

	const FSubsonicEventActionDefinition* FSubsonicEventCollectionDefinition::FindAction(const FActionHandle& InHandle) const
	{
		if (const FSubsonicEvent* Event = FindEvent(InHandle.Event))
		{
			const TArray<FSubsonicEventActionDefinition>& Actions = Event->GetActionCollection();
			if (Actions.IsValidIndex(InHandle.Index))
			{
				return &Actions[InHandle.Index];
			}
		}

		return nullptr;
	}

	const FSubsonicEvent* FSubsonicEventCollectionDefinition::FindEvent(const FGameplayTag& EventTag) const
	{
		return Events.Find(EventTag);
	}

	const FSubsonicEvent* FSubsonicEventCollectionDefinition::FindEvent(FName Name) const
	{
		const FGameplayTag EventTag = FGameplayTag::RequestGameplayTag(Name, CollectionPrivate::bErrorOnMissingTag);
		return FindEvent(EventTag);
	}

	const FSubsonicEvent* FSubsonicEventCollectionDefinition::FindEvent(const FEventHandle& InHandle) const
	{
		if (InHandle.Collection.CollectionId == CollectionId)
		{
			return FindEvent(InHandle.EventName);
		}

		return nullptr;
	}

#if WITH_EDITOR
	FSubsonicEventActionDefinition* FSubsonicEventCollectionDefinition::FindMutableAction(const FActionHandle& InHandle)
	{
		if (FSubsonicEvent* Event = FindMutableEvent(InHandle.Event))
		{
			TArray<FSubsonicEventActionDefinition>& Actions = Event->ActionCollection;
			if (Actions.IsValidIndex(InHandle.Index))
			{
				return &Actions[InHandle.Index];
			}
		}

		return nullptr;
	}

	FSubsonicEvent* FSubsonicEventCollectionDefinition::FindMutableEvent(const FEventHandle& InHandle)
	{
		if (InHandle.Collection.CollectionId == GetCollectionId())
		{
			const FGameplayTag EventTag = FGameplayTag::RequestGameplayTag(InHandle.EventName, CollectionPrivate::bErrorOnMissingTag);
			if (EventTag.GetTagName().IsValid() || InHandle.EventName.IsNone())
			{
				return Events.Find(EventTag);
			}
		}

		return nullptr;
	}
#endif // WITH_EDITOR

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

	bool FSubsonicEventCollectionDefinition::IsValid() const
	{
		return CollectionId != INDEX_NONE;
	}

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

#if WITH_EDITOR
	bool FSubsonicEventCollectionDefinition::RemoveAction(const FActionHandle& InHandle)
	{
		if (FSubsonicEvent* Event = FindMutableEvent(InHandle.Event))
		{
			TArray<FSubsonicEventActionDefinition>& Actions = Event->GetMutableActionCollection();
			if (Actions.IsValidIndex(InHandle.Index))
			{
				Actions.RemoveAt(InHandle.Index);
				return true;
			}
		}

		return false;
	}

	bool FSubsonicEventCollectionDefinition::RemoveEvent(const FEventHandle& InHandle)
	{
		if (InHandle.Collection.CollectionId == CollectionId)
		{
			const FGameplayTag EventTag = FGameplayTag::RequestGameplayTag(InHandle.EventName, CollectionPrivate::bErrorOnMissingTag);
			if (EventTag.GetTagName().IsValid() || InHandle.EventName.IsNone())
			{
				return Events.Remove(EventTag) > 0;
			}
		}

		return false;
	}
#endif // WITH_EDITOR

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

#if WITH_EDITOR
	FSubsonicEventCollectionDefinition& USubsonicEventCollection::GetMutableDefinition()
	{
		return CollectionDefinition;
	}
#endif // WITH_EDITOR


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

	USubsonicEventCollectionExecutor* USubsonicEventCollectionExecutor::Create(UObject& Parent, FName Name, const USubsonicEventCollection& InCollection, Audio::FDeviceId DeviceId)
	{
		if (USubsonicEventCollectionExecutor* NewExecutor = NewObject<USubsonicEventCollectionExecutor>(&Parent, Name, RF_Transient))
		{
			class FEventCollectionAccessor : public FSubsonicExecutor::ICollectionAccessor
			{
				// Parent USubsonicEventExecutor contains strong ptr, so no need
				// to induce GC overhead by making this a strong pointer.
				TWeakObjectPtr<const USubsonicEventCollection> Collection;

			public:
				FEventCollectionAccessor(const USubsonicEventCollection& InCol)
					: Collection(TWeakObjectPtr<const USubsonicEventCollection>(&InCol))
				{
				}

				virtual ~FEventCollectionAccessor() = default;

				const FSubsonicEventCollectionDefinition* GetDefinition() const override final
				{
					if (Collection.IsValid())
					{
						return &Collection->GetDefinition();
					}

					return nullptr;
				}

				FCollectionHandle GetHandle() const override final
				{
					if (Collection.IsValid())
					{
						return Collection->GetHandle();
					}

					return FCollectionHandle();
				}
			};

			NewExecutor->Collection = &InCollection;
			NewExecutor->Executor = FSubsonicExecutor::Create(DeviceId, MakeUnique<FEventCollectionAccessor>(InCollection));
			return NewExecutor;
		}

		return nullptr;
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

	void USubsonicEventCollectionExecutor::Unregister()
	{
		Executor.Unregister();
	}
} // namespace UE::Subsonic
