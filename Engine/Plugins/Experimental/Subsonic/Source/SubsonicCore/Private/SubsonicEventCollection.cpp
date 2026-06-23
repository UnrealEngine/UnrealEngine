// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEventCollection.h"

#include "ISubsonicEventRegistry.h"
#include "NativeGameplayTags.h"
#include "StructUtils/PropertyBag.h"
#include "StructUtils/StructView.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicCollectionUtilities.h"
#include "SubsonicCoreLog.h"
#include "SubsonicExecutor.h"
#include "SubsonicHandles.h"
#include "UObject/UnrealType.h"

#if WITH_EDITOR
#include "Styling/AppStyle.h"
#endif // WITH_EDITOR


namespace UE::Subsonic::Core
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

	const TMap<FName, FSubsonicEventActionBoundProperties>& FSubsonicEventActionBase::GetBindings() const
	{
		return Bindings;
	}

	FName FSubsonicEventActionBase::GetBoundParameterForProperty(FName PropertyPath) const
	{
		for (const TPair<FName, FSubsonicEventActionBoundProperties>& Pair : Bindings)
		{
			if (Pair.Value.Properties.Contains(PropertyPath))
			{
				return Pair.Key;
			}
		}
		return NAME_None;
	}

#if WITH_EDITOR
	FName FSubsonicEventActionBase::GetBindingsParameterName()
	{
		return GET_MEMBER_NAME_CHECKED(FSubsonicEventActionBase, Bindings);
	}

	FName FSubsonicEventActionBase::GenerateDefaultBaseIdentifier(const FEventHandle& OwnerHandle)
	{
		const bool bIsPlayEvent = OwnerHandle.EventName == TAG_SubsonicCore_Event_Play.GetTag().GetTagName();
		const bool bIsStopEvent = OwnerHandle.EventName == TAG_SubsonicCore_Event_Stop.GetTag().GetTagName();
		FName DefaultName = bIsPlayEvent || bIsStopEvent || OwnerHandle.EventName.IsNone()
			? OwnerHandle.Collection.CollectionName
			: OwnerHandle.EventName;
		TArray<FString> Tokens;
		DefaultName.ToString().ParseIntoArray(Tokens, TEXT("/"));
		if (!Tokens.IsEmpty())
		{
			const FString Last = MoveTemp(Tokens.Last());
			Last.ParseIntoArray(Tokens, TEXT("."));
			DefaultName = Tokens.IsEmpty()
				? *Last
				: *Tokens.Last();
		}
		return DefaultName;
	}

	void FSubsonicEventActionBase::InitializeDefaultActionName(TInstancedStruct<FSubsonicEventActionBase>& ActionConfig, const FEventHandle& OwnerHandle)
	{
		if (FSubsonicEventActionBase* Action = ActionConfig.GetMutablePtr())
		{
			const FName BaseName = GenerateDefaultBaseIdentifier(OwnerHandle);
			Action->InitializeDefaultName(ActionConfig.GetScriptStruct(), BaseName);
		}
	}

	void FSubsonicEventActionBase::InitializeDefaultName(const UScriptStruct* ActionStruct, FName BaseName)
	{
		if (!ActionStruct)
		{
			return;
		}

		static const FLazyName Name("Name");
		for (TFieldIterator<FProperty> PropIt(ActionStruct); PropIt; ++PropIt)
		{
			if (PropIt->GetOwnerStruct() != ActionStruct)
			{
				break;
			}

			if (PropIt->GetFName() == Name)
			{
				if (FNameProperty* NameProp = CastField<FNameProperty>(*PropIt))
				{
					NameProp->SetPropertyValue_InContainer(this, BaseName);
				}
				break;
			}
		}
	}

	FText FSubsonicEventActionBase::GetDisplayInfo() const
	{
		return FText();
	}

	const FSlateBrush* FSubsonicEventActionBase::GetEditorIcon() const
	{
		return FAppStyle::GetBrush("Icons.Event");;
	}

	void FSubsonicEventActionBase::AddPropertyBinding(FName ParameterName, FName PropertyPath)
	{
		RemovePropertyBinding(PropertyPath);
		Bindings.FindOrAdd(ParameterName).Properties.AddUnique(PropertyPath);
	}

	bool FSubsonicEventActionBase::RemoveAllPropertyBindingsToParameter(FName ParameterName)
	{
		return Bindings.Remove(ParameterName) > 0;
	}

	void FSubsonicEventActionBase::RemovePropertyBinding(FName PropertyPath)
	{
		TArray<FName> ToRemove;
		for (TPair<FName, FSubsonicEventActionBoundProperties>& Pair : Bindings)
		{
			Pair.Value.Properties.Remove(PropertyPath);
			if (Pair.Value.Properties.IsEmpty())
			{
				ToRemove.Add(Pair.Key);
			}
		}

		for (FName Name : ToRemove)
		{
			Bindings.Remove(Name);
		}
	}
#endif // WITH_EDITOR

	const TInstancedStruct<FSubsonicEventActionBase>& FSubsonicEventActionDefinition::GetAction() const
	{
		return Action;
	}

	bool FSubsonicEventActionDefinition::IsEnabled() const
	{
		return bEnabled;
	}

#if WITH_EDITOR
	void FSubsonicEventActionDefinition::SetAction(TInstancedStruct<FSubsonicEventActionBase> NewAction)
	{
		Action = MoveTemp(NewAction);
	}

	void FSubsonicEventActionDefinition::SetEnabled(bool bInEnabled)
	{
		bEnabled = bInEnabled;
	}

	FSubsonicEventActionBase* FSubsonicEventActionDefinition::GetMutableActionBase()
	{
		return Action.GetMutablePtr();
	}
#endif // WITH_EDITOR

	const FSubsonicParameterStore& FSubsonicEvent::GetParameters() const
	{
		return Parameters;
	}

#if WITH_EDITOR
	void FSubsonicEvent::BindParameter(const FSubsonicParameterStore& InSourceParameters, FName ParamName)
	{
		const FInstancedPropertyBag* EffectiveBag = nullptr;

		// Search event-level parameters first (both runtime and editor bags).
		const FPropertyBagPropertyDesc* PropertyDesc = Parameters.FindPropertyDescByName(ParamName);
		if (PropertyDesc)
		{
			EffectiveBag = &Parameters.GetConstParameters();
		}
		else
		{
			// Fall back to collection-level source parameters.
			PropertyDesc = InSourceParameters.FindPropertyDescByName(ParamName);
			if (PropertyDesc)
			{
				EffectiveBag = &InSourceParameters.GetConstParameters();
			}
		}

		if (!PropertyDesc || !PropertyDesc->CachedProperty)
		{
			return;
		}

		check(EffectiveBag);
		const FConstStructView BagView = EffectiveBag->GetValue();
		const void* SrcPtr = PropertyDesc->CachedProperty->ContainerPtrToValuePtr<const void>(BagView.GetMemory());
		if (!ensure(SrcPtr))
		{
			return;
		}

		// Walk the explicit Bindings map for this parameter and resolve each bound action
		// property path. BoundPropName is a dot- and bracket-qualified path produced by
		// SubsonicPropertyBindingExtension::ComputePropertyPath (e.g. "Context.Sound",
		// "Modifiers[0].Sound"), so ResolvePropertyByPath is required to descend through
		// nested structs, indexed array elements, and FInstancedPropertyBag transitions.
		for (FSubsonicEventActionDefinition& ActionDefinition : ActionCollection)
		{
			const UScriptStruct* ActionStructType = ActionDefinition.Action.GetScriptStruct();
			FSubsonicEventActionBase* ActionPtr = ActionDefinition.Action.GetMutablePtr();
			if (!ActionPtr || !ActionStructType)
			{
				continue;
			}

			const FSubsonicEventActionBoundProperties* BoundProps = ActionPtr->GetBindings().Find(ParamName);
			if (!BoundProps)
			{
				continue;
			}

			for (const FName& BoundPropName : BoundProps->Properties)
			{
				BindingUtils::FResolvedActionProperty Resolved = BindingUtils::ResolvePropertyByPath(ActionPtr, ActionStructType, BoundPropName);
				if (!Resolved.Property || !Resolved.ValueAddress)
				{
					continue;
				}
				if (Resolved.Property->HasMetaData("NoBinding"))
				{
					continue;
				}
				if (!BindingUtils::ArePropertiesBindingCompatible(PropertyDesc->CachedProperty, Resolved.Property))
				{
					continue;
				}

				// Editor binding propagation needs write access; FResolvedActionProperty's
				// ValueAddress is const-typed so the intent is explicit at the write site.
				Resolved.Property->CopyCompleteValue(const_cast<void*>(Resolved.ValueAddress), SrcPtr);
			}
		}
	}

	void FSubsonicEvent::UnbindParameter(FName ParamName)
	{
		for (FSubsonicEventActionDefinition& ActionDefinition : ActionCollection)
		{
			if (FSubsonicEventActionBase* ActionPtr = ActionDefinition.Action.GetMutablePtr())
			{
				ActionPtr->RemoveAllPropertyBindingsToParameter(ParamName);
			}
		}
	}
#endif // WITH_EDITOR

	void FSubsonicEvent::Execute(const FSubsonicExecutor& InExecutor, const FEventHandle& InHandle, const FSubsonicParameterStore& InParameters) const
	{
		const Core::FSubsonicEventCollectionDefinition* CollectionDef = InExecutor.GetCollection();
		checkf(CollectionDef && CollectionDef->GetCollectionId() == InHandle.Collection.CollectionId,
			TEXT("Invalid execution context: executor Collection must be valid and Id must match that of the given event handle"));

		FExecutorContext ExecContext
		{
			.ParameterStores =
			{
				&InParameters,                  // Event Instance (per-invocation)
				&Parameters,                    // Event Definition
				&InExecutor.GetParameters(),    // Executor
				&CollectionDef->GetParameters() // Collection (local)
			}
		};

		// Reference parameters (ancestor 0..N), depth-first leftmost-first. Cooked builds fold
		// inherited content into local storage at PostLoad, so GetEffectiveAncestors returns empty
		// here and this loop is a no-op; editor builds push the live ancestor stores so a parent
		// edit is reflected immediately. Layer 4 (local collection) always wins on name collision.
		for (const FSubsonicEventCollectionDefinition* Ancestor : CollectionDef->GetEffectiveAncestors())
		{
			ExecContext.ParameterStores.Add(&Ancestor->GetParameters());
		}

		FActionHandle ActionHandle { .Event = InHandle };
		for (int32 Index = 0; Index < ActionCollection.Num(); ++Index)
		{
			ActionHandle.Index = Index;

			if (!ActionCollection[Index].IsEnabled())
			{
				continue;
			}

			TConstStructView<FSubsonicEventActionBase> Action = ActionCollection[Index].Action;
			if (const FSubsonicEventActionBase* ActionPtr = Action.GetPtr())
			{
				ExecContext.ActionScriptStruct = Action.GetScriptStruct();
				ActionPtr->Execute(InExecutor, ActionHandle, ExecContext);
			}
			else
			{
				UE_LOGF(LogSubsonic, Warning, "Action not specified: Skipping action at '%ls'", *ActionHandle.ToString());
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

	FName FSubsonicEvent::GetParametersPropertyName()
	{
		return GET_MEMBER_NAME_CHECKED(FSubsonicEvent, Parameters);
	}
#endif // WITH_EDITOR

	ESubsonicMemberAccess FSubsonicEvent::GetAccess() const
	{
		return Access;
	}

#if WITH_EDITOR
	TArray<FSubsonicEventActionDefinition>& FSubsonicEvent::GetMutableActionCollection()
	{
		return ActionCollection;
	}

	void FSubsonicEvent::SetAccess(ESubsonicMemberAccess InAccess)
	{
		Access = InAccess;
	}
#endif // WITH_EDITOR

	FSubsonicEventCollectionDefinition::FSubsonicEventCollectionDefinition(FSubsonicEventCollectionDefinition&& InOther)
	{
		if (this != &InOther)
		{
			Unregister();

			CollectionId = InOther.CollectionId;
			InOther.CollectionId = GetInvalidId();

			DeviceId = InOther.DeviceId;
			InOther.DeviceId = INDEX_NONE;

			Events = MoveTemp(InOther.Events);
			InOther.Events.Reset();

			Parameters = MoveTemp(InOther.Parameters);
			InOther.Parameters.Reset();

			// References are part of the definition's identity (e.g. SetDefinition move-assigns a
			// definition that may already own parents); failing to move them would silently drop the
			// moved-from definition's inheritance edges.
			CollectionReferences = MoveTemp(InOther.CollectionReferences);
			InOther.CollectionReferences.Reset();

#if WITH_EDITORONLY_DATA
			EventMetadata = MoveTemp(InOther.EventMetadata);
			InOther.EventMetadata.Reset();
#endif // WITH_EDITORONLY_DATA
		}
	}

	FSubsonicEventCollectionDefinition& FSubsonicEventCollectionDefinition::operator=(FSubsonicEventCollectionDefinition&& InOther)
	{
		if (&InOther != this)
		{
			Unregister();

			CollectionId = InOther.CollectionId;
			InOther.CollectionId = GetInvalidId();

			DeviceId = InOther.DeviceId;
			InOther.DeviceId = INDEX_NONE;

			Events = MoveTemp(InOther.Events);
			InOther.Events.Reset();

			Parameters = MoveTemp(InOther.Parameters);
			InOther.Parameters.Reset();

			// See the move constructor: references move with the definition's identity.
			CollectionReferences = MoveTemp(InOther.CollectionReferences);
			InOther.CollectionReferences.Reset();

#if WITH_EDITORONLY_DATA
			EventMetadata = MoveTemp(InOther.EventMetadata);
			InOther.EventMetadata.Reset();
#endif // WITH_EDITORONLY_DATA
		}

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

	void FSubsonicEventCollectionDefinition::BindAllParameters()
	{
		// Bind collection-level parameters (both runtime and editor).
		Parameters.ForEachParameter([this](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess /* Access */)
		{
			BindParameter(Desc.Name);
		});

		// Bind event-level parameters that have no collection-level counterpart.
		for (TPair<FGameplayTag, FSubsonicEvent>& Pair : Events)
		{
			Pair.Value.GetParameters().ForEachParameter(
				[this, &Pair](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess /* Access */)
				{
					if (!Parameters.FindPropertyDescByName(Desc.Name))
					{
						Pair.Value.BindParameter(Parameters, Desc.Name);
					}
				});
		}

		// Bind inherited ancestor collection parameters, leftmost-first. A name already provided by the
		// local collection store (seeded into Shadowed) is not re-bound; event-level parameters still take
		// precedence because FSubsonicEvent::BindParameter checks the event store first. Editor-only:
		// GetEffectiveAncestors() is empty in cooked builds (inherited content is folded in at PostLoad).
		TSet<FName> Shadowed;
		Parameters.ForEachParameter([&Shadowed](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess /* Access */)
		{
			Shadowed.Add(Desc.Name);
		});

		for (const FSubsonicEventCollectionDefinition* Ancestor : GetEffectiveAncestors())
		{
			const FSubsonicParameterStore& AncestorStore = Ancestor->Parameters;
			AncestorStore.ForEachParameter([this, &AncestorStore, &Shadowed](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess /* Access */)
			{
				bool bAlreadyShadowed = false;
				Shadowed.Add(Desc.Name, &bAlreadyShadowed);
				if (bAlreadyShadowed)
				{
					return;
				}

				for (TPair<FGameplayTag, FSubsonicEvent>& Pair : Events)
				{
					Pair.Value.BindParameter(AncestorStore, Desc.Name);
				}
			});
		}
	}

	void FSubsonicEventCollectionDefinition::BindParameter(FName ParamName)
	{
		for (TPair<FGameplayTag, FSubsonicEvent>& Pair : Events)
		{
			Pair.Value.BindParameter(Parameters, ParamName);
		}
	}

	bool FSubsonicEventCollectionDefinition::RemoveAllPropertyBindingsToParameter(FName ParamName)
	{
		bool bBindingsRemoved = false;

#if WITH_EDITORONLY_DATA
		for (TPair<FGameplayTag, FSubsonicEvent>& EventPair : Events)
		{
			for (FSubsonicEventActionDefinition& ActionDef : EventPair.Value.GetMutableActionCollection())
			{
				if (FSubsonicEventActionBase* ActionBase = ActionDef.GetMutableActionBase())
				{
					bBindingsRemoved |= ActionBase->RemoveAllPropertyBindingsToParameter(ParamName);
				}
			}
		}
#endif // WITH_EDITORONLY_DATA

		return bBindingsRemoved;
	}

	bool FSubsonicEventCollectionDefinition::RemoveStaleBindings(const FCollectionHandle& ParentHandle, bool bPromptRemoval)
	{
#if WITH_EDITORONLY_DATA
		using EStaleBindingResponse = BindingUtils::EStaleBindingResponse;
		using FStalePropertyHandle = BindingUtils::FStalePropertyHandle;

		// Check for stale bindings caused by structural changes (type or name changes) to parameter bags.
		const TMap<FName, TArray<FStalePropertyHandle>> StaleBindings = BindingUtils::FindStaleBindings(*this, ParentHandle);
		if (!StaleBindings.IsEmpty())
		{
			if (bPromptRemoval)
			{ 
				EStaleBindingResponse Response = EStaleBindingResponse::RemoveBindings;
				OnStaleBindingsDetected.Broadcast(StaleBindings, Response);
				if (Response == EStaleBindingResponse::Revert)
				{
					// If an editor is open, it is expected to respond to the delegate above and undo the associated transaction in the
					// next tick. A response of revert essentially signals the remaining removal to be skipped. (If no editor is open,
					// stale bindings are removed and stale bindings are removed on next editor load).
					return false;
				}

				if (Response == EStaleBindingResponse::Rebind)
				{
					// Update binding keys from old parameter name to the detected rename target.
					// Falls back to removal for any parameter where no unique candidate is found.
					for (const TPair<FName, TArray<FStalePropertyHandle>>& Pair : StaleBindings)
					{
						const FName NewParamName = BindingUtils::FindRenameCandidate(*this, Pair.Key, Pair.Value);
						for (const FStalePropertyHandle& Entry : Pair.Value)
						{
							if (FSubsonicEventActionDefinition* Action = FindMutableAction(Entry.Action))
							{
								if (FSubsonicEventActionBase* ActionBase = Action->GetMutableActionBase())
								{
									ActionBase->RemovePropertyBinding(Entry.Property);
									if (!NewParamName.IsNone())
									{
										ActionBase->AddPropertyBinding(NewParamName, Entry.Property);
									}
								}
							}
						}
					}
					return true;
				}
			}
		}
		else
		{
			return false;
		}

		for (const TPair<FName, TArray<FStalePropertyHandle>>& Pair : StaleBindings)
		{
			for (const FStalePropertyHandle& Entry : Pair.Value)
			{
				if (FSubsonicEventActionDefinition* Action = FindMutableAction(Entry.Action))
				{
					if (FSubsonicEventActionBase* ActionBase = Action->GetMutableActionBase())
					{
						ActionBase->RemovePropertyBinding(Entry.Property);
					}
				}
			}
		}

		return true;
#else // !WITH_EDITORONLY_DATA
		return false;
#endif // !WITH_EDITORONLY_DATA
	}

	void FSubsonicEventCollectionDefinition::UnbindParameter(FName ParamName)
	{
		for (TPair<FGameplayTag, FSubsonicEvent>& Pair : Events)
		{
			Pair.Value.UnbindParameter(ParamName);
		}
	}
#endif // WITH_EDITOR

	FSubsonicEventCollectionDefinition FSubsonicEventCollectionDefinition::Create(FName Name, TMap<FGameplayTag, FSubsonicEvent> InEvents, Audio::FDeviceId InDeviceId)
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

		NewDefinition.DeviceId = InDeviceId;
		NewDefinition.Events = MoveTemp(InEvents);
		NewDefinition.Register(NewHandle, InDeviceId);
		return MoveTemp(NewDefinition);
	}

	FSubsonicEventCollectionDefinition::~FSubsonicEventCollectionDefinition()
	{
		Unregister();
		CollectionId = GetInvalidId();
		DeviceId = INDEX_NONE;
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

	bool FSubsonicEventCollectionDefinition::ContainsBinding(FName EventName, FName ParameterName) const
	{
		if (Parameters.FindPropertyDescByName(ParameterName) != nullptr)
		{
			return true;
		}

		if (const FSubsonicEvent* Event = FindEvent(EventName))
		{
			if (Event->GetParameters().FindPropertyDescByName(ParameterName) != nullptr)
			{
				return true;
			}
		}

		return false;
	}

	BindingUtils::FOnStaleBindingsDetected& FSubsonicEventCollectionDefinition::GetOnStaleBindingsDetectedDelegate()
	{
		return OnStaleBindingsDetected;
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
		return UE::Subsonic::Core::CollectionPrivate::InvalidId;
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
		return GET_MEMBER_NAME_CHECKED(FSubsonicEventCollectionDefinition, Parameters);
	}

	TMap<FGameplayTag, FSubsonicEvent>& FSubsonicEventCollectionDefinition::GetMutableEvents()
	{
		return Events;
	}

	FSubsonicParameterStore& FSubsonicEventCollectionDefinition::GetMutableParameters()
	{
		return Parameters;
	}
#endif // WITH_EDITOR

	const FSubsonicParameterStore& FSubsonicEventCollectionDefinition::GetParameters() const
	{
		return Parameters;
	}

	namespace CollectionPrivate
	{
		// Recursive pre-order (depth-first, leftmost-first) ancestor walk. IterateReferencedCollections
		// yields direct parents in array order; each unvisited parent is added before descending into
		// its own parents, so the global order is parent0, parent0's ancestors..., parent1, ...
		//
		// VisitedIds dedups DIAMOND inheritance: two parents sharing a common base form a valid acyclic
		// graph, and the shared base must be collected once (collecting it per-path would also re-walk
		// its subtree, which is exponential on a deep lattice). This is ordinary DAG traversal, not cycle
		// tolerance.
		//
		// PathIds holds the collections on the current recursion path. A reference back onto that path is
		// a true CYCLE. The editor forbids cycles (USubsonicEventCollection::WouldCreateCycle), so reaching
		// one here means an editor bug or references built by native / script code without that guard --
		// fail fast with an assert rather than silently degrading.
		void CollectAncestorsDepthFirst(
			const FSubsonicEventCollectionDefinition& Definition,
			TSet<uint32>& VisitedIds,
			TSet<uint32>& PathIds,
			TArray<const FSubsonicEventCollectionDefinition*>& OutAncestors)
		{
			Definition.IterateReferencedCollections(
				[&VisitedIds, &PathIds, &OutAncestors](const FSubsonicEventCollectionDefinition& Parent)
				{
					const uint32 ParentId = Parent.GetCollectionId();

					checkf(!PathIds.Contains(ParentId),
						TEXT("Subsonic collection inheritance cycle detected at CollectionId %u. The editor ")
						TEXT("forbids cycles (WouldCreateCycle); reaching one here indicates an editor bug or ")
						TEXT("references built without that guard."),
						ParentId);

					bool bAlreadyVisited = false;
					VisitedIds.Add(ParentId, &bAlreadyVisited);
					if (bAlreadyVisited)
					{
						// Already collected via another path (diamond) -- collect once.
						return;
					}

					OutAncestors.Add(&Parent);
					PathIds.Add(ParentId);
					CollectAncestorsDepthFirst(Parent, VisitedIds, PathIds, OutAncestors);
					PathIds.Remove(ParentId);
				});
		}
	} // namespace CollectionPrivate

	void FSubsonicEventCollectionDefinition::BuildEffectiveAncestors(TArray<const FSubsonicEventCollectionDefinition*>& OutAncestors) const
	{
		// Cycles are forbidden at authoring time by USubsonicEventCollection::WouldCreateCycle; the walk
		// asserts (fail fast) if one is reached anyway. VisitedIds dedups diamond inheritance; PathIds
		// (seeded with this collection so a self-reference is caught) drives the cycle assert.
		TSet<uint32> VisitedIds;
		TSet<uint32> PathIds;
		VisitedIds.Add(GetCollectionId());
		PathIds.Add(GetCollectionId());
		CollectionPrivate::CollectAncestorsDepthFirst(*this, VisitedIds, PathIds, OutAncestors);
	}

	TArray<const FSubsonicEventCollectionDefinition*> FSubsonicEventCollectionDefinition::GetEffectiveAncestors() const
	{
		TArray<const FSubsonicEventCollectionDefinition*> Ancestors;
#if WITH_EDITOR
		BuildEffectiveAncestors(Ancestors);
#else // !WITH_EDITOR
		// Cooked: inherited content was folded into local storage by FlattenInheritedContentForRuntime
		// at PostLoad, so there is nothing to walk -- the executor's ancestor push loop is a no-op.
#endif // WITH_EDITOR
		return Ancestors;
	}

	const FSubsonicEvent* FSubsonicEventCollectionDefinition::FindEffectiveEvent(const FGameplayTag& EventTag) const
	{
		if (const FSubsonicEvent* LocalEvent = FindEvent(EventTag))
		{
			return LocalEvent;
		}

		for (const FSubsonicEventCollectionDefinition* Ancestor : GetEffectiveAncestors())
		{
			if (const FSubsonicEvent* InheritedEvent = Ancestor->FindEvent(EventTag))
			{
				return InheritedEvent;
			}
		}

		return nullptr;
	}

	void FSubsonicEventCollectionDefinition::FlattenInheritedContentForRuntime()
	{
		TArray<const FSubsonicEventCollectionDefinition*> Ancestors;
		BuildEffectiveAncestors(Ancestors);

		for (const FSubsonicEventCollectionDefinition* Ancestor : Ancestors)
		{
			// Events: duplicate any inherited event not already present locally. Iteration is depth-first
			// leftmost-first, so the first occurrence of a tag wins; a tag already in local Events is
			// an override and is left untouched.
			for (const TPair<FGameplayTag, FSubsonicEvent>& AncestorEvent : Ancestor->GetEvents())
			{
				if (!Events.Contains(AncestorEvent.Key))
				{
					Events.Add(AncestorEvent.Key, CollectionUtilities::DuplicateEvent(AncestorEvent.Value));
				}
			}

			// Collection parameters: copy any inherited parameter not already present locally. Private
			// parameters were already stripped from the ancestor's runtime bag at cook serialize time,
			// so the folded set is naturally Public-only.
			const FInstancedPropertyBag& AncestorBag = Ancestor->GetParameters().GetConstParameters();
			if (const UPropertyBag* BagStruct = AncestorBag.GetPropertyBagStruct())
			{
				for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
				{
					if (!Parameters.HasParameter(Desc.Name))
					{
						CollectionUtilities::CopyParameterInto(Parameters, Ancestor->GetParameters(), Desc.Name);
					}
				}
			}
		}
	}

#if WITH_EDITOR
	void FSubsonicEventCollectionDefinition::IterateReferencedCollectionObjects(TFunctionRef<void(UObject&)> Func) const
	{
		for (const TScriptInterface<Core::ISubsonicEventCollectionCore>& Ref : CollectionReferences)
		{
			if (UObject* ReferenceObject = Ref.GetObject())
			{
				Func(*ReferenceObject);
			}
		}
	}

	void FSubsonicEventCollectionDefinition::AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore> Reference)
	{
		if (Reference)
		{
			CollectionReferences.Add(MoveTemp(Reference));
		}
	}

	bool FSubsonicEventCollectionDefinition::RemoveReferencedCollectionById(uint32 ReferencedCollectionId)
	{
		const int32 NumRemoved = CollectionReferences.RemoveAll(
			[ReferencedCollectionId](const TScriptInterface<Core::ISubsonicEventCollectionCore>& Ref)
			{
				return Ref && Ref->GetDefinition().GetCollectionId() == ReferencedCollectionId;
			});
		return NumRemoved > 0;
	}

	FName FSubsonicEventCollectionDefinition::GetCollectionReferencesPropertyName()
	{
		return GET_MEMBER_NAME_CHECKED(FSubsonicEventCollectionDefinition, CollectionReferences);
	}

	UObject* FSubsonicEventCollectionDefinition::FindEffectiveEventSourceObject(const FGameplayTag& EventTag) const
	{
		// Depth-first leftmost walk over the reference graph: the first reference object whose local
		// Events defines the tag is the authoring source; otherwise descend into that reference's own
		// references. Mirrors the resolution order of FindEffectiveEvent / GetEffectiveAncestors, but
		// yields the owning UObject so the editor can bind property handles into it.
		UObject* SourceObject = nullptr;
		IterateReferencedCollectionObjects([&SourceObject, &EventTag](UObject& ReferenceObject)
		{
			if (SourceObject)
			{
				return;
			}

			if (const ISubsonicEventCollectionCore* ReferenceInterface = Cast<ISubsonicEventCollectionCore>(&ReferenceObject))
			{
				const FSubsonicEventCollectionDefinition& ReferenceDefinition = ReferenceInterface->GetDefinition();
				if (ReferenceDefinition.FindEvent(EventTag))
				{
					SourceObject = &ReferenceObject;
				}
				else if (UObject* DeeperSource = ReferenceDefinition.FindEffectiveEventSourceObject(EventTag))
				{
					SourceObject = DeeperSource;
				}
			}
		});

		return SourceObject;
	}

	const FPropertyBagPropertyDesc* FSubsonicEventCollectionDefinition::FindEffectiveCollectionParameterDesc(FName Name, const FSubsonicParameterStore*& OutSourceStore) const
	{
		// Local collection store first, then the leftmost ancestor that defines the name. Mirrors the
		// collection-level half of the resolution order used by FindStaleBindings.
		if (const FPropertyBagPropertyDesc* LocalDesc = Parameters.FindPropertyDescByName(Name))
		{
			OutSourceStore = &Parameters;
			return LocalDesc;
		}

		for (const FSubsonicEventCollectionDefinition* Ancestor : GetEffectiveAncestors())
		{
			if (const FPropertyBagPropertyDesc* AncestorDesc = Ancestor->GetParameters().FindPropertyDescByName(Name))
			{
				OutSourceStore = &Ancestor->GetParameters();
				return AncestorDesc;
			}
		}

		OutSourceStore = nullptr;
		return nullptr;
	}
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
	bool FSubsonicEventCollectionDefinition::GetAutoAudition(const FGameplayTag& EventTag) const
	{
		// Auto-audition is a per-collection editor preview preference keyed by event tag. A local sidecar
		// entry applies whether the event is locally authored or inherited, so a child collection may toggle
		// audition on an inherited row without overriding the event. Private events never auto-audition: the
		// option is meaningless for an event that cannot be executed from outside its own collection.
		if (const FSubsonicEvent* Event = FindEffectiveEvent(EventTag))
		{
			if (Event->GetAccess() != ESubsonicMemberAccess::Public)
			{
				return false;
			}
		}

		for (const FSubsonicEditorEventMetadata& Entry : EventMetadata)
		{
			if (Entry.EventTag == EventTag)
			{
				return Entry.bAutoAudition;
			}
		}

		return false;
	}

	void FSubsonicEventCollectionDefinition::SetAutoAudition(const FGameplayTag& EventTag, bool bInAutoAudition)
	{
		for (int32 Index = 0; Index < EventMetadata.Num(); ++Index)
		{
			if (EventMetadata[Index].EventTag == EventTag)
			{
				if (bInAutoAudition)
				{
					EventMetadata[Index].bAutoAudition = true;
				}
				else
				{
					// Entry returns to its all-default state; drop it to keep the sidecar sparse.
					EventMetadata.RemoveAt(Index);
				}
				return;
			}
		}

		if (bInAutoAudition)
		{
			FSubsonicEditorEventMetadata NewEntry;
			NewEntry.EventTag = EventTag;
			NewEntry.bAutoAudition = true;
			EventMetadata.Add(MoveTemp(NewEntry));
		}
	}

	void FSubsonicEventCollectionDefinition::ForEachEffectiveEvent(TFunctionRef<void(const FGameplayTag&, const FSubsonicEvent&, bool, const FEventCollectionAncestorMetadata&)> Func) const
	{
		TSet<FGameplayTag> EmittedTags;

		for (const TPair<FGameplayTag, FSubsonicEvent>& LocalEvent : Events)
		{
			EmittedTags.Add(LocalEvent.Key);
			const FEventCollectionAncestorMetadata Source { .CollectionId = GetCollectionId() };
			Func(LocalEvent.Key, LocalEvent.Value, /*bIsInherited=*/false, Source);
		}

		for (const FSubsonicEventCollectionDefinition* Ancestor : GetEffectiveAncestors())
		{
			for (const TPair<FGameplayTag, FSubsonicEvent>& AncestorEvent : Ancestor->GetEvents())
			{
				bool bAlreadyEmitted = false;
				EmittedTags.Add(AncestorEvent.Key, &bAlreadyEmitted);
				if (bAlreadyEmitted)
				{
					continue;
				}
				const FEventCollectionAncestorMetadata Source { .CollectionId = Ancestor->GetCollectionId() };
				Func(AncestorEvent.Key, AncestorEvent.Value, /*bIsInherited=*/true, Source);
			}
		}
	}

	void FSubsonicEventCollectionDefinition::ForEachEffectiveParameter(TFunctionRef<void(const FPropertyBagPropertyDesc&, ESubsonicMemberAccess, bool, const FEventCollectionAncestorMetadata&)> Func) const
	{
		TSet<FName> EmittedNames;

		Parameters.ForEachParameter([this, &Func, &EmittedNames](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess Access)
		{
			EmittedNames.Add(Desc.Name);
			const FEventCollectionAncestorMetadata Source { .CollectionId = GetCollectionId() };
			Func(Desc, Access, /*bIsInherited=*/false, Source);
		});

		for (const FSubsonicEventCollectionDefinition* Ancestor : GetEffectiveAncestors())
		{
			Ancestor->Parameters.ForEachParameter([Ancestor, &Func, &EmittedNames](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess Access)
			{
				bool bAlreadyEmitted = false;
				EmittedNames.Add(Desc.Name, &bAlreadyEmitted);
				if (bAlreadyEmitted)
				{
					return;
				}
				const FEventCollectionAncestorMetadata Source { .CollectionId = Ancestor->GetCollectionId() };
				Func(Desc, Access, /*bIsInherited=*/true, Source);
			});
		}
	}

	void FSubsonicEventCollectionDefinition::ForEachEffectiveEventParameter(const FGameplayTag& EventTag, TFunctionRef<void(const FPropertyBagPropertyDesc&, ESubsonicMemberAccess, bool, const FEventCollectionAncestorMetadata&)> Func) const
	{
		const FSubsonicEvent* Event = FindEffectiveEvent(EventTag);
		if (!Event)
		{
			return;
		}

		const bool bIsInherited = !Events.Contains(EventTag);
		uint32 SourceCollectionId = GetCollectionId();
		if (bIsInherited)
		{
			for (const FSubsonicEventCollectionDefinition* Ancestor : GetEffectiveAncestors())
			{
				if (Ancestor->FindEvent(EventTag))
				{
					SourceCollectionId = Ancestor->GetCollectionId();
					break;
				}
			}
		}

		const FEventCollectionAncestorMetadata Source { .CollectionId = SourceCollectionId };
		Event->GetParameters().ForEachParameter([&Func, bIsInherited, &Source](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess Access)
		{
			Func(Desc, Access, bIsInherited, Source);
		});
	}
#endif // WITH_EDITORONLY_DATA

	bool FSubsonicEventCollectionDefinition::IsValid() const
	{
		return CollectionId != INDEX_NONE;
	}

#if WITH_EDITOR
	void FSubsonicEventCollectionDefinition::IterateMutableReferencedCollections(TFunctionRef<void(FSubsonicEventCollectionDefinition&)> Func)
	{
		for (TScriptInterface<Core::ISubsonicEventCollectionCore>& Ref : CollectionReferences)
		{
			if (Ref.GetObject())
			{
				Func(Ref->GetMutableDefinition());
			}
		}
	}
#endif // WITH_EDITOR

	void FSubsonicEventCollectionDefinition::IterateReferencedCollections(TFunctionRef<void(const FSubsonicEventCollectionDefinition&)> Func) const
	{
		for (const TScriptInterface<Core::ISubsonicEventCollectionCore>& Ref : CollectionReferences)
		{
			if (Ref.GetObject())
			{
				Func(Ref->GetDefinition());
			}
		}
	}

	void FSubsonicEventCollectionDefinition::Register(const Core::FCollectionHandle& InHandle, Audio::FDeviceId InDeviceId)
	{
		if (IsValid())
		{
			DeviceId = InDeviceId;
			ISubsonicEventRegistry::GetChecked().OnCollectionRegistered(InHandle, DeviceId);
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
		if (ISubsonicEventRegistry* EventRegistry = ISubsonicEventRegistry::Get(); EventRegistry && IsValid())
		{
			EventRegistry->OnCollectionUnregistered(FCollectionHandle { .CollectionId = CollectionId }, DeviceId);
		}

		CollectionId = CollectionPrivate::InvalidId;
		DeviceId = INDEX_NONE;
	}

} // namespace UE::Subsonic::Core
