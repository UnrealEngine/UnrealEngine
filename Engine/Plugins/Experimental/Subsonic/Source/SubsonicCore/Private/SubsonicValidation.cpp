// Copyright Epic Games, Inc. All Rights Reserved.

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

		// Calls Func for each parameter of Store that is not Public.
		void ForEachPrivateParameter(const FSubsonicParameterStore& Store, TFunctionRef<void(const FPropertyBagPropertyDesc&)> Func)
		{
			if (const UPropertyBag* Bag = Store.GetConstParameters().GetPropertyBagStruct())
			{
				for (const FPropertyBagPropertyDesc& Desc : Bag->GetPropertyDescs())
				{
					if (Desc.CachedProperty && Store.GetMemberAccess(Desc.Name) != ESubsonicMemberAccess::Public)
					{
						Func(Desc);
					}
				}
			}
		}

		// Warns of each Private parameter of Definition and of its local events that a Public one of its name replaces: the
		// parameter BindingUtils::FindBindingSource names for a property of the Private one's own type lives elsewhere, so
		// a binding to it plays that Public one, in the editor as in a cooked build, and its own value has no effect. A
		// Public one of a type that cannot drive it leaves it the binding's constant, so that one is not reported.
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

			for (const TPair<FName, FSubsonicEvent>& EventPair : Definition.GetEvents())
			{
				const FSubsonicParameterStore& EventParameters = EventPair.Value.GetParameters();
				ForEachPrivateParameter(EventParameters, [&Definition, &EventPair, &EventParameters, &CollectionParameters, &OutValidationContext](const FPropertyBagPropertyDesc& Desc)
				{
					const BindingUtils::FBindingSource Source = BindingUtils::FindBindingSource(Definition, &EventPair.Value, Desc.Name, *Desc.CachedProperty);
					if (Source.Store && Source.Store != &EventParameters)
					{
						const FText Owner = Source.Store == &CollectionParameters
							? LOCTEXT("OverridingCollection", "the collection")
							: LOCTEXT("OverridingAncestor", "an inherited collection");
						OutValidationContext.Add(FSubsonicDataValidationContext
						{
							.Severity = ESeverity::Warning,
							.Message = FText::Format(LOCTEXT("PrivateEventParameterOverridden", "Private event parameter '{0}' has no effect: a binding to it plays the Public '{0}' of {1}. Make it Public to keep it for this event, or rename it."), FText::FromName(Desc.Name), Owner),
							.ProducerId = "PrivateParameterOverridden",
							.EventName = EventPair.Key,
							.ParameterName = Desc.Name
						});
					}
				});
			}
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
		CollectionUtilities::RunNamespaceChecks(Definition, OutValidationContext);

		if (Context.bCheckInheritance)
		{
			CollectionUtilities::RunInheritanceChecks(Definition, OutValidationContext);
		}
	}
} // namespace UE::Subsonic::Core::Validation

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITOR
