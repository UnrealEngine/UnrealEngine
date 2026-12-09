// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicCollectionUtilities.h"

#include "Algo/AnyOf.h"
#include "StructUtils/PropertyBag.h"
#include "StructUtils/StructView.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicDataStoreHandle.h"
#include "SubsonicEventCollection.h"
#include "UObject/Class.h"
#include "UObject/Object.h"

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

	bool HoldsPublicParameter(const FSubsonicParameterStore& Store, FName Name)
	{
		// An audio handle names an object rather than holding a value; a cooked build keeps handles but no access levels.
		const FPropertyBagPropertyDesc* Desc = Store.FindPropertyDescByName(Name);
		if (!Desc || DataStoreNames::IsAudioHandleParameter(*Desc))
		{
			return false;
		}

#if WITH_EDITORONLY_DATA
		return Store.GetMemberAccess(Name) == ESubsonicMemberAccess::Public;
#else // !WITH_EDITORONLY_DATA
		return true;
#endif // !WITH_EDITORONLY_DATA
	}

	bool HoldsPublicCollectionParameter(const FSubsonicEventCollectionDefinition& Definition, FName Name)
	{
		if (HoldsPublicParameter(Definition.GetParameters(), Name))
		{
			return true;
		}

		// A cook folds the ancestors' Public parameters into the collection's own store, and leaves no ancestor to walk.
		for (const FSubsonicEventCollectionDefinition* Ancestor : Definition.GetEffectiveAncestors())
		{
			if (HoldsPublicParameter(Ancestor->GetParameters(), Name))
			{
				return true;
			}
		}
		return false;
	}

#if WITH_EDITOR
	namespace CollectionUtilitiesPrivate
	{
		// The first ancestor of Definition declaring the collection parameter Name, as a use of the name, or an unset result.
		FNameInUse FindInheritedParameterUse(const FSubsonicEventCollectionDefinition& Definition, FName Name)
		{
			FNameInUse Use;
			for (const FSubsonicEventCollectionDefinition* Ancestor : Definition.GetEffectiveAncestors())
			{
				if (const FPropertyBagPropertyDesc* AncestorDesc = Ancestor->GetParameters().FindPropertyDescByName(Name))
				{
					Use.HandleType = DataStoreNames::GetAudioHandleType(*AncestorDesc);
					Use.Kind = Use.HandleType ? FNameInUse::EKind::AudioHandle : FNameInUse::EKind::Parameter;
					Use.Collection = FindReferencedCollectionObject(Definition, Ancestor->GetCollectionId());
					break;
				}
			}

			return Use;
		}

		// The search of FindReferencedCollectionObject, which skips a collection it has searched already: diamond-shaped
		// references reach a shared ancestor along several paths.
		const UObject* FindReferencedCollectionObject(const FSubsonicEventCollectionDefinition& Definition, uint32 CollectionId, TSet<uint32>& InOutSearchedIds)
		{
			const UObject* FoundObject = nullptr;
			Definition.IterateReferencedCollectionObjects([&FoundObject, &InOutSearchedIds, CollectionId](UObject& ReferenceObject)
			{
				const ISubsonicEventCollectionCore* Reference = FoundObject ? nullptr : Cast<ISubsonicEventCollectionCore>(&ReferenceObject);
				if (!Reference)
				{
					return;
				}

				const FSubsonicEventCollectionDefinition& ReferenceDefinition = Reference->GetDefinition();
				if (ReferenceDefinition.GetCollectionId() == CollectionId)
				{
					FoundObject = &ReferenceObject;
					return;
				}

				bool bIsAlreadySearched = false;
				InOutSearchedIds.Add(ReferenceDefinition.GetCollectionId(), &bIsAlreadySearched);
				if (!bIsAlreadySearched)
				{
					FoundObject = FindReferencedCollectionObject(ReferenceDefinition, CollectionId, InOutSearchedIds);
				}
			});

			return FoundObject;
		}

		// The use of a name by Desc, a collection parameter of Ancestor, as Definition reaches it. Ancestor may be Definition
		// itself, whose use names no collection.
		FNameInUse MakeAncestorParameterUse(const FSubsonicEventCollectionDefinition& Definition, const FSubsonicEventCollectionDefinition& Ancestor, const FPropertyBagPropertyDesc& Desc)
		{
			FNameInUse Use;
			Use.HandleType = DataStoreNames::GetAudioHandleType(Desc);
			Use.Kind = Use.HandleType ? FNameInUse::EKind::AudioHandle : FNameInUse::EKind::Parameter;
			Use.Collection = &Ancestor == &Definition ? nullptr : CollectionUtilities::FindReferencedCollectionObject(Definition, Ancestor.GetCollectionId());
			return Use;
		}

		// Errors for each name whose entry, the one a binding of the name reads, has a type that another declaration of
		// the name can't take, so the actions of the collection declaring it would read a value of the wrong type, or
		// none. A binding reads the first declaration a cook keeps (see FSubsonicParameterStore::IsKeptByCook), a
		// Public parameter or an audio handle, Definition's own and then each ancestor's in order (see
		// FExecutorContext::FindBoundParameter); with none kept, the first declaration stands in. FindInvalidParameters
		// checks Definition's own declaration against the first ancestor's, so that pair is left out here.
		void RunInheritedParameterClashChecks(const FSubsonicEventCollectionDefinition& Definition, TArray<UE::Subsonic::Core::Validation::FSubsonicDataValidationContext>& OutValidationContext)
		{
			using namespace UE::Subsonic::Core::Validation;

			struct FDeclaration
			{
				const FSubsonicEventCollectionDefinition* Collection = nullptr;
				const FPropertyBagPropertyDesc* Desc = nullptr;
				bool bIsKeptByCook = false;
			};

			// Each name an ancestor declares, with its declarations in a binding's order.
			TArray<FName> Names;
			TMap<FName, TArray<FDeclaration>> Declarations;
			for (const FSubsonicEventCollectionDefinition* Ancestor : Definition.GetEffectiveAncestors())
			{
				Ancestor->GetParameters().ForEachParameter([&Definition, &Names, &Declarations, Ancestor](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess /*Access*/)
				{
					TArray<FDeclaration>* NameDeclarations = Declarations.Find(Desc.Name);
					if (!NameDeclarations)
					{
						Names.Add(Desc.Name);
						NameDeclarations = &Declarations.Add(Desc.Name);
						const FSubsonicParameterStore& LocalParameters = Definition.GetParameters();
						if (const FPropertyBagPropertyDesc* LocalDesc = LocalParameters.FindPropertyDescByName(Desc.Name))
						{
							NameDeclarations->Add(FDeclaration { .Collection = &Definition, .Desc = LocalDesc, .bIsKeptByCook = LocalParameters.IsKeptByCook(Desc.Name) });
						}
					}
					NameDeclarations->Add(FDeclaration { .Collection = Ancestor, .Desc = &Desc, .bIsKeptByCook = Ancestor->GetParameters().IsKeptByCook(Desc.Name) });
				});
			}

			for (const FName Name : Names)
			{
				const TArray<FDeclaration>& NameDeclarations = Declarations.FindChecked(Name);
				const int32 FirstKeptIndex = NameDeclarations.IndexOfByPredicate([](const FDeclaration& Declaration) { return Declaration.bIsKeptByCook; });
				const int32 ResolvedIndex = FirstKeptIndex != INDEX_NONE ? FirstKeptIndex : 0;
				const FDeclaration& Resolved = NameDeclarations[ResolvedIndex];
				const bool bHasLocalDeclaration = NameDeclarations[0].Collection == &Definition;
				for (int32 Index = 0; Index < NameDeclarations.Num(); ++Index)
				{
					// Not the resolved entry itself, nor the pair of Definition's own declaration and the first ancestor's.
					if (Index == ResolvedIndex || (bHasLocalDeclaration && Index + ResolvedIndex == 1))
					{
						continue;
					}

					const FDeclaration& Other = NameDeclarations[Index];
					if (Resolved.Desc->CachedProperty && Other.Desc->CachedProperty && BindingUtils::ArePropertiesBindingCompatible(Resolved.Desc->CachedProperty, Other.Desc->CachedProperty))
					{
						continue;
					}

					OutValidationContext.Add(FSubsonicDataValidationContext
					{
						.Severity = ESeverity::Error,
						.Message = FText::Format(LOCTEXT("InheritedParameterClash", "'{0}' is {1} and {2}, so it has two types in this collection."),
							FText::FromName(Name),
							DescribeNameInUse(MakeAncestorParameterUse(Definition, *Resolved.Collection, *Resolved.Desc)),
							DescribeNameInUse(MakeAncestorParameterUse(Definition, *Other.Collection, *Other.Desc))),
						.ProducerId = "InheritanceSignature",
						.ParameterName = Name
					});
					break;
				}
			}
		}

		// Errors for each handle name that two collections of Definition's inheritance declare with one handle type:
		// Definition and an ancestor, or two ancestors. A handle is declared once, so a child can't override one.
		// Declarations of two types are reported by FindInvalidParameters and RunInheritedParameterClashChecks.
		void RunAudioHandleCollisionChecks(const FSubsonicEventCollectionDefinition& Definition, TArray<UE::Subsonic::Core::Validation::FSubsonicDataValidationContext>& OutValidationContext)
		{
			using namespace UE::Subsonic::Core::Validation;

			struct FDeclaration
			{
				const FSubsonicEventCollectionDefinition* Collection = nullptr;
				const FPropertyBagPropertyDesc* Desc = nullptr;
			};

			TArray<const FSubsonicEventCollectionDefinition*> Declarers = { &Definition };
			Declarers.Append(Definition.GetEffectiveAncestors());

			// Keyed by type too, so two declarations of one type are found even after one of another type.
			TMap<TPair<FName, const UScriptStruct*>, FDeclaration> FirstDeclarations;
			TSet<FName> ReportedNames;
			for (const FSubsonicEventCollectionDefinition* Declarer : Declarers)
			{
				Declarer->GetParameters().ForEachParameter([&Definition, &FirstDeclarations, &ReportedNames, &OutValidationContext, Declarer](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess)
				{
					const UScriptStruct* HandleType = DataStoreNames::GetAudioHandleType(Desc);
					if (!HandleType || ReportedNames.Contains(Desc.Name))
					{
						return;
					}

					const TPair<FName, const UScriptStruct*> Key(Desc.Name, HandleType);
					const FDeclaration* First = FirstDeclarations.Find(Key);
					if (!First)
					{
						FirstDeclarations.Add(Key, FDeclaration { .Collection = Declarer, .Desc = &Desc });
						return;
					}

					ReportedNames.Add(Desc.Name);
					OutValidationContext.Add(FSubsonicDataValidationContext
					{
						.Severity = ESeverity::Error,
						.Message = FText::Format(LOCTEXT("AudioHandleDeclaredTwice", "'{0}' is {1} and {2}. An audio object can only be declared once, so rename one of them."),
							FText::FromName(Desc.Name),
							DescribeNameInUse(MakeAncestorParameterUse(Definition, *First->Collection, *First->Desc)),
							DescribeNameInUse(MakeAncestorParameterUse(Definition, *Declarer, Desc))),
						.ProducerId = "InheritanceSignature",
						.ParameterName = Desc.Name
					});
				});
			}
		}
	} // namespace CollectionUtilitiesPrivate

	FNameInUse FindNameInUse(const FSubsonicEventCollectionDefinition& Definition, FName Name)
	{
		FNameInUse Use;
		if (Name.IsNone())
		{
			return Use;
		}

		uint32 SourceCollectionId = Definition.GetCollectionId();
		const FName BagName = FInstancedPropertyBag::SanitizePropertyName(Name);
		Definition.ForEachEffectiveEvent([&Use, &SourceCollectionId, BagName](FName EventName, const FSubsonicEvent&, bool, const FEventCollectionAncestorMetadata& Source)
		{
			if (!Use.IsSet() && FInstancedPropertyBag::SanitizePropertyName(EventName) == BagName)
			{
				Use.Kind = FNameInUse::EKind::Event;
				SourceCollectionId = Source.CollectionId;
			}
		});

		if (!Use.IsSet())
		{
			return FindParameterInUse(Definition, Name);
		}

		if (SourceCollectionId != Definition.GetCollectionId())
		{
			Use.Collection = FindReferencedCollectionObject(Definition, SourceCollectionId);
		}

		return Use;
	}

	FNameInUse FindParameterInUse(const FSubsonicEventCollectionDefinition& Definition, FName Name)
	{
		FNameInUse Use;
		if (Name.IsNone())
		{
			return Use;
		}

		uint32 SourceCollectionId = Definition.GetCollectionId();
		const FName BagName = FInstancedPropertyBag::SanitizePropertyName(Name);
		Definition.ForEachEffectiveParameter([&Use, &SourceCollectionId, BagName](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess, bool, const FEventCollectionAncestorMetadata& Source)
		{
			if (!Use.IsSet() && Desc.Name == BagName)
			{
				Use.HandleType = DataStoreNames::GetAudioHandleType(Desc);
				Use.Kind = Use.HandleType ? FNameInUse::EKind::AudioHandle : FNameInUse::EKind::Parameter;
				SourceCollectionId = Source.CollectionId;
			}
		});

		if (Use.IsSet() && SourceCollectionId != Definition.GetCollectionId())
		{
			Use.Collection = FindReferencedCollectionObject(Definition, SourceCollectionId);
		}

		return Use;
	}

	FText DescribeNameInUse(const FNameInUse& Use)
	{
		const FText CollectionText = Use.Collection
			? FText::FromString(Use.Collection->GetName())
			: LOCTEXT("NameInUse_ThisCollection", "this collection");

		switch (Use.Kind)
		{
			case FNameInUse::EKind::Event:
			{
				return FText::Format(LOCTEXT("NameInUse_Event", "an event in {0}"), CollectionText);
			}

			case FNameInUse::EKind::Parameter:
			{
				return FText::Format(LOCTEXT("NameInUse_Parameter", "a collection parameter in {0}"), CollectionText);
			}

			case FNameInUse::EKind::AudioHandle:
			{
				const FText TypeText = Use.HandleType ? Use.HandleType->GetDisplayNameText() : FText::GetEmpty();
				return FText::Format(LOCTEXT("NameInUse_AudioHandle", "an audio object ({0}) in {1}"), TypeText, CollectionText);
			}

			case FNameInUse::EKind::None:
			default:
			{
				return FText::GetEmpty();
			}
		}
	}

	const UObject* FindReferencedCollectionObject(const FSubsonicEventCollectionDefinition& Definition, uint32 CollectionId)
	{
		TSet<uint32> SearchedIds;
		return CollectionUtilitiesPrivate::FindReferencedCollectionObject(Definition, CollectionId, SearchedIds);
	}

	FSubsonicEvent DuplicateEventForReuse(const FSubsonicEvent& SourceEvent)
	{
		FSubsonicEvent Instance = DuplicateEvent(SourceEvent);

		// Keep bindings to the event's own parameters; clear bindings to collection (or inherited
		// collection) parameters, which have no referent once the event moves to another collection.
		const FSubsonicParameterStore& EventParameters = Instance.GetParameters();

		for (FSubsonicEventActionDefinition& ActionDefinition : Instance.GetMutableActionCollection())
		{
			FSubsonicEventActionBase* ActionBase = ActionDefinition.GetMutableActionBase();
			const UScriptStruct* ActionStruct = ActionDefinition.GetAction().GetScriptStruct();
			if (ActionBase == nullptr || ActionStruct == nullptr)
			{
				continue;
			}

			// Snapshot the keys: clearing a binding mutates the map.
			TArray<FName> BoundParameterNames;
			ActionBase->GetBindings().GetKeys(BoundParameterNames);

			for (const FName BoundParameterName : BoundParameterNames)
			{
				if (EventParameters.FindPropertyDescByName(BoundParameterName) != nullptr)
				{
					continue;
				}

				const TArray<FName>& BoundPaths = ActionBase->GetBindings().FindChecked(BoundParameterName).Properties;
				const bool bIsName = Algo::AnyOf(BoundPaths, [ActionBase, ActionStruct](FName BoundPath)
				{
					return BindingUtils::IsAudioHandleSlotPath(*ActionBase, *ActionStruct, BoundPath);
				});
				if (!bIsName)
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

	void RunNamespaceChecks(const FSubsonicEventCollectionDefinition& Definition, TArray<UE::Subsonic::Core::Validation::FSubsonicDataValidationContext>& OutValidationContext)
	{
		using namespace UE::Subsonic::Core::Validation;

		struct FParameterSource
		{
			uint32 CollectionId = INDEX_NONE;
			const UScriptStruct* HandleType = nullptr;
		};

		TMap<FName, FParameterSource> ParameterSources;
		Definition.ForEachEffectiveParameter([&ParameterSources](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess, bool, const FEventCollectionAncestorMetadata& Source)
		{
			ParameterSources.Add(Desc.Name, FParameterSource { .CollectionId = Source.CollectionId, .HandleType = DataStoreNames::GetAudioHandleType(Desc) });
		});

		if (ParameterSources.IsEmpty())
		{
			return;
		}

		const uint32 LocalCollectionId = Definition.GetCollectionId();
		Definition.ForEachEffectiveEvent([&Definition, &ParameterSources, &OutValidationContext, LocalCollectionId](FName EventName, const FSubsonicEvent&, bool, const FEventCollectionAncestorMetadata& EventSource)
		{
			const FName BagName = FInstancedPropertyBag::SanitizePropertyName(EventName);
			const FParameterSource* ParameterSource = ParameterSources.Find(BagName);
			if (!ParameterSource)
			{
				return;
			}

			const bool bIsLocalEvent = EventSource.CollectionId == LocalCollectionId;
			const bool bIsLocalParameter = ParameterSource->CollectionId == LocalCollectionId;
			if (!bIsLocalEvent && !bIsLocalParameter && EventSource.CollectionId == ParameterSource->CollectionId)
			{
				return;
			}

			const FNameInUse ParameterUse
			{
				.Kind = ParameterSource->HandleType ? FNameInUse::EKind::AudioHandle : FNameInUse::EKind::Parameter,
				.HandleType = ParameterSource->HandleType,
				.Collection = bIsLocalParameter ? nullptr : FindReferencedCollectionObject(Definition, ParameterSource->CollectionId)
			};

			// The finding lands on the rows of whichever side this collection authors, or on both when it authors neither.
			OutValidationContext.Add(FSubsonicDataValidationContext
			{
				.Severity = ESeverity::Error,
				.Message = FText::Format(LOCTEXT("NamespaceClash", "'{0}' names an event and {1}. Events and collection parameters need different names."), FText::FromName(EventName), DescribeNameInUse(ParameterUse)),
				.ProducerId = NamespaceProducerId,
				.EventName = bIsLocalEvent || !bIsLocalParameter ? EventName : NAME_None,
				.ParameterName = bIsLocalParameter || !bIsLocalEvent ? BagName : NAME_None
			});
		});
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
			const FPropertyBagPropertyDesc* LocalDesc = Definition.GetParameters().FindPropertyDescByName(ParameterName);
			const FNameInUse InheritedUse = CollectionUtilitiesPrivate::FindInheritedParameterUse(Definition, ParameterName);
			const bool bInvolvesName = (LocalDesc && DataStoreNames::IsAudioHandleParameter(*LocalDesc)) || InheritedUse.Kind == FNameInUse::EKind::AudioHandle;

			const FText Message = bInvolvesName
				? FText::Format(LOCTEXT("InvalidAudioHandleParameter", "'{0}' is {1}, and this collection declares '{0}' with another type."), FText::FromName(ParameterName), DescribeNameInUse(InheritedUse))
				: FText::Format(LOCTEXT("InvalidParameter", "Collection parameter '{0}' override is no longer signature-compatible with its inherited source."), FText::FromName(ParameterName));

			OutValidationContext.Add(FSubsonicDataValidationContext
			{
				.Severity = ESeverity::Error,
				.Message = Message,
				.ProducerId = "InheritanceSignature",
				.ParameterName = ParameterName
			});
		}

		CollectionUtilitiesPrivate::RunInheritedParameterClashChecks(Definition, OutValidationContext);
		CollectionUtilitiesPrivate::RunAudioHandleCollisionChecks(Definition, OutValidationContext);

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
				// A handle is always Private, and the check above reports its clash with an inherited entry of another type.
				if (LocalParameters.GetMemberAccess(LocalDesc.Name) != ESubsonicMemberAccess::Public || DataStoreNames::IsAudioHandleParameter(LocalDesc))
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
