// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicValidation.h"

#if WITH_EDITOR

#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicCollectionUtilities.h"
#include "SubsonicDataStoreHandle.h"
#include "SubsonicEventCollection.h"
#include "SubsonicParameterStore.h"
#include "Templates/Function.h"
#include "UObject/Class.h"

#define LOCTEXT_NAMESPACE "SubsonicValidation"

namespace UE::Subsonic::Core::Validation
{
	const FName NamespaceProducerId("CollectionNamespace");
	const FName AudioHandleProducerId("AudioHandle");
	const FName StaleBindingProducerId("StaleBinding");

	namespace ValidationPrivate
	{
		// Errors for each handle member Action shows that is unset or whose name an entry of another type holds.
		void ValidateNames(const FSubsonicEventCollectionDefinition& Definition, const UScriptStruct& ActionStruct, const FSubsonicEventActionBase& Action, TArray<FSubsonicDataValidationContext>& OutValidationContext)
		{
			for (const DataStoreNames::FAudioHandleSlot& Slot : DataStoreNames::FindUsedAudioHandleSlots(ActionStruct, Action))
			{
				const FText TypeText = Slot.HandleType->GetDisplayNameText();
				const FName Name = Action.GetAudioHandleName(Slot.MemberPath);
				if (Name.IsNone())
				{
					OutValidationContext.Add(FSubsonicDataValidationContext
					{
						.Severity = ESeverity::Error,
						.Message = FText::Format(LOCTEXT("NoAudioHandle", "This action has no {0}, so it addresses nothing."), TypeText),
						.ProducerId = AudioHandleProducerId
					});
					continue;
				}

				const CollectionUtilities::FNameInUse Use = CollectionUtilities::FindParameterInUse(Definition, Name);
				if (Use.IsSet() && Use.HandleType != Slot.HandleType)
				{
					OutValidationContext.Add(FSubsonicDataValidationContext
					{
						.Severity = ESeverity::Error,
						.Message = FText::Format(LOCTEXT("AudioHandleTypeMismatch", "'{0}' is {1}, so this action can't use it as its {2}."), FText::FromName(Name), CollectionUtilities::DescribeNameInUse(Use), TypeText),
						.ProducerId = AudioHandleProducerId
					});
				}
			}
		}

		// Stamps the owning event name (and, optionally, the action index) onto every finding added
		// since FirstIndex, so individual action overrides do not have to know their row context.
		void StampFindings(TArray<FSubsonicDataValidationContext>& OutValidationContext, int32 FirstIndex, FName EventName, int32 ActionIndex)
		{
			for (int32 Index = FirstIndex; Index < OutValidationContext.Num(); ++Index)
			{
				if (OutValidationContext[Index].EventName.IsNone())
				{
					OutValidationContext[Index].EventName = EventName;
				}
				if (ActionIndex != INDEX_NONE && OutValidationContext[Index].ActionIndex == INDEX_NONE)
				{
					OutValidationContext[Index].ActionIndex = ActionIndex;
				}
			}
		}

		// Calls Func for each parameter of Store a cook strips: one that is not Public, nor an audio handle, which a cook keeps
		// whatever its access (see FSubsonicParameterStore::IsKeptByCook).
		void ForEachPrivateParameter(const FSubsonicParameterStore& Store, TFunctionRef<void(const FPropertyBagPropertyDesc&)> Func)
		{
			if (const UPropertyBag* Bag = Store.GetConstParameters().GetPropertyBagStruct())
			{
				for (const FPropertyBagPropertyDesc& Desc : Bag->GetPropertyDescs())
				{
					if (Desc.CachedProperty && !Store.IsKeptByCook(Desc.Name))
					{
						Func(Desc);
					}
				}
			}
		}

		// Whether Path still resolves to a property of the action ActionHandle names. Looked up by event name and index, as
		// the handle's collection is unset here.
		bool DoesBindingPathResolve(const FSubsonicEventCollectionDefinition& Definition, const FActionHandle& ActionHandle, FName Path)
		{
			const FSubsonicEvent* Event = Definition.FindEvent(ActionHandle.Event.EventName);
			if (!Event || !Event->GetActionCollection().IsValidIndex(ActionHandle.Index))
			{
				return false;
			}

			const TInstancedStruct<FSubsonicEventActionBase>& Action = Event->GetActionCollection()[ActionHandle.Index].GetAction();
			const FSubsonicEventActionBase* ActionBase = Action.GetPtr();
			const UScriptStruct* ActionStruct = Action.GetScriptStruct();
			if (!ActionBase || !ActionStruct)
			{
				return false;
			}

			const BindingUtils::FResolvedActionProperty Resolved = BindingUtils::ResolvePropertyByPath(ActionBase, ActionStruct, Path);
			return Resolved.Property != nullptr;
		}

		// Warns of each binding that does nothing: its path no longer resolves, or no parameter of its name can drive it, such
		// as one a removed parent's parameter fed. The next edit or reload removes it (see RemoveStaleBindings).
		void AddStaleBindingFindings(const FSubsonicEventCollectionDefinition& Definition, TArray<FSubsonicDataValidationContext>& OutValidationContext)
		{
			const BindingUtils::FStaleBindingsMap StaleBindings = BindingUtils::FindStaleBindings(Definition, FCollectionHandle());
			for (const TPair<FName, TArray<BindingUtils::FStalePropertyHandle>>& Pair : StaleBindings)
			{
				for (const BindingUtils::FStalePropertyHandle& Entry : Pair.Value)
				{
					const bool bPathResolves = DoesBindingPathResolve(Definition, Entry.Action, Entry.Property);
					const FText Message = bPathResolves
						? FText::Format(LOCTEXT("StaleBindingUndriven", "'{0}' is bound to parameter '{1}', but no parameter of this event, this collection or its parents can drive it. The binding is removed on the next edit or reload."),
							FText::FromName(Entry.Property), FText::FromName(Pair.Key))
						: FText::Format(LOCTEXT("StaleBindingUnresolved", "'{0}' no longer exists on this action, so its binding to parameter '{1}' does nothing. The binding is removed on the next edit or reload."),
							FText::FromName(Entry.Property), FText::FromName(Pair.Key));
					OutValidationContext.Add(FSubsonicDataValidationContext
					{
						.Severity = ESeverity::Warning,
						.Message = Message,
						.ProducerId = StaleBindingProducerId,
						.EventName = Entry.Action.Event.EventName,
						.ParameterName = Pair.Key,
						.ActionIndex = Entry.Action.Index
					});
				}
			}
		}

		// Warns of each Private parameter of Definition that an inherited Public one of its name replaces: the parameter
		// BindingUtils::FindBindingSource names for a property of the Private one's own type lives in an ancestor, so a
		// binding to it plays that Public one, in the editor as in a cooked build, and its own value has no effect. A
		// Public one of a type that cannot drive it leaves it the binding's constant, so that one is not reported. An
		// event's own Private parameter is never replaced, as a binding reads the event's own parameter first.
		void AddOverriddenPrivateParameterFindings(const FSubsonicEventCollectionDefinition& Definition, TArray<FSubsonicDataValidationContext>& OutValidationContext)
		{
			const FSubsonicParameterStore& CollectionParameters = Definition.GetParameters();
			ForEachPrivateParameter(CollectionParameters, [&Definition, &CollectionParameters, &OutValidationContext](const FPropertyBagPropertyDesc& Desc)
			{
				const BindingUtils::FBindingSource Source = BindingUtils::FindBindingSource(Definition, nullptr, Desc.Name, *Desc.CachedProperty);
				if (Source.Store && Source.Store != &CollectionParameters)
				{
					OutValidationContext.Add(FSubsonicDataValidationContext
					{
						.Severity = ESeverity::Warning,
						.Message = FText::Format(LOCTEXT("PrivateParameterOverridden", "Private parameter '{0}' has no effect: a binding to it plays the Public '{0}' of an inherited collection. Make it Public to override that one, or rename it."), FText::FromName(Desc.Name)),
						.ProducerId = "PrivateParameterOverridden",
						.ParameterName = Desc.Name
					});
				}
			});
		}
	} // namespace ValidationPrivate

	void ValidateDefinition(const FSubsonicEventCollectionDefinition& Definition, const FPassContext& Context, TArray<FSubsonicDataValidationContext>& OutValidationContext)
	{
		for (const TPair<FName, FSubsonicEvent>& EventPair : Definition.GetEvents())
		{
			const FName EventName = EventPair.Key;
			const FSubsonicEvent& Event = EventPair.Value;

			// Built-in: an event's name is its identity (and map key); an empty name is malformed.
			if (EventName.IsNone())
			{
				OutValidationContext.Add(FSubsonicDataValidationContext
				{
					.Severity = ESeverity::Error,
					.Message = LOCTEXT("EmptyEventName", "Event has an empty name."),
					.ProducerId = "BuiltInEvent"
				});
			}

			// Each action self-validates through its editor-only IsDataValid override.
			const TArray<FSubsonicEventActionDefinition>& Actions = Event.GetActionCollection();
			for (int32 ActionIndex = 0; ActionIndex < Actions.Num(); ++ActionIndex)
			{
				const FSubsonicEventActionBase* ActionMemory = Actions[ActionIndex].GetAction().GetPtr();
				const UScriptStruct* ActionStruct = Actions[ActionIndex].GetAction().GetScriptStruct();
				if (ActionMemory == nullptr || ActionStruct == nullptr)
				{
					continue;
				}

				const int32 FirstIndex = OutValidationContext.Num();
				ValidationPrivate::ValidateNames(Definition, *ActionStruct, *ActionMemory, OutValidationContext);
				ActionMemory->IsDataValid(Definition, Event, ActionIndex, OutValidationContext);
				ValidationPrivate::StampFindings(OutValidationContext, FirstIndex, EventName, ActionIndex);
			}
		}

		ValidationPrivate::AddOverriddenPrivateParameterFindings(Definition, OutValidationContext);
		ValidationPrivate::AddStaleBindingFindings(Definition, OutValidationContext);
		CollectionUtilities::RunNamespaceChecks(Definition, OutValidationContext);

		if (Context.bCheckInheritance)
		{
			CollectionUtilities::RunInheritanceChecks(Definition, OutValidationContext);
		}
	}
} // namespace UE::Subsonic::Core::Validation

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITOR
