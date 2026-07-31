// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicCollectionUtilities.h"

#include "StructUtils/PropertyBag.h"
#include "StructUtils/StructView.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicEventCollection.h"

#define LOCTEXT_NAMESPACE "SubsonicInheritance"

namespace UE::Subsonic::Core::CollectionUtilities
{
	FSubsonicEvent DuplicateEvent(const FSubsonicEvent& SourceEvent)
	{
		// FSubsonicEvent and all its members -- the parameter store, the action collection (whose
		// actions carry their own bindings), and the Access value -- have value semantics, so a
		// copy is a complete, independent deep duplicate.
		return SourceEvent;
	}

	void CopyParameterInto(FSubsonicParameterStore& OutStore, const FSubsonicParameterStore& SourceStore, FName SanitizedBagName)
	{
		const FPropertyBagPropertyDesc* Desc = SourceStore.FindPropertyDescByName(SanitizedBagName);
		if (Desc == nullptr || Desc->CachedProperty == nullptr)
		{
			return;
		}

		const FConstStructView BagView = SourceStore.GetConstParameters().GetValue();
		const uint8* BagMemory = BagView.GetMemory();
		if (BagMemory == nullptr)
		{
			return;
		}

		const void* SourceValueAddress = Desc->CachedProperty->ContainerPtrToValuePtr<const void>(BagMemory);
		OutStore.SetValue(SanitizedBagName, Desc->CachedProperty, SourceValueAddress, /*bSanitizeName=*/false);
	}

#if WITH_EDITOR
	FSubsonicEvent DuplicateEventForReuse(const FSubsonicEvent& SourceEvent)
	{
		FSubsonicEvent Instance = DuplicateEvent(SourceEvent);

		// Keep bindings to the event's own parameters; clear bindings to collection (or inherited
		// collection) parameters, which have no referent once the event moves to another collection.
		const FSubsonicParameterStore& EventParameters = Instance.GetParameters();

		for (FSubsonicEventActionDefinition& ActionDefinition : Instance.GetMutableActionCollection())
		{
			FSubsonicEventActionBase* ActionBase = ActionDefinition.GetMutableActionBase();
			if (ActionBase == nullptr)
			{
				continue;
			}

			// Snapshot the keys: clearing a binding mutates the map.
			TArray<FName> BoundParameterNames;
			ActionBase->GetBindings().GetKeys(BoundParameterNames);

			for (const FName BoundParameterName : BoundParameterNames)
			{
				if (EventParameters.FindPropertyDescByName(BoundParameterName) == nullptr)
				{
					ActionBase->RemoveAllPropertyBindingsToParameter(BoundParameterName);
				}
			}
		}

		return Instance;
	}

	bool AreParameterStoresSignatureCompatible(const FSubsonicParameterStore& A, const FSubsonicParameterStore& B)
	{
		auto NumParameters = [](const FSubsonicParameterStore& Store) -> int32
		{
			if (const UPropertyBag* BagStruct = Store.GetConstParameters().GetPropertyBagStruct())
			{
				return BagStruct->GetPropertyDescs().Num();
			}
			return 0;
		};

		// A removed (or added) parameter is a signature change.
		if (NumParameters(A) != NumParameters(B))
		{
			return false;
		}

		if (const UPropertyBag* BagStructA = A.GetConstParameters().GetPropertyBagStruct())
		{
			for (const FPropertyBagPropertyDesc& DescA : BagStructA->GetPropertyDescs())
			{
				const FPropertyBagPropertyDesc* DescB = B.FindPropertyDescByName(DescA.Name);
				if (DescB == nullptr
					|| DescA.CachedProperty == nullptr
					|| DescB->CachedProperty == nullptr
					|| !BindingUtils::ArePropertiesBindingCompatible(DescA.CachedProperty, DescB->CachedProperty))
				{
					return false;
				}
			}
		}

		return true;
	}

	bool AreEventsSignatureCompatible(const FSubsonicEvent& A, const FSubsonicEvent& B)
	{
		return AreParameterStoresSignatureCompatible(A.GetParameters(), B.GetParameters());
	}

	TArray<FName> FindInvalidOverrides(const FSubsonicEventCollectionDefinition& Definition)
	{
		TArray<FName> InvalidNames;
		const TArray<const FSubsonicEventCollectionDefinition*>& Ancestors = Definition.GetEffectiveAncestors();

		for (const TPair<FName, FSubsonicEvent>& LocalEvent : Definition.GetEvents())
		{
			for (const FSubsonicEventCollectionDefinition* Ancestor : Ancestors)
			{
				if (const FSubsonicEvent* AncestorEvent = Ancestor->FindEvent(LocalEvent.Key))
				{
					if (!AreEventsSignatureCompatible(LocalEvent.Value, *AncestorEvent))
					{
						InvalidNames.Add(LocalEvent.Key);
					}
					// Leftmost matching ancestor wins; stop after the first match.
					break;
				}
			}
		}

		return InvalidNames;
	}

	TArray<FName> FindInvalidParameters(const FSubsonicEventCollectionDefinition& Definition)
	{
		TArray<FName> InvalidNames;
		const TArray<const FSubsonicEventCollectionDefinition*>& Ancestors = Definition.GetEffectiveAncestors();
		const FSubsonicParameterStore& LocalParameters = Definition.GetParameters();

		if (const UPropertyBag* LocalBag = LocalParameters.GetConstParameters().GetPropertyBagStruct())
		{
			for (const FPropertyBagPropertyDesc& LocalDesc : LocalBag->GetPropertyDescs())
			{
				for (const FSubsonicEventCollectionDefinition* Ancestor : Ancestors)
				{
					const FPropertyBagPropertyDesc* AncestorDesc = Ancestor->GetParameters().FindPropertyDescByName(LocalDesc.Name);
					if (AncestorDesc != nullptr)
					{
						if (LocalDesc.CachedProperty == nullptr
							|| AncestorDesc->CachedProperty == nullptr
							|| !BindingUtils::ArePropertiesBindingCompatible(LocalDesc.CachedProperty, AncestorDesc->CachedProperty))
						{
							InvalidNames.Add(LocalDesc.Name);
						}
						break;
					}
				}
			}
		}

		return InvalidNames;
	}

	void RunInheritanceChecks(const FSubsonicEventCollectionDefinition& Definition, TArray<UE::Subsonic::Core::Validation::FSubsonicDataValidationContext>& OutValidationContext)
	{
		using namespace UE::Subsonic::Core::Validation;

		for (const FName& EventName : FindInvalidOverrides(Definition))
		{
			OutValidationContext.Add(FSubsonicDataValidationContext
			{
				.Severity = ESeverity::Error,
				.Message = FText::Format(LOCTEXT("InvalidOverride", "Override of event '{0}' is no longer signature-compatible with its inherited source."), FText::FromName(EventName)),
				.ProducerId = "InheritanceSignature",
				.EventName = EventName
			});
		}

		for (const FName& ParameterName : FindInvalidParameters(Definition))
		{
			OutValidationContext.Add(FSubsonicDataValidationContext
			{
				.Severity = ESeverity::Error,
				.Message = FText::Format(LOCTEXT("InvalidParameter", "Collection parameter '{0}' override is no longer signature-compatible with its inherited source."), FText::FromName(ParameterName)),
				.ProducerId = "InheritanceSignature",
				.ParameterName = ParameterName
			});
		}

		const TArray<const FSubsonicEventCollectionDefinition*>& Ancestors = Definition.GetEffectiveAncestors();

		// Access bypass (events): a local override stored Public whose inherited source is Private.
		// The editor toggle prevents this through the UI, but reflection / script writes can reach
		// the field directly, so validation catches it before submit.
		for (const TPair<FName, FSubsonicEvent>& LocalEvent : Definition.GetEvents())
		{
			if (LocalEvent.Value.GetAccess() != ESubsonicMemberAccess::Public)
			{
				continue;
			}

			for (const FSubsonicEventCollectionDefinition* Ancestor : Ancestors)
			{
				if (const FSubsonicEvent* AncestorEvent = Ancestor->FindEvent(LocalEvent.Key))
				{
					if (AncestorEvent->GetAccess() == ESubsonicMemberAccess::Private)
					{
						OutValidationContext.Add(FSubsonicDataValidationContext
						{
							.Severity = ESeverity::Error,
							.Message = FText::Format(LOCTEXT("EventAccessBypass", "Event '{0}' is marked Public but its inherited source is Private; Private-inherited members cannot be promoted."), FText::FromName(LocalEvent.Key)),
							.ProducerId = "InheritanceAccess",
							.EventName = LocalEvent.Key
						});
					}
					break;
				}
			}
		}

		// Access bypass (collection parameters): local Public override of a Private-inherited parameter.
		const FSubsonicParameterStore& LocalParameters = Definition.GetParameters();
		if (const UPropertyBag* LocalBag = LocalParameters.GetConstParameters().GetPropertyBagStruct())
		{
			for (const FPropertyBagPropertyDesc& LocalDesc : LocalBag->GetPropertyDescs())
			{
				if (LocalParameters.GetMemberAccess(LocalDesc.Name) != ESubsonicMemberAccess::Public)
				{
					continue;
				}

				for (const FSubsonicEventCollectionDefinition* Ancestor : Ancestors)
				{
					if (Ancestor->GetParameters().FindPropertyDescByName(LocalDesc.Name) != nullptr)
					{
						if (Ancestor->GetParameters().GetMemberAccess(LocalDesc.Name) == ESubsonicMemberAccess::Private)
						{
							OutValidationContext.Add(FSubsonicDataValidationContext
							{
								.Severity = ESeverity::Error,
								.Message = FText::Format(LOCTEXT("ParameterAccessBypass", "Parameter '{0}' is marked Public but its inherited source is Private; Private-inherited members cannot be promoted."), FText::FromName(LocalDesc.Name)),
								.ProducerId = "InheritanceAccess",
								.ParameterName = LocalDesc.Name
							});
						}
						break;
					}
				}
			}
		}
	}
#endif // WITH_EDITOR
} // namespace UE::Subsonic::Core::CollectionUtilities

#undef LOCTEXT_NAMESPACE
