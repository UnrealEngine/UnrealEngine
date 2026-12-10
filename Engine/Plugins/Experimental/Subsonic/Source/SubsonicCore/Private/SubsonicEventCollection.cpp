// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicEventCollection.h"

#include "ISubsonicEventRegistry.h"
#include "Math/UnrealMathUtility.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "StructUtils/PropertyBag.h"
#include "StructUtils/StructView.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicCollectionUtilities.h"
#include "SubsonicCoreLog.h"
#include "SubsonicDataStoreHandle.h"
#include "SubsonicExecutor.h"
#include "SubsonicHandles.h"
#include "SubsonicMemory.h"
#include "UObject/UnrealType.h"

#if WITH_EDITOR
#include "Styling/AppStyle.h"
#endif // WITH_EDITOR


namespace UE::Subsonic::Core
{
	const FName PlayEventName("Play");
	const FName StopEventName("Stop");

	namespace CollectionPrivate
	{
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

	FName FSubsonicEventActionBase::GetAudioHandleName(FName MemberPath) const
	{
		return GetBoundParameterForProperty(MemberPath);
	}

#if WITH_EDITOR
	FName FSubsonicEventActionBase::GetBindingsParameterName()
	{
		return GET_MEMBER_NAME_CHECKED(FSubsonicEventActionBase, Bindings);
	}

	FName FSubsonicEventActionBase::GenerateDefaultBaseIdentifier(const FEventHandle& OwnerHandle)
	{
		const bool bIsPlayEvent = OwnerHandle.EventName == PlayEventName;
		const bool bIsStopEvent = OwnerHandle.EventName == StopEventName;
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
		if (ActionStruct)
		{
			static const FLazyName Name("Name");
			for (TFieldIterator<FProperty> PropIt(ActionStruct); PropIt; ++PropIt)
			{
				if (PropIt->GetFName() == Name)
				{
					if (FNameProperty* NameProp = CastField<FNameProperty>(*PropIt))
					{
						const FName InitName = NameProp->GetPropertyValue_InContainer(this);
						if (InitName.IsNone())
						{
							NameProp->SetPropertyValue_InContainer(this, BaseName);
						}
						break;
					}
				}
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

	void FSubsonicEventActionBase::SetAudioHandleName(FName MemberPath, FName Name)
	{
		if (Name.IsNone())
		{
			RemovePropertyBinding(MemberPath);
			return;
		}

		AddPropertyBinding(FInstancedPropertyBag::SanitizePropertyName(Name), MemberPath);
	}

	void FSubsonicEventActionBase::AddPropertyBinding(FName ParameterName, FName PropertyPath)
	{
		// What the collection's actions observe can change (see FSubsonicExecutor::MarkCollectionsEdited).
		FSubsonicExecutor::MarkCollectionsEdited();

		RemovePropertyBinding(PropertyPath);
		Bindings.FindOrAdd(ParameterName).Properties.AddUnique(PropertyPath);
	}

	bool FSubsonicEventActionBase::RemoveAllPropertyBindingsToParameter(FName ParameterName)
	{
		// What the collection's actions observe can change (see FSubsonicExecutor::MarkCollectionsEdited).
		FSubsonicExecutor::MarkCollectionsEdited();

		return Bindings.Remove(ParameterName) > 0;
	}

	void FSubsonicEventActionBase::RemovePropertyBinding(FName PropertyPath)
	{
		// What the collection's actions observe can change (see FSubsonicExecutor::MarkCollectionsEdited).
		FSubsonicExecutor::MarkCollectionsEdited();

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
		// What the collection's actions observe can change (see FSubsonicExecutor::MarkCollectionsEdited).
		FSubsonicExecutor::MarkCollectionsEdited();

		Action = MoveTemp(NewAction);
	}

	void FSubsonicEventActionDefinition::SetEnabled(bool bInEnabled)
	{
		// What the collection's actions observe can change (see FSubsonicExecutor::MarkCollectionsEdited).
		FSubsonicExecutor::MarkCollectionsEdited();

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
	FSubsonicParameterStore& FSubsonicEvent::GetMutableParameters()
	{
		return Parameters;
	}

	void FSubsonicEvent::BindParameters(const FSubsonicEventCollectionDefinition& Definition)
	{
		for (FSubsonicEventActionDefinition& ActionDefinition : ActionCollection)
		{
			const UScriptStruct* ActionStructType = ActionDefinition.Action.GetScriptStruct();
			FSubsonicEventActionBase* ActionPtr = ActionDefinition.Action.GetMutablePtr();
			if (ActionPtr && ActionStructType)
			{
				BindingUtils::SeedBindings(Definition, this, *ActionPtr, *ActionStructType);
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

	FSubsonicEvent FSubsonicEvent::MakeCookedCopy() const
	{
		FSubsonicEvent Cooked = *this;
		for (FSubsonicEventActionDefinition& ActionDefinition : Cooked.ActionCollection)
		{
			FSubsonicEventActionBase* Action = ActionDefinition.Action.GetMutablePtr();
			const UScriptStruct* ActionStruct = ActionDefinition.Action.GetScriptStruct();
			if (!Action || !ActionStruct)
			{
				continue;
			}

			// If the event's own parameter that a cook strips drives a bound path, then the path moves under the constant key,
			// which no parameter holds, so that it reads nothing and the value seeding copied in plays, since a cooked build
			// would read a collection parameter of the stripped one's name in its place. The path stays bound, so a binding
			// on what holds it still leaves it alone.
			TArray<FName> ConstantPaths;
			for (auto It = Action->Bindings.CreateIterator(); It; ++It)
			{
				const FName ParamName = It.Key();
				if (ParamName == BindingUtils::GetConstantBindingName() || Parameters.IsKeptByCook(ParamName))
				{
					continue;
				}

				It.Value().Properties.RemoveAll([this, Action, ActionStruct, ParamName, &ConstantPaths](const FName Path)
				{
					const BindingUtils::FResolvedActionProperty Resolved = BindingUtils::ResolvePropertyByPath(Action, ActionStruct, Path);
					if (Resolved.Property && BindingUtils::FindEventBindingSource(*this, ParamName, *Resolved.Property))
					{
						ConstantPaths.Add(Path);
						return true;
					}
					return false;
				});
				if (It.Value().Properties.IsEmpty())
				{
					It.RemoveCurrent();
				}
			}

			if (!ConstantPaths.IsEmpty())
			{
				Action->Bindings.FindOrAdd(BindingUtils::GetConstantBindingName()).Properties.Append(ConstantPaths);
			}
		}

		Cooked.Parameters = Parameters.MakeCookedCopy();
		return Cooked;
	}
#endif // WITH_EDITOR

	bool FSubsonicEvent::Serialize(FArchive& Ar)
	{
#if WITH_EDITOR
		if (Ar.IsSaving() && Ar.IsCooking())
		{
			// The copy is saved, so the live event keeps its bindings for the editor.
			FSubsonicEvent Cooked = MakeCookedCopy();
			UScriptStruct* Struct = StaticStruct();
			Struct->SerializeTaggedProperties(Ar, reinterpret_cast<uint8*>(&Cooked), Struct, nullptr);
			return true;
		}
#endif // WITH_EDITOR

		return false;
	}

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

#if WITH_EDITORONLY_DATA
		ExecContext.EventStore = &Parameters;
		ExecContext.CollectionStores = { &CollectionDef->GetParameters() };
#endif // WITH_EDITORONLY_DATA

		// Reference parameters (ancestor 0..N), depth-first leftmost-first. Cooked builds fold
		// inherited content into local storage at PostLoad, so GetEffectiveAncestors returns empty
		// here and this loop is a no-op; editor builds push the live ancestor stores so a parent
		// edit is reflected immediately. The local collection wins on name collision among the
		// parameters a binding reads (see FExecutorContext::FindBoundParameter).
		for (const FSubsonicEventCollectionDefinition* Ancestor : CollectionDef->GetEffectiveAncestors())
		{
			ExecContext.ParameterStores.Add(&Ancestor->GetParameters());
#if WITH_EDITORONLY_DATA
			ExecContext.CollectionStores.Add(&Ancestor->GetParameters());
#endif // WITH_EDITORONLY_DATA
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
				TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicEventActionBase::Execute);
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
	const FText& FSubsonicEvent::GetDescription() const
	{
		return Description;
	}

	TArray<FSubsonicEventActionDefinition>& FSubsonicEvent::GetMutableActionCollection()
	{
		return ActionCollection;
	}

	void FSubsonicEvent::SetAccess(ESubsonicMemberAccess InAccess)
	{
		Access = InAccess;
	}

	void FSubsonicEvent::SetDescription(const FText& InDescription)
	{
		Description = InDescription;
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

			BrowserPreviewSettings = MoveTemp(InOther.BrowserPreviewSettings);
			InOther.BrowserPreviewSettings = { };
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

			BrowserPreviewSettings = MoveTemp(InOther.BrowserPreviewSettings);
			InOther.BrowserPreviewSettings = { };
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
		// What the collection's actions observe can change (see FSubsonicExecutor::MarkCollectionsEdited).
		FSubsonicExecutor::MarkCollectionsEdited();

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

	FSubsonicEvent* FSubsonicEventCollectionDefinition::AddEvent(FName InName, FSubsonicEvent NewEvent)
	{
		// What the collection's actions observe can change (see FSubsonicExecutor::MarkCollectionsEdited).
		FSubsonicExecutor::MarkCollectionsEdited();

		if (ContainsEvent(InName))
		{
			return nullptr;
		}

		return &Events.Add(InName, MoveTemp(NewEvent));
	}

	void FSubsonicEventCollectionDefinition::BindAllParameters()
	{
		// What the collection's actions observe can change (see FSubsonicExecutor::MarkCollectionsEdited).
		FSubsonicExecutor::MarkCollectionsEdited();

		SyncAudioHandles();

		// Each binding takes the value of the parameter it reads, the event's own, the collection's or an inherited
		// ancestor's, in the order a cooked build reads them (see BindingUtils::FindBindingSource), outermost first.
		// Editor-only: GetEffectiveAncestors() is empty in cooked builds (inherited content is folded in at PostLoad).
		for (TPair<FName, FSubsonicEvent>& Pair : Events)
		{
			Pair.Value.BindParameters(*this);
		}
	}

	bool FSubsonicEventCollectionDefinition::RemoveAllPropertyBindingsToParameter(FName ParamName)
	{
		bool bBindingsRemoved = false;

#if WITH_EDITORONLY_DATA
		for (TPair<FName, FSubsonicEvent>& EventPair : Events)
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

	void FSubsonicEventCollectionDefinition::RememberParameterNames()
	{
#if WITH_EDITORONLY_DATA
		Parameters.RememberParameterNames();
		for (TPair<FName, FSubsonicEvent>& EventPair : Events)
		{
			EventPair.Value.Parameters.RememberParameterNames();
		}
#endif // WITH_EDITORONLY_DATA
	}

	bool FSubsonicEventCollectionDefinition::RemoveStaleBindings(const FCollectionHandle& ParentHandle, bool bPromptRemoval)
	{
		// What the collection's actions observe can change (see FSubsonicExecutor::MarkCollectionsEdited).
		FSubsonicExecutor::MarkCollectionsEdited();

#if WITH_EDITORONLY_DATA
		using EStaleBindingResponse = BindingUtils::EStaleBindingResponse;
		using FStalePropertyHandle = BindingUtils::FStalePropertyHandle;

		SyncAudioHandles();

		// Once the bindings name the parameters as they stand, the stores remember those names, so a later rename in place
		// is told apart from another parameter of its type (see BindingUtils::FindRenameCandidate). Each store first moves
		// the access levels of the parameters renamed since, which the rename left under the old names.
		const auto RememberParameterNames = [this]()
		{
			Parameters.MoveAccessToRenamedParameters();
			Parameters.RememberParameterNames();
			for (TPair<FName, FSubsonicEvent>& EventPair : Events)
			{
				EventPair.Value.Parameters.MoveAccessToRenamedParameters();
				EventPair.Value.Parameters.RememberParameterNames();
			}
		};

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
					// Falls back to removal for any parameter where no unique candidate is found. Every
					// target is found before any binding moves, as the prompt found them: a rebinding marks
					// its target bound, which would hide it from a later old name that shares it.
					TMap<FName, FName> RenameTargets;
					for (const TPair<FName, TArray<FStalePropertyHandle>>& Pair : StaleBindings)
					{
						RenameTargets.Add(Pair.Key, BindingUtils::FindRenameCandidate(*this, Pair.Key, Pair.Value));
					}

					for (const TPair<FName, TArray<FStalePropertyHandle>>& Pair : StaleBindings)
					{
						const FName NewParamName = RenameTargets.FindRef(Pair.Key);
						for (const FStalePropertyHandle& Entry : Pair.Value)
						{
							if (FSubsonicEventActionDefinition* Action = FindMutableAction(Entry.Action))
							{
								if (FSubsonicEventActionBase* ActionBase = Action->GetMutableActionBase())
								{
									// A path that no longer resolves, such as an element since removed, binds nothing under
									// any name, so its binding goes rather than move.
									ActionBase->RemovePropertyBinding(Entry.Property);
									const UScriptStruct* ActionStruct = Action->GetAction().GetScriptStruct();
									const bool bResolves = ActionStruct && BindingUtils::ResolvePropertyByPath(ActionBase, ActionStruct, Entry.Property).Property;
									if (!NewParamName.IsNone() && bResolves)
									{
										ActionBase->AddPropertyBinding(NewParamName, Entry.Property);
									}
								}
							}
						}
					}
					RememberParameterNames();
					return true;
				}
			}
		}
		else
		{
			RememberParameterNames();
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

		RememberParameterNames();
		return true;
#else // !WITH_EDITORONLY_DATA
		return false;
#endif // !WITH_EDITORONLY_DATA
	}

	bool FSubsonicEventCollectionDefinition::SyncAudioHandles()
	{
		using namespace DataStoreNames;

		// Keyed by the name each action binds, with the type of the first slot that binds it. A second slot binding the
		// name with another type is a mismatch validation reports, so it declares nothing.
		TMap<FName, const UScriptStruct*> BoundNames;
		bool bClearedBinding = false;
		for (TPair<FName, FSubsonicEvent>& EventPair : Events)
		{
			for (FSubsonicEventActionDefinition& ActionDefinition : EventPair.Value.GetMutableActionCollection())
			{
				const UScriptStruct* ActionStruct = ActionDefinition.GetAction().GetScriptStruct();
				FSubsonicEventActionBase* Action = ActionDefinition.GetMutableActionBase();
				if (!ActionStruct || !Action)
				{
					continue;
				}

				const TArray<FAudioHandleSlot> UsedSlots = FindUsedAudioHandleSlots(*ActionStruct, *Action);
				for (const FAudioHandleSlot& Slot : FindAudioHandleSlots(*ActionStruct))
				{
					const FName Name = Action->GetAudioHandleName(Slot.MemberPath);
					if (Name.IsNone())
					{
						continue;
					}

					// A hidden member addresses nothing, so its name goes; showing the member again asks for a name anew.
					const bool bIsUsed = UsedSlots.ContainsByPredicate([&Slot](const FAudioHandleSlot& UsedSlot)
					{
						return UsedSlot.MemberPath == Slot.MemberPath;
					});
					if (!bIsUsed)
					{
						Action->SetAudioHandleName(Slot.MemberPath, NAME_None);
						bClearedBinding = true;
					}
					else if (!BoundNames.Contains(Name))
					{
						BoundNames.Add(Name, Slot.HandleType);
					}
				}
			}
		}

		// A handle is Private, so script never writes it, and a cook keeps it whatever its access (see
		// FSubsonicParameterStore::IsKeptByCook).
		TArray<FName> UnusedNames;
		TArray<FName> PublicNames;
		Parameters.ForEachParameter([&BoundNames, &UnusedNames, &PublicNames](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess Access)
		{
			if (!GetAudioHandleType(Desc))
			{
				return;
			}

			if (!BoundNames.Contains(Desc.Name))
			{
				UnusedNames.Add(Desc.Name);
			}
			else if (Access == ESubsonicMemberAccess::Public)
			{
				PublicNames.Add(Desc.Name);
			}
		});

		for (const FName Name : PublicNames)
		{
			Parameters.SetMemberAccess(Name, ESubsonicMemberAccess::Private);
		}

		if (!UnusedNames.IsEmpty())
		{
			// Dropped from the access map first: the map only accepts names the bag holds.
			for (const FName Name : UnusedNames)
			{
				Parameters.SetMemberAccess(Name, ESubsonicMemberAccess::Private);
			}
			Parameters.GetParameters().RemovePropertiesByName(UnusedNames);
		}

		bool bDeclaredName = false;
		for (const TPair<FName, const UScriptStruct*>& BoundName : BoundNames)
		{
			const FSubsonicParameterStore* SourceStore = nullptr;
			if (FindEffectiveCollectionParameterDesc(BoundName.Key, SourceStore))
			{
				continue;
			}

			if (Parameters.GetParameters().AddProperty(BoundName.Key, EPropertyBagPropertyType::Struct, BoundName.Value) == EPropertyBagAlterationResult::Success)
			{
				bDeclaredName = true;
			}
		}

		return bClearedBinding || bDeclaredName || !UnusedNames.IsEmpty() || !PublicNames.IsEmpty();
	}

	void FSubsonicEventCollectionDefinition::UnbindParameter(FName ParamName)
	{
		for (TPair<FName, FSubsonicEvent>& Pair : Events)
		{
			Pair.Value.UnbindParameter(ParamName);
		}
	}
#endif // WITH_EDITOR

	FSubsonicEventCollectionDefinition FSubsonicEventCollectionDefinition::Create(FName Name, TMap<FName, FSubsonicEvent> InEvents, Audio::FDeviceId InDeviceId)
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
		ClearStaleBrowserPreviewEvent();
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

	bool FSubsonicEventCollectionDefinition::ContainsEvent(FName Name) const
	{
		return Events.Contains(Name);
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

	const FSubsonicEvent* FSubsonicEventCollectionDefinition::FindEvent(FName Name) const
	{
		return Events.Find(Name);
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
			return Events.Find(InHandle.EventName);
		}

		return nullptr;
	}
#endif // WITH_EDITOR

	uint32 FSubsonicEventCollectionDefinition::GetCollectionId() const
	{
		return CollectionId;
	}

	const TMap<FName, FSubsonicEvent>& FSubsonicEventCollectionDefinition::GetEvents() const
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
#if WITH_EDITORONLY_DATA
		return GET_MEMBER_NAME_CHECKED(FSubsonicEventCollectionDefinition, Parameters);
#else
		return { };
#endif // !WITH_EDITORONLY_DATA

	}

	TMap<FName, FSubsonicEvent>& FSubsonicEventCollectionDefinition::GetMutableEvents()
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
		TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicEventCollectionDefinition::BuildEffectiveAncestors);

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

	const FSubsonicEvent* FSubsonicEventCollectionDefinition::FindEffectiveEvent(FName EventName) const
	{
		if (const FSubsonicEvent* LocalEvent = FindEvent(EventName))
		{
			return LocalEvent;
		}

		for (const FSubsonicEventCollectionDefinition* Ancestor : GetEffectiveAncestors())
		{
			if (const FSubsonicEvent* InheritedEvent = Ancestor->FindEvent(EventName))
			{
				return InheritedEvent;
			}
		}

		return nullptr;
	}

	void FSubsonicEventCollectionDefinition::ForEachAudioHandle(const UScriptStruct& HandleType, TFunctionRef<void(FName, const FDataStoreHandle&, bool)> Func) const
	{
		TSet<FName> VisitedNames;
		auto VisitStore = [&HandleType, &Func, &VisitedNames](const FSubsonicParameterStore& Store, bool bIsInherited)
		{
			const FInstancedPropertyBag& Bag = Store.GetConstParameters();
			const UPropertyBag* BagStruct = Bag.GetPropertyBagStruct();
			const uint8* BagMemory = Bag.GetValue().GetMemory();
			if (!BagStruct || !BagMemory)
			{
				return;
			}

			for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
			{
				bool bAlreadyVisited = false;
				VisitedNames.Add(Desc.Name, &bAlreadyVisited);
				if (bAlreadyVisited || !Desc.CachedProperty || DataStoreNames::GetAudioHandleType(Desc) != &HandleType)
				{
					continue;
				}

				Func(Desc.Name, *Desc.CachedProperty->ContainerPtrToValuePtr<const FDataStoreHandle>(BagMemory), bIsInherited);
			}
		};

		VisitStore(Parameters, false /* bIsInherited */);
		for (const FSubsonicEventCollectionDefinition* Ancestor : GetEffectiveAncestors())
		{
			VisitStore(Ancestor->Parameters, true /* bIsInherited */);
		}
	}

	void FSubsonicEventCollectionDefinition::FlattenInheritedContentForRuntime()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicEventCollectionDefinition::FlattenInheritedContentForRuntime);
		LLM_SCOPE_BYTAG(Audio_Subsonic);

		TArray<const FSubsonicEventCollectionDefinition*> Ancestors;
		BuildEffectiveAncestors(Ancestors);

		for (const FSubsonicEventCollectionDefinition* Ancestor : Ancestors)
		{
			// Events: duplicate any inherited event not already present locally. Iteration is depth-first
			// leftmost-first, so the first occurrence of a name wins; a name already in local Events is
			// an override and is left untouched.
			for (const TPair<FName, FSubsonicEvent>& AncestorEvent : Ancestor->GetEvents())
			{
				if (!Events.Contains(AncestorEvent.Key))
				{
					Events.Add(AncestorEvent.Key, CollectionUtilities::DuplicateEvent(AncestorEvent.Value));
				}
			}

			// Collection parameters: copy any inherited parameter not already present locally. A cook already
			// stripped from the ancestor's runtime bag the parameters it does not keep, so the folded set holds
			// the Public parameters and the audio handles (see FSubsonicParameterStore::IsKeptByCook).
			const FInstancedPropertyBag& AncestorBag = Ancestor->GetParameters().GetConstParameters();
			if (const UPropertyBag* BagStruct = AncestorBag.GetPropertyBagStruct())
			{
				for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
				{
					if (!Parameters.HasParameter(Desc.Name))
					{
						CollectionUtilities::CopyParameterInto(Parameters, Ancestor->GetParameters(), Desc.Name);
#if WITH_EDITORONLY_DATA
						// The folded parameter keeps its access, so an editor read of a flattened collection passes over
						// only what a cooked build would have stripped.
						Parameters.SetMemberAccess(Desc.Name, Ancestor->GetParameters().GetMemberAccess(Desc.Name));
#endif // WITH_EDITORONLY_DATA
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
		// What the collection's actions observe can change (see FSubsonicExecutor::MarkCollectionsEdited).
		FSubsonicExecutor::MarkCollectionsEdited();

		if (Reference)
		{
			CollectionReferences.Add(MoveTemp(Reference));
		}
	}

	bool FSubsonicEventCollectionDefinition::RemoveReferencedCollectionById(uint32 ReferencedCollectionId)
	{
		// What the collection's actions observe can change (see FSubsonicExecutor::MarkCollectionsEdited).
		FSubsonicExecutor::MarkCollectionsEdited();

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

	UObject* FSubsonicEventCollectionDefinition::FindEffectiveEventSourceObject(FName EventName) const
	{
		// Depth-first leftmost walk over the reference graph: the first reference object whose local
		// Events defines the name is the authoring source; otherwise descend into that reference's own
		// references. Mirrors the resolution order of FindEffectiveEvent / GetEffectiveAncestors, but
		// yields the owning UObject so the editor can bind property handles into it.
		UObject* SourceObject = nullptr;
		IterateReferencedCollectionObjects([&SourceObject, &EventName](UObject& ReferenceObject)
		{
			if (SourceObject)
			{
				return;
			}

			if (const ISubsonicEventCollectionCore* ReferenceInterface = Cast<ISubsonicEventCollectionCore>(&ReferenceObject))
			{
				const FSubsonicEventCollectionDefinition& ReferenceDefinition = ReferenceInterface->GetDefinition();
				if (ReferenceDefinition.FindEvent(EventName))
				{
					SourceObject = &ReferenceObject;
				}
				else if (UObject* DeeperSource = ReferenceDefinition.FindEffectiveEventSourceObject(EventName))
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
	bool FSubsonicEventCollectionDefinition::GetAutoAudition(FName EventName) const
	{
		if (const FSubsonicEvent* Event = FindEffectiveEvent(EventName))
		{
			if (Event->GetAccess() != ESubsonicMemberAccess::Public)
			{
				return false;
			}
		}

		for (const FSubsonicEditorEventMetadata& Entry : EventMetadata)
		{
			if (Entry.EventName == EventName)
			{
				return Entry.bAutoAudition;
			}
		}

		return false;
	}

	void FSubsonicEventCollectionDefinition::SetAutoAudition(FName EventName, bool bInAutoAudition)
	{
		for (int32 Index = 0; Index < EventMetadata.Num(); ++Index)
		{
			if (EventMetadata[Index].EventName == EventName)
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
			NewEntry.EventName = EventName;
			NewEntry.bAutoAudition = true;
			EventMetadata.Add(MoveTemp(NewEntry));
		}
	}

	const FSubsonicBrowserPreviewSettings& FSubsonicEventCollectionDefinition::GetBrowserPreviewSettings() const
	{
		return BrowserPreviewSettings;
	}

	void FSubsonicEventCollectionDefinition::SetBrowserPreviewSettings(const FSubsonicBrowserPreviewSettings& InSettings)
	{
		BrowserPreviewSettings = InSettings;
		BrowserPreviewSettings.Timeout = FMath::Max(0.0f, BrowserPreviewSettings.Timeout);
	}

	bool FSubsonicEventCollectionDefinition::CanBrowserPreviewEvent(FName EventName) const
	{
		const FSubsonicEvent* Event = EventName.IsNone() ? nullptr : FindEffectiveEvent(EventName);
		return Event && Event->GetAccess() == ESubsonicMemberAccess::Public;
	}

	bool FSubsonicEventCollectionDefinition::ClearStaleBrowserPreviewEvent()
	{
		if (BrowserPreviewSettings.EventName.IsNone() || CanBrowserPreviewEvent(BrowserPreviewSettings.EventName))
		{
			return false;
		}

		BrowserPreviewSettings.EventName = NAME_None;
		return true;
	}

	void FSubsonicEventCollectionDefinition::ForEachEffectiveEvent(TFunctionRef<void(FName, const FSubsonicEvent&, bool, const FEventCollectionAncestorMetadata&)> Func) const
	{
		TSet<FName> EmittedNames;

		for (const TPair<FName, FSubsonicEvent>& LocalEvent : Events)
		{
			EmittedNames.Add(LocalEvent.Key);
			const FEventCollectionAncestorMetadata Source { .CollectionId = GetCollectionId() };
			Func(LocalEvent.Key, LocalEvent.Value, /*bIsInherited=*/false, Source);
		}

		for (const FSubsonicEventCollectionDefinition* Ancestor : GetEffectiveAncestors())
		{
			for (const TPair<FName, FSubsonicEvent>& AncestorEvent : Ancestor->GetEvents())
			{
				bool bAlreadyEmitted = false;
				EmittedNames.Add(AncestorEvent.Key, &bAlreadyEmitted);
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

	void FSubsonicEventCollectionDefinition::ForEachEffectiveEventParameter(FName EventName, TFunctionRef<void(const FPropertyBagPropertyDesc&, ESubsonicMemberAccess, bool, const FEventCollectionAncestorMetadata&)> Func) const
	{
		const FSubsonicEvent* Event = FindEffectiveEvent(EventName);
		if (!Event)
		{
			return;
		}

		const bool bIsInherited = !Events.Contains(EventName);
		uint32 SourceCollectionId = GetCollectionId();
		if (bIsInherited)
		{
			for (const FSubsonicEventCollectionDefinition* Ancestor : GetEffectiveAncestors())
			{
				if (Ancestor->FindEvent(EventName))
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
		// What the collection's actions observe can change (see FSubsonicExecutor::MarkCollectionsEdited).
		FSubsonicExecutor::MarkCollectionsEdited();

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
		// What the collection's actions observe can change (see FSubsonicExecutor::MarkCollectionsEdited).
		FSubsonicExecutor::MarkCollectionsEdited();

		if (InHandle.Collection.CollectionId == CollectionId && Events.Remove(InHandle.EventName) > 0)
		{
			// Removing an override leaves the inherited event under the name, which the preview may still play.
			ClearStaleBrowserPreviewEvent();
			return true;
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
