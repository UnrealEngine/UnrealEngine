// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicExecutor.h"

#include "Algo/AllOf.h"
#include "Containers/Set.h"
#include "HAL/IConsoleManager.h"
#include "ISubsonicEventRegistry.h"
#include "Misc/Optional.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SubsonicCollectionUtilities.h"
#include "SubsonicCoreLog.h"
#include "SubsonicDataStoreHandle.h"
#include "SubsonicEventCollection.h"
#include "SubsonicHandles.h"
#include "SubsonicMemory.h"
#include "SubsonicParameterStore.h"
#include "StructUtils/StructView.h"
#include "UObject/UnrealType.h"


namespace UE::Subsonic::Core
{
	namespace ExecutorPrivate
	{
		constexpr uint32 InvalidId = static_cast<uint32>(INDEX_NONE);
		Audio::FDeviceId InvalidDeviceId = static_cast<Audio::FDeviceId>(INDEX_NONE);

		bool bTraceEventNames = false;
		FAutoConsoleVariableRef CVarTraceEventNames(
			TEXT("au.Subsonic.TraceEventNames"),
			bTraceEventNames,
			TEXT("Adds a CPU trace scope named \"Subsonic Event: <name>\" to each ExecuteEvent call. Dynamic names cost more per call."),
			ECVF_Default);

		// Whether both bags hold Name as properties of one exact type, compatible both ways, with identical values. A type that
		// is only compatible one way, as an object property of a narrower class, can let a binding read the value it could not.
		bool HasSameValue(const FInstancedPropertyBag& BagA, const FInstancedPropertyBag& BagB, FName Name)
		{
			const UPropertyBag* StructA = BagA.GetPropertyBagStruct();
			const UPropertyBag* StructB = BagB.GetPropertyBagStruct();
			const FPropertyBagPropertyDesc* DescA = StructA ? StructA->FindPropertyDescByName(Name) : nullptr;
			const FPropertyBagPropertyDesc* DescB = StructB ? StructB->FindPropertyDescByName(Name) : nullptr;
			if (!DescA || !DescB || !DescA->CachedProperty || !DescB->CachedProperty || !DescA->CompatibleType(*DescB) || !DescB->CompatibleType(*DescA))
			{
				return false;
			}

			return DescA->CachedProperty->Identical(
				DescA->CachedProperty->ContainerPtrToValuePtr<void>(BagA.GetValue().GetMemory()),
				DescB->CachedProperty->ContainerPtrToValuePtr<void>(BagB.GetValue().GetMemory()));
		}

#if WITH_EDITOR
		// The revision of collection edits an observed-binding table is gathered at (see FSubsonicExecutor::MarkCollectionsEdited),
		// bumped by each edit that can change what actions observe. Game thread only. A cooked build has no such edit, so it
		// keeps no revision and gathers each table once.
		uint32 ObservedBindingsRevision = 0;
#endif // WITH_EDITOR

		using CollectionUtilities::HoldsPublicParameter;
		using CollectionUtilities::HoldsPublicCollectionParameter;

		// Removes from Store each parameter IsWritable refuses, warning once for each name, since script writes only the
		// parameters the Blueprint nodes offer: a Private parameter is a constant of authoring, which no script writes.
		// Returns whether it removed any.
		bool RemoveUnwritableParameters(FSubsonicParameterStore& Store, const TCHAR* WriteKind, TFunctionRef<bool(FName)> IsWritable)
		{
			const UPropertyBag* BagStruct = Store.GetConstParameters().GetPropertyBagStruct();
			if (!BagStruct)
			{
				return false;
			}

			TArray<FName, TInlineAllocator<4>> RemovedNames;
			for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
			{
				if (!IsWritable(Desc.Name))
				{
					RemovedNames.Add(Desc.Name);
				}
			}

			static TSet<FName> WarnedNames;
			for (const FName Name : RemovedNames)
			{
				Store.RemoveParameter(Name);
				bool bWasWarned = false;
				WarnedNames.Add(Name, &bWasWarned);
				UE_CLOGF(!bWasWarned, LogSubsonic, Warning, "Dropped '%ls' from %ls: it is no Public parameter there, and script writes only those.",
					*Name.ToString(), WriteKind);
			}
			return !RemovedNames.IsEmpty();
		}
	} // namespace ExecutorPrivate

	FSubsonicExecutor::FSubsonicExecutor(FPrivateToken)
		: DeviceId(ExecutorPrivate::InvalidDeviceId)
	{
	}

	FSubsonicExecutor::~FSubsonicExecutor()
	{
		Unregister();
	}

	TSharedRef<FSubsonicExecutor> FSubsonicExecutor::Create(Audio::FDeviceId InDeviceId, FSubsonicExecutor::FCollectionAccessorPtr&& CollectionPtr, UObject* Parent)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicExecutor::Create);
		LLM_SCOPE_BYTAG(Audio_Subsonic);

		static uint32 MaxExecutorId = ExecutorPrivate::InvalidId;
		TSharedRef<FSubsonicExecutor> NewExecutor = MakeShared<FSubsonicExecutor>(FPrivateToken{});
		NewExecutor->CollectionAccessor = MoveTemp(CollectionPtr);
		NewExecutor->ExecutorId = ++MaxExecutorId;
		NewExecutor->DeviceId = InDeviceId;
		NewExecutor->Register();
		NewExecutor->Parent = TWeakObjectPtr<UObject>(Parent);
		return NewExecutor;
	}

	UObject* FSubsonicExecutor::GetParent() const
	{
		return Parent.Get();
	}

	const FSubsonicEventCollectionDefinition* FSubsonicExecutor::GetCollection() const
	{
		if (CollectionAccessor.IsValid())
		{
			return CollectionAccessor->GetDefinition();
		}

		return nullptr;
	}

	FCollectionHandle FSubsonicExecutor::GetCollectionHandle() const
	{
		if (CollectionAccessor.IsValid())
		{
			return CollectionAccessor->GetHandle();
		}

		return FCollectionHandle();
	}

	Audio::FDeviceId FSubsonicExecutor::GetDeviceId() const
	{
		return DeviceId;
	}

	uint32 FSubsonicExecutor::GetId() const
	{
		return ExecutorId;
	}

	bool FSubsonicExecutor::ExecuteEvent(FName EventName, const FSubsonicParameterStore& InParameters) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicExecutor::ExecuteEvent);
#if CPUPROFILERTRACE_ENABLED
		// Prefixed so Insights doesn't merge it with other timers of the same name.
		const bool bTraceEventName = ExecutorPrivate::bTraceEventNames && UE_TRACE_CHANNELEXPR_IS_ENABLED(CpuChannel);
		TStringBuilder<128> EventScopeName;
		if (bTraceEventName)
		{
			EventScopeName << TEXT("Subsonic Event: ") << EventName;
		}
		TRACE_CPUPROFILER_EVENT_SCOPE_TEXT_CONDITIONAL(*EventScopeName, bTraceEventName);
#endif // CPUPROFILERTRACE_ENABLED
		LLM_SCOPE_BYTAG(Audio_Subsonic);

		if (CollectionAccessor.IsValid())
		{
			if (const FSubsonicEventCollectionDefinition* Definition = CollectionAccessor->GetDefinition())
			{
				// Editor builds resolve across the effective set so inherited events dispatch through a
				// child executor. Cooked builds folded inherited content into local storage at PostLoad,
				// so FindEvent on the local storage is complete (and avoids the effective-view machinery).
#if WITH_EDITOR
				const FSubsonicEvent* Event = Definition->FindEffectiveEvent(EventName);
#else // !WITH_EDITOR
				const FSubsonicEvent* Event = Definition->FindEvent(EventName);
#endif // WITH_EDITOR
				if (Event != nullptr)
				{
					if (Event->GetAccess() == ESubsonicMemberAccess::Public)
					{
						const FCollectionHandle& CollectionHandle = CollectionAccessor->GetHandle();
						const FEventHandle EventHandle{ .Collection = CollectionHandle, .EventName = EventName };

						// An execution takes only its event's Public parameters, the ones Execute Subsonic Event offers, so
						// no script passes a value for a Private parameter, which is a constant of authoring. The store is
						// copied only when it holds another.
						const auto IsEventParameter = [Event](const FName Name)
						{
							return ExecutorPrivate::HoldsPublicParameter(Event->Parameters, Name);
						};
						const UPropertyBag* InBagStruct = InParameters.GetConstParameters().GetPropertyBagStruct();
						const bool bHoldsOthers = InBagStruct && !Algo::AllOf(InBagStruct->GetPropertyDescs(), [&IsEventParameter](const FPropertyBagPropertyDesc& Desc)
						{
							return IsEventParameter(Desc.Name);
						});
						TOptional<FSubsonicParameterStore> EventParameters;
						if (bHoldsOthers)
						{
							EventParameters.Emplace(InParameters);
							ExecutorPrivate::RemoveUnwritableParameters(EventParameters.GetValue(), *FString::Printf(TEXT("the parameters of event '%s'"), *EventName.ToString()), IsEventParameter);
						}

						ISubsonicEventRegistry& Registry = ISubsonicEventRegistry::GetChecked();
						Registry.OnEventPreExecute(*this, EventHandle);
						// Pass the trigger-time argument (not the executor's `Parameters` member, which
						// would otherwise win the unqualified-name lookup here). FSubsonicEvent::Execute
						// performs the asset/executor/trigger-time overlay.
						Event->Execute(*this, EventHandle, EventParameters.IsSet() ? EventParameters.GetValue() : InParameters);
						Registry.OnEventPostExecute(*this, EventHandle);
						return true;
					}
				}

#if !NO_LOGGING
				const FString CollectionString =
#if WITH_EDITORONLY_DATA
					FString::Printf(TEXT(" in collection '%s'"), *CollectionAccessor->GetHandle().CollectionName.ToString());
#else // !WITH_EDITORONLY_DATA
					TEXT("");
#endif // !WITH_EDITORONLY_DATA

				UE_LOGF(LogSubsonic, Warning, "Failed to execute event '%ls'%ls: Event not found or accessible (not public).", *EventName.ToString(), *CollectionString);
#endif // !NO_LOGGING
			}
		}

		return false;
	}

	uint32 FSubsonicExecutor::GetInvalidId()
	{
		return ExecutorPrivate::InvalidId;
	}

	bool FSubsonicExecutor::IsValid() const
	{
		return ExecutorId != ExecutorPrivate::InvalidId;
	}

	void FSubsonicExecutor::Register()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicExecutor::Register);

		ISubsonicEventRegistry::GetChecked().OnExecutorRegistered(*this);
	}

	void FSubsonicExecutor::Unregister()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicExecutor::Unregister);

		// An executor that is still referenced at engine exit outlives the registry, and then there is nothing to unregister from.
		ISubsonicEventRegistry* Registry = ISubsonicEventRegistry::Get();
		if (IsValid() && Registry)
		{
			Registry->OnExecutorUnregistered(*this);
		}

		CollectionAccessor.Reset();
		ExecutorId = ExecutorPrivate::InvalidId;
	}

	void FSubsonicExecutor::ClearParameter(FName SanitizedBagName)
	{
		// If an observed parameter goes, then the collection's value applies again. A name the store does not hold changes
		// nothing, so the bag keeps its layout.
		if (!Parameters.FindPropertyDescByName(SanitizedBagName))
		{
			return;
		}

		const bool bIsObserved = GetObservedBindings().Contains(SanitizedBagName);
		Parameters.RemoveParameter(SanitizedBagName);
		if (bIsObserved)
		{
			NotifyBoundValuesChanged(GetObservedBindings(), MakeConstArrayView(&SanitizedBagName, 1));
		}
	}

	void FSubsonicExecutor::ClearParameters()
	{
		// Each observed parameter the store held gives way to the collection's value.
		TArray<FName, TInlineAllocator<8>> ChangedNames;
		const FObservedBindingMap& Observed = GetObservedBindings();
		if (const UPropertyBag* BagStruct = Observed.IsEmpty() ? nullptr : Parameters.GetConstParameters().GetPropertyBagStruct())
		{
			for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
			{
				if (Observed.Contains(Desc.Name))
				{
					ChangedNames.Add(Desc.Name);
				}
			}
		}

		Parameters.Reset();
		if (!ChangedNames.IsEmpty())
		{
			NotifyBoundValuesChanged(Observed, ChangedNames);
		}
	}

	void FSubsonicExecutor::SetParameters(FSubsonicParameterStore NewParameters, ESubsonicParameterSetMode Mode)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicExecutor::SetParameters);
		LLM_SCOPE_BYTAG(Audio_Subsonic);

		using namespace ExecutorPrivate;

		// Script writes only the collection's Public parameters, the ones Set Collection Parameters offers, so no write reaches
		// a binding on a Private parameter, which is a constant of authoring, an event's or the collection's.
		if (const FSubsonicEventCollectionDefinition* Definition = GetCollection())
		{
			RemoveUnwritableParameters(NewParameters, TEXT("a write of executor parameters"), [Definition](const FName Name)
			{
				return HoldsPublicCollectionParameter(*Definition, Name);
			});
		}

		// The observed parameters whose values the set changes. A set of the value a parameter holds already changes nothing,
		// as when script sets a value each frame, and nothing is compared while no action observes a binding.
		TArray<FName, TInlineAllocator<8>> ChangedNames;
		const FObservedBindingMap& Observed = GetObservedBindings();
		if (!Observed.IsEmpty())
		{
			const FInstancedPropertyBag& OldBag = Parameters.GetConstParameters();
			const FInstancedPropertyBag& NewBag = NewParameters.GetConstParameters();
			if (const UPropertyBag* NewStruct = NewBag.GetPropertyBagStruct())
			{
				for (const FPropertyBagPropertyDesc& Desc : NewStruct->GetPropertyDescs())
				{
					if (Observed.Contains(Desc.Name) && !HasSameValue(OldBag, NewBag, Desc.Name))
					{
						ChangedNames.Add(Desc.Name);
					}
				}
			}

			// A replace also drops what the new store leaves out, which the collection's value then replaces.
			const UPropertyBag* OldStruct = OldBag.GetPropertyBagStruct();
			if (Mode == ESubsonicParameterSetMode::Replace && OldStruct)
			{
				for (const FPropertyBagPropertyDesc& Desc : OldStruct->GetPropertyDescs())
				{
					if (Observed.Contains(Desc.Name) && !NewParameters.FindPropertyDescByName(Desc.Name))
					{
						ChangedNames.Add(Desc.Name);
					}
				}
			}
		}

		if (Mode == ESubsonicParameterSetMode::Replace)
		{
			// Steal the incoming store rather than clearing and re-copying into the existing bag.
			Parameters = MoveTemp(NewParameters);
		}
		else
		{
			Parameters.MergeFrom(NewParameters);
		}

		if (!ChangedNames.IsEmpty())
		{
			NotifyBoundValuesChanged(Observed, ChangedNames);
		}
	}

	void FSubsonicExecutor::GatherObservedBindings(FObservedBindingMap& OutBindings, bool bIncludePrivate) const
	{
		using namespace ExecutorPrivate;

		OutBindings.Reset();
		const FSubsonicEventCollectionDefinition* Definition = GetCollection();
		if (!Definition)
		{
			return;
		}

		// The collection's levels, its own and then its ancestors'. A cook folds the ancestors' Public parameters into the
		// collection's own store, and strips the Private ones.
		TArray<const FSubsonicParameterStore*, TInlineAllocator<8>> CollectionStores = { &Definition->GetParameters() };
		for (const FSubsonicEventCollectionDefinition* Ancestor : Definition->GetEffectiveAncestors())
		{
			CollectionStores.Add(&Ancestor->GetParameters());
		}

		// If a level holds the name Public, then script can set it, and a binding of the name reads it past any Private
		// one of the name, as a cooked build keeps only the Public ones.
		const auto IsObservedParameter = [&CollectionStores, bIncludePrivate](const FName Name)
		{
			for (const FSubsonicParameterStore* Store : CollectionStores)
			{
				if (bIncludePrivate ? Store->FindPropertyDescByName(Name) != nullptr : HoldsPublicParameter(*Store, Name))
				{
					return true;
				}
			}
			return false;
		};

		const FCollectionHandle CollectionHandle = GetCollectionHandle();
		const auto GatherEvent = [&OutBindings, &IsObservedParameter, &CollectionHandle](const FName EventName, const FSubsonicEvent& Event)
		{
			const TArray<FSubsonicEventActionDefinition>& Actions = Event.GetActionCollection();
			for (int32 Index = 0; Index < Actions.Num(); ++Index)
			{
				const FSubsonicEventActionBase* Action = Actions[Index].GetAction().GetPtr();
				if (!Action || !Actions[Index].IsEnabled())
				{
					continue;
				}

				for (const TPair<FName, FSubsonicEventActionBoundProperties>& Binding : Action->GetBindings())
				{
					if (!IsObservedParameter(Binding.Key))
					{
						continue;
					}

					// If the event holds the name, with a type that can drive the property, then the binding reads no
					// value the executor or the collection holds: each execution passes a Public one's value anew, and
					// a Private one is the constant seeding copied in. One that cannot drive the property the binding
					// reads past, as FindBindingSource does.
					const FPropertyBagPropertyDesc* EventDesc = Event.Parameters.FindPropertyDescByName(Binding.Key);
					const UScriptStruct* ActionStruct = Actions[Index].GetAction().GetScriptStruct();
					const FActionHandle ActionHandle{ .Event = FEventHandle{ .Collection = CollectionHandle, .EventName = EventName }, .Index = Index };
					for (const FName Path : Binding.Value.Properties)
					{
						if (EventDesc && EventDesc->CachedProperty)
						{
							const BindingUtils::FResolvedActionProperty Resolved = BindingUtils::ResolvePropertyByPath(Action, ActionStruct, Path);
							if (!Resolved.Property || BindingUtils::ArePropertiesBindingCompatible(EventDesc->CachedProperty, Resolved.Property))
							{
								continue;
							}
						}

						uint32 Key = 0;
						if (Action->ObservesBoundValue(Path, Key))
						{
							OutBindings.FindOrAdd(Binding.Key).Add(FObservedBinding{ .Action = ActionHandle, .PropertyPath = Path, .Key = Key });
						}
					}
				}
			}
		};

		// Inherited events run through the executor in the editor, as ExecuteEvent finds them; a cook folds them into the
		// collection's own.
#if WITH_EDITORONLY_DATA
		Definition->ForEachEffectiveEvent([&GatherEvent](FName EventName, const FSubsonicEvent& Event, bool /*bIsInherited*/, const FEventCollectionAncestorMetadata& /*Source*/)
		{
			GatherEvent(EventName, Event);
		});
#else // !WITH_EDITORONLY_DATA
		for (const TPair<FName, FSubsonicEvent>& EventPair : Definition->GetEvents())
		{
			GatherEvent(EventPair.Key, EventPair.Value);
		}
#endif // !WITH_EDITORONLY_DATA
	}

	struct FSubsonicExecutor::FSharedObservedBindings
	{
#if WITH_EDITOR
		uint32 Revision = 0;
#endif // WITH_EDITOR
		FObservedBindingMap Bindings;
	};

	const FSubsonicExecutor::FObservedBindingMap& FSubsonicExecutor::GetObservedBindings() const
	{
		static const FObservedBindingMap NoBindings;

		// If an edit may have changed what the collection's actions observe since a table was gathered, then the table is
		// gathered again. A cooked build has no such edit, so the first table stays.
		const auto IsCurrent = [](const FSharedObservedBindings& Table)
		{
#if WITH_EDITOR
			return Table.Revision == ExecutorPrivate::ObservedBindingsRevision;
#else
			return true;
#endif // WITH_EDITOR
		};

		if (ObservedBindings.IsValid() && IsCurrent(*ObservedBindings))
		{
			return ObservedBindings->Bindings;
		}

		const FSubsonicEventCollectionDefinition* Definition = GetCollection();
		if (!Definition)
		{
			ObservedBindings.Reset();
			return NoBindings;
		}

		// The collection's executors share one table, by its process-unique id, which no other collection takes. It goes with
		// the last executor that holds it, and each table gathered drops the entries of collections no executor holds.
		static TMap<uint32, TWeakPtr<const FSharedObservedBindings>> SharedByCollection;
		TSharedPtr<const FSharedObservedBindings> Shared = SharedByCollection.FindRef(Definition->GetCollectionId()).Pin();
		if (!Shared.IsValid() || !IsCurrent(*Shared))
		{
			const TSharedRef<FSharedObservedBindings> Gathered = MakeShared<FSharedObservedBindings>();
#if WITH_EDITOR
			Gathered->Revision = ExecutorPrivate::ObservedBindingsRevision;
#endif // WITH_EDITOR
			GatherObservedBindings(Gathered->Bindings, false /* bIncludePrivate */);
			for (auto It = SharedByCollection.CreateIterator(); It; ++It)
			{
				if (!It.Value().IsValid())
				{
					It.RemoveCurrent();
				}
			}
			SharedByCollection.Add(Definition->GetCollectionId(), Gathered);
			Shared = Gathered;
		}

		ObservedBindings = Shared;
		return ObservedBindings->Bindings;
	}

#if WITH_EDITOR
	void FSubsonicExecutor::NotifyCollectionParametersEdited(TConstArrayView<FName> EditedNames) const
	{
		if (EditedNames.IsEmpty())
		{
			return;
		}

		FObservedBindingMap EditedBindings;
		GatherObservedBindings(EditedBindings, true /* bIncludePrivate */);
		NotifyBoundValuesChanged(EditedBindings, EditedNames, true /* bReadsPrivateParameters */);
	}

	void FSubsonicExecutor::MarkCollectionsEdited()
	{
		++ExecutorPrivate::ObservedBindingsRevision;
	}
#endif // WITH_EDITOR

	void FSubsonicExecutor::NotifyBoundValuesChanged(const FObservedBindingMap& Bindings, TConstArrayView<FName> ChangedNames, const bool bReadsPrivateParameters) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSubsonicExecutor::NotifyBoundValuesChanged);

		const FSubsonicEventCollectionDefinition* Definition = GetCollection();
		if (ChangedNames.IsEmpty() || Bindings.IsEmpty() || !Definition)
		{
			return;
		}

		// Each action's changes, gathered so an action that reads several changed parameters hears of them once.
		using FActionChanges = TPair<FActionHandle, TArray<FObservedBindingChange, TInlineAllocator<4>>>;
		TArray<FActionChanges, TInlineAllocator<4>> ChangesByAction;
		for (const FName Name : ChangedNames)
		{
			const TArray<FObservedBinding>* NameBindings = Bindings.Find(Name);
			if (!NameBindings)
			{
				continue;
			}

			for (const FObservedBinding& Binding : *NameBindings)
			{
				FActionChanges* Entry = ChangesByAction.FindByPredicate([&Binding](const FActionChanges& Candidate)
				{
					return Candidate.Key == Binding.Action;
				});
				if (!Entry)
				{
					Entry = &ChangesByAction.Emplace_GetRef(Binding.Action, TArray<FObservedBindingChange, TInlineAllocator<4>>());
				}
				Entry->Value.Add(FObservedBindingChange{ .ParameterName = Name, .PropertyPath = Binding.PropertyPath, .Key = Binding.Key });
			}
		}

		if (ChangesByAction.IsEmpty())
		{
			return;
		}

		// The collection's levels as they now stand, as an execution reads them past the event's own parameters. Naming them as
		// the collection's stores has a read pass over their Private parameters, as a cooked build keeps none, which an edit of
		// one in the editor must not, since the edit is what the audition follows.
		FExecutorContext Context{ .ParameterStores = { &Parameters, &Definition->GetParameters() } };
		for (const FSubsonicEventCollectionDefinition* Ancestor : Definition->GetEffectiveAncestors())
		{
			Context.ParameterStores.Add(&Ancestor->GetParameters());
		}
#if WITH_EDITORONLY_DATA
		if (!bReadsPrivateParameters)
		{
			Context.CollectionStores.Append(Context.ParameterStores.GetData() + 1, Context.ParameterStores.Num() - 1);
		}
#endif // WITH_EDITORONLY_DATA

		for (const FActionChanges& ActionChanges : ChangesByAction)
		{
#if WITH_EDITOR
			const FSubsonicEvent* Event = Definition->FindEffectiveEvent(ActionChanges.Key.Event.EventName);
#else // !WITH_EDITOR
			const FSubsonicEvent* Event = Definition->FindEvent(ActionChanges.Key.Event.EventName);
#endif // !WITH_EDITOR
			const TArray<FSubsonicEventActionDefinition>* Actions = Event ? &Event->GetActionCollection() : nullptr;
			if (!Actions || !Actions->IsValidIndex(ActionChanges.Key.Index))
			{
				continue;
			}

			const FSubsonicEventActionDefinition& ActionDefinition = (*Actions)[ActionChanges.Key.Index];
			if (const FSubsonicEventActionBase* Action = ActionDefinition.IsEnabled() ? ActionDefinition.GetAction().GetPtr() : nullptr)
			{
				Context.ActionScriptStruct = ActionDefinition.GetAction().GetScriptStruct();
				Action->OnBoundValuesChanged(*this, ActionChanges.Key, Context, ActionChanges.Value);
			}
		}
	}

	const FSubsonicParameterStore& FSubsonicExecutor::GetParameters() const
	{
		return Parameters;
	}

	FString FSubsonicExecutor::ToString() const
	{
		return FString::Printf(TEXT("Id: %u, DeviceId: %u"), ExecutorId, DeviceId);
	}

	FExecutorContext::FBoundParameter FExecutorContext::FindBoundParameter(FName ParamName, TFunctionRef<bool(const FProperty&)> CanRead) const
	{
		for (const FSubsonicParameterStore* Store : ParameterStores)
		{
			if (!Store)
			{
				continue;
			}

			const FPropertyBagPropertyDesc* Desc = Store->FindPropertyDescByName(ParamName);
			if (!Desc || !Desc->CachedProperty)
			{
				continue;
			}

#if WITH_EDITORONLY_DATA
			const bool bIsCollectionStore = CollectionStores.Contains(Store);

			if ((Store == EventStore || bIsCollectionStore) && !Store->IsKeptByCook(ParamName))
			{
				// If the event's own parameter, which a cook strips, can drive the property, then the binding reads nothing, and the
				// value seeding copied in plays, since a cook moves the binding under the constant key (see FSubsonicEvent::MakeCookedCopy).
				if (Store == EventStore && CanRead(*Desc->CachedProperty))
				{
					return { };
				}

				// Else a cooked build strips it, so the read goes on to the next store: past an event's Private parameter that
				// cannot drive the property, as past a Public one, and past a Private parameter of the collection's levels,
				// to the value seeding copied into the bound property, or a Public parameter of the name in a later store.
				continue;
			}
#endif // WITH_EDITORONLY_DATA

			if (CanRead(*Desc->CachedProperty))
			{
				const FConstStructView BagView = Store->GetConstParameters().GetValue();
				return { .Property = Desc->CachedProperty, .ValueAddress = Desc->CachedProperty->ContainerPtrToValuePtr<const void>(BagView.GetMemory()) };
			}

#if WITH_EDITORONLY_DATA
			// The cooked collection's store keeps this one of the name, and no store follows it.
			if (bIsCollectionStore)
			{
				break;
			}
#endif // WITH_EDITORONLY_DATA
		}

		return { };
	}
} // namespace UE::Subsonic::Core
