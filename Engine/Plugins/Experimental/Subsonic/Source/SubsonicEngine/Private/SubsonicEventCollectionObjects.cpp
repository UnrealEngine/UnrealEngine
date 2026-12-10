// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicEventCollectionObjects.h"

#include "Algo/StableSort.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AudioDevice.h"
#include "Containers/Map.h"
#include "Engine/World.h"
#include "Misc/DataValidation.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SubsonicCollectionTags.h"
#include "SubsonicCoreLog.h"
#include "SubsonicDataStoreHandle.h"
#include "SubsonicExecutor.h"
#include "SubsonicHandles.h"
#include "SubsonicMemory.h"
#include "SubsonicParameterStore.h"
#include "SubsonicValidation.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"


namespace UE::Subsonic
{
	namespace EventCollectionObjectsPrivate
	{
		// One (Name, Value) pair read off the BP script stack by a variadic CustomThunk.
		struct FPinValueRef
		{
			FName Name;
			const FProperty* Property = nullptr;
			const void* Address = nullptr;
		};

		// TInlineAllocator avoids the heap for typical event payload sizes.
		using FPinValueRefArray = TArray<FPinValueRef, TInlineAllocator<8>>;

		// Consumes the variadic tail of a CustomThunk's arguments: (FName, wildcard) pairs until the BP
		// VM emits EX_EndFunctionParms, stepping two arguments per iteration.
		void ReadVariadicPinValues(FFrame& Stack, FPinValueRefArray& OutPinValues)
		{
			while (*Stack.Code != EX_EndFunctionParms)
			{
				FPinValueRef Pin;
				Stack.StepCompiledIn<FNameProperty>(&Pin.Name);

				Stack.MostRecentProperty = nullptr;
				Stack.MostRecentPropertyAddress = nullptr;
				Stack.StepCompiledIn<FProperty>(nullptr);
				Pin.Property = Stack.MostRecentProperty;
				Pin.Address = Stack.MostRecentPropertyAddress;

				OutPinValues.Add(Pin);
			}
		}

		// Builds a parameter store from the variadic pairs, then overlays Override so an explicitly
		// supplied store outranks the individual per-parameter pins.
		FSubsonicParameterStore BuildStoreFromPinValues(const FPinValueRefArray& PinValues, const FSubsonicParameterStore& Override)
		{
			FSubsonicParameterStore Store;
			for (const FPinValueRef& Pin : PinValues)
			{
				if (Pin.Name.IsNone() || !Pin.Property || !Pin.Address)
				{
					continue;
				}

				// Names arrive as authored here, so SetValue sanitizes. It also leaves the store unchanged
				// when the write fails, which matters because a slot present but never written would still
				// outrank the collection's authored value.
				const EPropertyBagResult Result = Store.SetValue(Pin.Name, Pin.Property, Pin.Address);
				if (Result != EPropertyBagResult::Success)
				{
					UE_LOGF(LogSubsonic, Warning,
						"Dropped parameter '%ls' of unsupported type '%ls' from a Subsonic parameter write.",
						*Pin.Name.ToString(), *Pin.Property->GetCPPType());
				}
			}

			Store.MergeFrom(Override);
			return Store;
		}
	} // namespace EventCollectionObjectsPrivate

	const Core::FSubsonicEventCollectionDefinition& USubsonicEventCollection::GetDefinition() const
	{
		return CollectionDefinition;
	}

	void USubsonicEventCollection::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
	{
		Super::GetAssetRegistryTags(Context);

#if WITH_EDITOR
		// Emit the collection graph so the editor can list every collection's locally defined or
		// overridden events and parameters, and their inheritance parents, without loading the assets.
		Core::CollectionAssetTags::FCollectionEventInfoAssetTag Payload;
		CollectionDefinition.GetEvents().GetKeys(Payload.LocalEvents);
		Payload.LocalEvents.Sort([](const FName& Left, const FName& Right) { return Left.LexicalLess(Right); });

		CollectionDefinition.GetParameters().ForEachParameter([&Payload](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess)
		{
			if (!Core::DataStoreNames::IsAudioHandleParameter(Desc))
			{
				Payload.LocalParameters.Add(Desc.Name);
			}
		});
		Payload.LocalParameters.Sort([](const FName& Left, const FName& Right) { return Left.LexicalLess(Right); });

		Core::DataStoreNames::AppendAudioHandleTags(CollectionDefinition.GetParameters(), Payload.AudioHandleTags);
		Payload.AudioHandleTags.Sort([](const FName& Left, const FName& Right) { return Left.LexicalLess(Right); });

		CollectionDefinition.IterateReferencedCollectionObjects([&Payload](UObject& ReferenceObject)
		{
			Payload.Parents.Add(FSoftObjectPath(&ReferenceObject));
		});
		Payload.Parents.Sort([](const FSoftObjectPath& Left, const FSoftObjectPath& Right) { return Left.ToString() < Right.ToString(); });

		if (!Payload.LocalEvents.IsEmpty() || !Payload.LocalParameters.IsEmpty() || !Payload.Parents.IsEmpty() || !Payload.AudioHandleTags.IsEmpty())
		{
			Context.AddTag(FAssetRegistryTag(Core::CollectionAssetTags::TagName_EventInfo, Core::CollectionAssetTags::EncodeCollectionGraph(Payload), FAssetRegistryTag::TT_Hidden));
		}

		const FName PreviewEventName = CollectionDefinition.GetBrowserPreviewSettings().EventName;
		if (CollectionDefinition.CanBrowserPreviewEvent(PreviewEventName))
		{
			Context.AddTag(FAssetRegistryTag(Core::CollectionAssetTags::TagName_BrowserPreviewEvent, PreviewEventName.ToString(), FAssetRegistryTag::TT_Hidden));
		}
#endif // WITH_EDITOR
	}

#if WITH_EDITOR
	FName USubsonicEventCollection::GetDefinitionPropertyName()
	{
		return GET_MEMBER_NAME_CHECKED(USubsonicEventCollection, CollectionDefinition);
	}
#endif // WITH_EDITOR

	Core::FCollectionHandle USubsonicEventCollection::GetHandle() const
	{
#if WITH_EDITORONLY_DATA
		FName CollectionName;
		if (const UPackage* CollectionPackage = GetPackage())
		{
			const FTopLevelAssetPath AssetPath(CollectionPackage);
			CollectionName = AssetPath.GetPackageName();
		}
#endif // WITH_EDITORONLY_DATA

		return Core::FCollectionHandle
		{
#if WITH_EDITORONLY_DATA
			.CollectionName = CollectionName,
#endif // WITH_EDITORONLY_DATA
			.CollectionId = CollectionDefinition.GetCollectionId(),
		};
	}

#if WITH_EDITOR
	Core::FSubsonicEventCollectionDefinition& USubsonicEventCollection::GetMutableDefinition()
	{
		return CollectionDefinition;
	}

	bool USubsonicEventCollection::Modify(bool bAlwaysMarkDirty)
	{
		Core::FSubsonicExecutor::MarkCollectionsEdited();
		return Super::Modify(bAlwaysMarkDirty);
	}

	void USubsonicEventCollection::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
	{
		// A details panel writes the collection after its Modify, so what its actions observe can change again.
		Core::FSubsonicExecutor::MarkCollectionsEdited();
		Super::PostEditChangeChainProperty(PropertyChangedEvent);

		// The FInstancedPropertyBag UPROPERTY inside FSubsonicParameterStore is the schema/value
		// boundary: a chain ending at this node indicates a structural edit (parameter add / remove /
		// rename / type change); a chain extending past it indicates a value-only edit on a bag entry.
		// The store holding the bag is also named Parameters, so a chain into the bag, such as the Variables
		// tab's rename, reaches the store's node first, and the test steps on to the bag's node.
		// Bindings can only be invalidated by structural edits, so only those run the prompt. The
		// CollectionReferences node identifies an inheritance-reference edit (its chain root is the
		// embedded CollectionDefinition, so the node is matched by name anywhere in the chain).
		const FName BagPropName = FSubsonicParameterStore::GetParametersPropertyName();
		const FName BindingsPropName = Core::FSubsonicEventActionBase::GetBindingsParameterName();
		const FName ReferencesPropName = Core::FSubsonicEventCollectionDefinition::GetCollectionReferencesPropertyName();

		bool bIsParameterChange = false;
		bool bIsStructuralChange = false;
		bool bIsReferencesChange = false;

		for (auto* Node = PropertyChangedEvent.PropertyChain.GetHead(); Node; Node = Node->GetNextNode())
		{
			const FName PropName = Node->GetValue()->GetFName();

			if (PropName == ReferencesPropName)
			{
				bIsReferencesChange = true;
				break;
			}

			if (PropName == BindingsPropName)
			{
				bIsParameterChange = true;
				bIsStructuralChange = true;
				break;
			}

			if (PropName == BagPropName)
			{
				// If this node is a store and the bag comes next, then the bag's node is the one tested, since a chain
				// ending at the bag runs on one node past its store. A chain ending at the store itself is structural
				// too, and one into the store's ParameterAccess is not.
				const auto* BagNode = Node;
				const FStructProperty* StoreProperty = CastField<FStructProperty>(Node->GetValue());
				const auto* NextNode = Node->GetNextNode();
				if (StoreProperty && StoreProperty->Struct == FSubsonicParameterStore::StaticStruct() && NextNode && NextNode->GetValue()->GetFName() == BagPropName)
				{
					BagNode = NextNode;
				}

				bIsParameterChange = true;
				bIsStructuralChange = (BagNode->GetNextNode() == nullptr);
				break;
			}
		}

		if (bIsReferencesChange)
		{
			// A reference edit changes the effective surface. Reject any reference that would create a
			// cycle, then rebind this collection to the new effective parameter set. Do NOT run the
			// structural stale-binding prompt -- a binding left dangling by removing a parent is
			// surfaced via IsDataValid / row diagnostics and only repaired by explicit user action.
			RejectCyclicReferences();
			CollectionDefinition.BindAllParameters();
		}
		else
		{
			if (bIsStructuralChange)
			{
				CollectionDefinition.RemoveStaleBindings(GetHandle(), true /* bPromptRemoval */);
			}
			if (bIsParameterChange)
			{
				CollectionDefinition.BindAllParameters();
			}
		}

		// A details edit can take the preview event away without removing it through the definition: making it private,
		// or dropping the parent it comes from.
		CollectionDefinition.ClearStaleBrowserPreviewEvent();

		// Inherited events / parameters resolve dynamically on descendants, but their VALUES are
		// materialized onto descendant action fields, so an authored-content edit must re-materialize
		// every loaded descendant -- a dynamic-view refresh alone would leave those values stale.
		// Interactive churn (e.g. a slider drag) is skipped; the committing change does the propagation.
		if ((PropertyChangedEvent.ChangeType & EPropertyChangeType::Interactive) == 0)
		{
			PropagateChangeToLoadedDescendants();
		}
	}

	void USubsonicEventCollection::PreSave(FObjectPreSaveContext SaveContext)
	{
		Super::PreSave(SaveContext);

		// A safety net for an edit path that changed names without reaching RemoveStaleBindings or BindAllParameters.
		// A cook saves what the editor last synced.
		if (!SaveContext.IsCooking())
		{
			CollectionDefinition.SyncAudioHandles();
		}
	}

	void USubsonicEventCollection::PostEditUndo()
	{
		Super::PostEditUndo();

		// If an undo or redo changed a parameter's name, then it restored the parameter's access level with it, so the stores
		// take the names as they stand, since RemoveStaleBindings would otherwise read the change as a rename and move the
		// level, leaving a Public parameter Private.
		CollectionDefinition.RememberParameterNames();

		// Undo / redo may have restored a reference set; re-run the cycle guard defensively.
		RejectCyclicReferences();
		CollectionDefinition.RemoveStaleBindings(GetHandle());
		CollectionDefinition.BindAllParameters();

		// Restoring this collection's content also changes what its descendants inherit; re-materialize them.
		PropagateChangeToLoadedDescendants();
	}

	EDataValidationResult USubsonicEventCollection::IsDataValid(FDataValidationContext& Context) const
	{
		using namespace UE::Subsonic::Core::Validation;

		FPassContext PassContext;
		PassContext.bCheckInheritance = true; // CollectionDefinition.CollectionReferences supplies ancestors

		// FSubsonicDataValidationContext is a single per-row finding record (Severity + Message +
		// routing fields), distinct from the engine FDataValidationContext accumulator above. The pass
		// fills the array; the loop below promotes each finding into Context.
		TArray<FSubsonicDataValidationContext> Findings;
		ValidateDefinition(GetDefinition(), PassContext, Findings);

		EDataValidationResult Result = EDataValidationResult::Valid;
		for (const FSubsonicDataValidationContext& Finding : Findings)
		{
			if (Finding.Severity == ESeverity::Error)
			{
				Context.AddError(Finding.Message);
				Result = EDataValidationResult::Invalid;
			}
			else if (Finding.Severity == ESeverity::Warning)
			{
				Context.AddWarning(Finding.Message);
			}
		}

		return Result;
	}

	USubsonicEventCollection::FOnAncestorSignatureChanged& USubsonicEventCollection::GetOnAncestorSignatureChangedDelegate()
	{
		return OnAncestorSignatureChanged;
	}

	bool USubsonicEventCollection::RejectCyclicReferences()
	{
		// Collect the ids of referenced collections that can already reach this one (a cycle), then
		// remove them. WouldCreateCycle is cycle-tolerant, so it never trips the effective-ancestor
		// assert even while the offending edge is still present.
		TArray<uint32> CyclicCollectionIds;
		CollectionDefinition.IterateReferencedCollectionObjects([this, &CyclicCollectionIds](UObject& ReferenceObject)
		{
			if (const USubsonicEventCollection* Parent = Cast<USubsonicEventCollection>(&ReferenceObject))
			{
				if (WouldCreateCycle(*this, *Parent))
				{
					CyclicCollectionIds.Add(Parent->GetDefinition().GetCollectionId());
				}
			}
		});

		for (uint32 CyclicCollectionId : CyclicCollectionIds)
		{
			CollectionDefinition.RemoveReferencedCollectionById(CyclicCollectionId);
			UE_LOGF(LogSubsonic, Warning, "Subsonic: rejected a collection reference on '%ls' that would create an inheritance cycle.", *GetName());
		}

		return !CyclicCollectionIds.IsEmpty();
	}

	void USubsonicEventCollection::RefreshInheritedContent()
	{
		Modify();

		// Drop bindings left dangling by an ancestor structural change (silent: no user gesture drives
		// the cascade), then re-copy inherited parameter values onto local action fields. BindAllParameters
		// reads the live ancestor stores, so the result reflects the ancestors' current content.
		CollectionDefinition.RemoveStaleBindings(GetHandle());
		CollectionDefinition.BindAllParameters();

		// An ancestor that deleted the inherited event the preview plays, or made it private, takes it from the preview too.
		// No post-edit runs here, so the asset registry, which the Content Browser's play button reads, is told directly.
		if (CollectionDefinition.ClearStaleBrowserPreviewEvent() && IsAsset())
		{
			if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
			{
				AssetRegistry->AssetUpdateTags(this, EAssetRegistryTagsCaller::FullUpdate);
			}
		}

		OnAncestorSignatureChanged.Broadcast(*this);
	}

	void USubsonicEventCollection::PropagateChangeToLoadedDescendants()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(USubsonicEventCollection::PropagateChangeToLoadedDescendants);

		const Core::FSubsonicEventCollectionDefinition& EditedDefinition = GetDefinition();
		TArray<USubsonicEventCollection*> Descendants;
		for (TObjectIterator<USubsonicEventCollection> CollectionIt; CollectionIt; ++CollectionIt)
		{
			USubsonicEventCollection* Descendant = *CollectionIt;
			if (Descendant == this || !IsValid(Descendant) || Descendant->HasAnyFlags(RF_ClassDefaultObject))
			{
				continue;
			}

			// GetEffectiveAncestors is transitive and dedups diamonds, so this single pass selects every
			// descendant (child, grandchild, diamond leaf) exactly once.
			if (Descendant->GetDefinition().GetEffectiveAncestors().Contains(&EditedDefinition))
			{
				Descendants.Add(Descendant);
			}
		}

		// Each collection refreshes after the collections it inherits from, which have fewer ancestors than it has. A
		// grandchild refreshed first would declare its own copy of a handle its parent is about to declare again. The
		// counts are taken once, as each walks the collection's inheritance.
		TMap<const USubsonicEventCollection*, int32> NumAncestors;
		for (const USubsonicEventCollection* Descendant : Descendants)
		{
			NumAncestors.Add(Descendant, Descendant->GetDefinition().GetEffectiveAncestors().Num());
		}
		Algo::StableSortBy(Descendants, [&NumAncestors](const USubsonicEventCollection* Descendant)
		{
			return NumAncestors.FindChecked(Descendant);
		});

		for (USubsonicEventCollection* Descendant : Descendants)
		{
			Descendant->RefreshInheritedContent();
		}
	}
#endif // WITH_EDITOR


	void USubsonicEventCollection::SetDefinition(Core::FSubsonicEventCollectionDefinition&& Definition)
	{
		CollectionDefinition = MoveTemp(Definition);
	}

	bool USubsonicEventCollection::WouldCreateCycle(const USubsonicEventCollection& Child, const USubsonicEventCollection& AddingParent)
	{
		if (&Child == &AddingParent)
		{
			return true; // direct self-reference
		}

		// Cycle-tolerant reachability: starting from AddingParent, can the reference graph reach Child?
		// If so, the (already-applied) Child -> AddingParent edge closes a loop. A visited set keeps the
		// walk finite even though a cyclic edge may momentarily exist -- which is exactly why this guard
		// cannot use the asserting GetEffectiveAncestors walk.
		const Core::FSubsonicEventCollectionDefinition* ChildDefinition = &Child.GetDefinition();

		TSet<uint32> VisitedIds;
		TArray<const Core::FSubsonicEventCollectionDefinition*> Stack;
		Stack.Add(&AddingParent.GetDefinition());

		while (Stack.Num() > 0)
		{
			const Core::FSubsonicEventCollectionDefinition* Current = Stack.Pop();

			bool bAlreadyVisited = false;
			VisitedIds.Add(Current->GetCollectionId(), &bAlreadyVisited);
			if (bAlreadyVisited)
			{
				continue;
			}

			if (Current == ChildDefinition)
			{
				return true;
			}

			Current->IterateReferencedCollections([&Stack](const Core::FSubsonicEventCollectionDefinition& Parent)
			{
				Stack.Add(&Parent);
			});
		}

		return false;
	}

	void USubsonicEventCollection::PostInitProperties()
	{
		Super::PostInitProperties();
		CollectionDefinition.AssignId();
	}

	void USubsonicEventCollection::PostLoad()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(USubsonicEventCollection::PostLoad);
		LLM_SCOPE_BYTAG(Audio_Subsonic);

		checkf(CollectionDefinition.IsValid(), TEXT("Definition should have an assigned Id by this point (via PostInitProperties)"));

		Super::PostLoad();

#if WITH_EDITOR
		// Fan out PostLoad to every action so subclasses can perform per-action load-time fixup
		// (e.g. rebuild transient parameter metadata derived from referenced sound assets).
		for (TPair<FName, Core::FSubsonicEvent>& EventPair : CollectionDefinition.GetMutableEvents())
		{
			for (Core::FSubsonicEventActionDefinition& ActionDef : EventPair.Value.GetMutableActionCollection())
			{
				if (Core::FSubsonicEventActionBase* ActionBase = ActionDef.GetMutableActionBase())
				{
					ActionBase->OnPostLoad();
				}
			}
		}

		// A referenced (parent) collection may have changed since this asset was last saved, and inherited
		// parameter values are materialized onto local action fields. Force referenced parents to finish
		// loading (PostLoad order between assets is not guaranteed), then re-resolve stale bindings and
		// re-materialize inherited values so the loaded surface reflects the ancestors' current content.
		// Runs after the per-action OnPostLoad fan-out so binding writes into the rebuilt action schema.
		CollectionDefinition.IterateReferencedCollectionObjects([](UObject& ReferencedObject)
		{
			ReferencedObject.ConditionalPostLoad();
		});
		CollectionDefinition.RemoveStaleBindings(GetHandle());
		CollectionDefinition.BindAllParameters();
#else // !WITH_EDITOR
		// Cooked / shipping: resolve inheritance once and fold ancestor content into local storage so
		// the runtime executor reads a self-contained surface (no per-fire ancestor merge). The
		// descendant's serialized data is unchanged -- only in-memory state is populated -- so cook
		// output stays independent of ancestor content.
		if (!IsRunningCookCommandlet())
		{
			CollectionDefinition.FlattenInheritedContentForRuntime();
		}
#endif // !WITH_EDITOR

		Audio::FDeviceId DeviceId = INDEX_NONE;
		if (const UWorld* World = GetWorld())
		{
			if (const FAudioDevice* AudioDevice = World->GetAudioDeviceRaw())
			{
				DeviceId = AudioDevice->DeviceID;
			}
		}

		CollectionDefinition.Register(GetHandle(), DeviceId);
	}

	void USubsonicEventCollection::BeginDestroy()
	{
		CollectionDefinition.Unregister();
		Super::BeginDestroy();
	}

	void USubsonicEventCollectionExecutor::BeginDestroy()
	{
		Executor.Reset();
		Super::BeginDestroy();
	}

	USubsonicEventCollectionExecutor* USubsonicEventCollectionExecutor::Create(UObject& Parent, FName Name, const USubsonicEventCollection& InCollection, Audio::FDeviceId DeviceId)
	{
		const FName ExecutorName = MakeUniqueObjectName(&Parent, USubsonicEventCollectionExecutor::StaticClass(), Name);
		if (USubsonicEventCollectionExecutor* NewExecutor = NewObject<USubsonicEventCollectionExecutor>(&Parent, ExecutorName, RF_Transient))
		{
			class FEventCollectionAccessor : public Core::FSubsonicExecutor::ICollectionAccessor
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

				const Core::FSubsonicEventCollectionDefinition* GetDefinition() const override final
				{
					if (Collection.IsValid())
					{
						return &Collection->GetDefinition();
					}

					return nullptr;
				}

				Core::FCollectionHandle GetHandle() const override final
				{
					if (Collection.IsValid())
					{
						return Collection->GetHandle();
					}

					return Core::FCollectionHandle();
				}
			};

			NewExecutor->Collection = &InCollection;
			NewExecutor->Executor = Core::FSubsonicExecutor::Create(DeviceId, MakeUnique<FEventCollectionAccessor>(InCollection), &Parent);
			return NewExecutor;
		}

		return nullptr;
	}

	bool USubsonicEventCollectionExecutor::ClearAllParameters()
	{
		if (!Executor.IsValid() || !Executor->IsValid())
		{
			return false;
		}

		Executor->ClearParameters();
		return true;
	}

	bool USubsonicEventCollectionExecutor::ClearParameter(FName ParameterName)
	{
		if (!Executor.IsValid() || !Executor->IsValid())
		{
			return false;
		}

		// The store keys parameters by FInstancedPropertyBag's sanitized name, so an authored name such
		// as "My.Param" has to be converted before it will match.
		Executor->ClearParameter(FInstancedPropertyBag::SanitizePropertyName(ParameterName));
		return true;
	}

	bool USubsonicEventCollectionExecutor::ExecuteEvent(FName EventName, const FSubsonicParameterStore& Parameters)
	{
		return Executor.IsValid() && Executor->IsValid() && Executor->ExecuteEvent(EventName, Parameters);
	}

	DEFINE_FUNCTION(USubsonicEventCollectionExecutor::execExecuteEventBP)
	{
		using namespace EventCollectionObjectsPrivate;

		// Declared parameters first, in declaration order: EventName (FName, by value)
		// then Override (FSubsonicParameterStore, by ref due to UPARAM(Ref)).
		P_GET_PROPERTY(FNameProperty, EventName);
		P_GET_STRUCT_REF(FSubsonicParameterStore, Override);

		FPinValueRefArray PinValues;
		ReadVariadicPinValues(Stack, PinValues);

		P_FINISH;

		P_NATIVE_BEGIN;
		bool bResult = false;
		if (USubsonicEventCollectionExecutor* Self = P_THIS)
		{
			if (Self->Executor.IsValid() && Self->Executor->IsValid())
			{
				const FSubsonicParameterStore Store = BuildStoreFromPinValues(PinValues, Override);
				bResult = Self->Executor->ExecuteEvent(EventName, Store);
			}
		}
		*static_cast<bool*>(RESULT_PARAM) = bResult;
		P_NATIVE_END;
	}

	bool USubsonicEventCollectionExecutor::ExecuteEventBP(FName /*EventName*/, const FSubsonicParameterStore& /*Override*/)
	{
		// CustomThunk placeholder: real dispatch runs in execExecuteEventBP.
		// UHT requires a definition for CustomThunk UFUNCTIONs even though the
		// generated bytecode path never invokes this body.
		checkNoEntry();
		return false;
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

	const Core::FSubsonicExecutor& USubsonicEventCollectionExecutor::GetExecutor() const
	{
		check(IsValid());
		return *Executor.Get();
	}

	bool USubsonicEventCollectionExecutor::IsValid() const
	{
		return Executor.IsValid() && Executor->IsValid() && GetCollection() != nullptr;
	}

	bool USubsonicEventCollectionExecutor::SetParameters(FSubsonicParameterStore Parameters, ESubsonicParameterSetMode Mode)
	{
		if (!Executor.IsValid() || !Executor->IsValid())
		{
			return false;
		}

		Executor->SetParameters(MoveTemp(Parameters), Mode);
		return true;
	}

	DEFINE_FUNCTION(USubsonicEventCollectionExecutor::execSetParametersBP)
	{
		using namespace EventCollectionObjectsPrivate;

		// Declared parameters first, in declaration order: Mode (enum, by value) then
		// Override (FSubsonicParameterStore, by ref due to UPARAM(Ref)).
		P_GET_ENUM(ESubsonicParameterSetMode, Mode);
		P_GET_STRUCT_REF(FSubsonicParameterStore, Override);

		FPinValueRefArray PinValues;
		ReadVariadicPinValues(Stack, PinValues);

		P_FINISH;

		P_NATIVE_BEGIN;
		bool bResult = false;
		if (USubsonicEventCollectionExecutor* Self = P_THIS)
		{
			if (Self->Executor.IsValid() && Self->Executor->IsValid())
			{
				FSubsonicParameterStore Store = BuildStoreFromPinValues(PinValues, Override);
				Self->Executor->SetParameters(MoveTemp(Store), Mode);
				bResult = true;
			}
		}
		*static_cast<bool*>(RESULT_PARAM) = bResult;
		P_NATIVE_END;
	}

	bool USubsonicEventCollectionExecutor::SetParametersBP(ESubsonicParameterSetMode /*Mode*/, const FSubsonicParameterStore& /*Override*/)
	{
		// CustomThunk placeholder: real dispatch runs in execSetParametersBP.
		// UHT requires a definition for CustomThunk UFUNCTIONs even though the
		// generated bytecode path never invokes this body.
		checkNoEntry();
		return false;
	}

	void USubsonicEventCollectionExecutor::Unregister()
	{
		if (Executor.IsValid())
		{
			Executor->Unregister();
			Executor.Reset();
		}

		Collection = nullptr;
	}
} // namespace UE::Subsonic
