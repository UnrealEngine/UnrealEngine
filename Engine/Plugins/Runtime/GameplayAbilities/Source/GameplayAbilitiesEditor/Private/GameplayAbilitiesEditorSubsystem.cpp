// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameplayAbilitiesEditorSubsystem.h"

#include "Engine/Blueprint.h"
#include "GameplayEffect.h"
#include "GameplayEffectComponent.h"
#include "GameplayEffectExecutionCalculation.h"
#include "Kismet/KismetSystemLibrary.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayAbilitiesEditorSubsystem)

#define LOCTEXT_NAMESPACE "GameplayAbilitiesEditorSubsystem"

namespace UE::GameplayAbilitiesEditor::Private
{
	void RaiseScriptError(const FString& Message)
	{
		if (FFrame::GetThreadLocalTopStackFrame())
		{
			UKismetSystemLibrary::RaiseScriptError(Message);
		}
		else
		{
			FFrame::KismetExecutionMessage(*Message, ELogVerbosity::Error);
		}
	}

	/** A Blueprint or class stands for its class default object, which is what the Blueprint editor's details edit. */
	UGameplayEffect* ResolveGameplayEffect(UObject* GameplayEffect, const TCHAR* FunctionName)
	{
		UObject* Resolved = GameplayEffect;
		if (const UBlueprint* Blueprint = Cast<UBlueprint>(GameplayEffect))
		{
			Resolved = Blueprint->GeneratedClass ? Blueprint->GeneratedClass->GetDefaultObject() : nullptr;
		}
		else if (const UClass* Class = Cast<UClass>(GameplayEffect))
		{
			Resolved = Class->GetDefaultObject();
		}

		UGameplayEffect* Effect = Cast<UGameplayEffect>(Resolved);
		if (Effect == nullptr)
		{
			RaiseScriptError(FString::Printf(TEXT("%s needs a Gameplay Effect (a Gameplay Effect Blueprint, its class or a Gameplay Effect object); got %s"),
				FunctionName, *GetNameSafe(GameplayEffect)));
		}
		return Effect;
	}

	/**
	 * Resolves a Gameplay Effect to change. A native class default object is refused: it is never saved, yet a component added to it is copied
	 * into every Gameplay Effect Blueprint deriving from it that compiles (UGameplayEffect::PostCDOCompiledFixupSubobjects), and a change to its
	 * executions reaches loaded Gameplay Effects inheriting them, which do save it.
	 */
	UGameplayEffect* ResolveGameplayEffectToEdit(UObject* GameplayEffect, const TCHAR* FunctionName)
	{
		UGameplayEffect* Effect = ResolveGameplayEffect(GameplayEffect, FunctionName);
		if (Effect && Effect->HasAnyFlags(RF_ClassDefaultObject) && Effect->GetClass()->HasAnyClassFlags(CLASS_Native))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: %s is the class defaults of the native class %s, which Gameplay Effect Blueprints deriving from it inherit; edit a Gameplay Effect Blueprint instead"),
				FunctionName, *Effect->GetName(), *Effect->GetClass()->GetName()));
			return nullptr;
		}
		return Effect;
	}

	/** GEComponents is protected; the details panel edits it through reflection too. */
	FArrayProperty* FindComponentsProperty()
	{
		return CastField<FArrayProperty>(UGameplayEffect::StaticClass()->FindPropertyByName(TEXT("GEComponents")));
	}

	TArray<TObjectPtr<UGameplayEffectComponent>>* GetComponents(UGameplayEffect& Effect, const TCHAR* FunctionName)
	{
		const FArrayProperty* ComponentsProperty = FindComponentsProperty();
		if (!ensureMsgf(ComponentsProperty, TEXT("UGameplayEffect::GEComponents not found")))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: UGameplayEffect has no GEComponents property"), FunctionName));
			return nullptr;
		}
		return ComponentsProperty->ContainerPtrToValuePtr<TArray<TObjectPtr<UGameplayEffectComponent>>>(&Effect);
	}

	bool ListsComponent(const UGameplayEffect& Effect, const UGameplayEffectComponent* Component)
	{
		const FArrayProperty* ComponentsProperty = FindComponentsProperty();
		return ComponentsProperty && ComponentsProperty->ContainerPtrToValuePtr<TArray<TObjectPtr<UGameplayEffectComponent>>>(&Effect)->Contains(Component);
	}

	/**
	 * The loaded Gameplay Effects based on an archetype whose value of Property still matches the archetype's: the objects the details panel
	 * also changes when it edits that property on the archetype (FPropertyNode::GatherInstancesAffectedByContainerPropertyChange).
	 * Gather them before changing the archetype.
	 */
	TArray<UGameplayEffect*> GatherInstancesWithSameValue(UGameplayEffect& Archetype, const FProperty& Property)
	{
		TArray<UGameplayEffect*> Matching;
		if (!Archetype.HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
		{
			return Matching;
		}

		TArray<UObject*> Instances;
		Archetype.GetArchetypeInstances(Instances);
		const void* ArchetypeValue = Property.ContainerPtrToValuePtr<void>(&Archetype);
		for (UObject* Instance : Instances)
		{
			UGameplayEffect* InstanceEffect = Cast<UGameplayEffect>(Instance);
			if (InstanceEffect
				&& !InstanceEffect->GetClass()->HasAnyClassFlags(CLASS_NewerVersionExists)
				&& InstanceEffect->IsBasedOnArchetype(&Archetype)
				&& Property.Identical(ArchetypeValue, Property.ContainerPtrToValuePtr<void>(InstanceEffect), PPF_DeepComparison))
			{
				Matching.Add(InstanceEffect);
			}
		}
		return Matching;
	}

	FProperty* FindExecutionsProperty()
	{
		return UGameplayEffect::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UGameplayEffect, Executions));
	}

	/** Brackets an edit of one Gameplay Effect property the way the details panel does: undoable, with the change notifications. */
	struct FScopedGameplayEffectEdit
	{
		FScopedGameplayEffectEdit(UGameplayEffect& InEffect, FProperty* InProperty, const FText& Description)
			: Transaction(Description)
			, Effect(InEffect)
			, Property(InProperty)
		{
			// As the details panel does: a Blueprint's class default object is not transactional until it is first edited.
			Effect.SetFlags(RF_Transactional);
			Effect.Modify();
			Effect.PreEditChange(Property);
		}

		~FScopedGameplayEffectEdit()
		{
			FPropertyChangedEvent ChangedEvent(Property, EPropertyChangeType::ValueSet);
			Effect.PostEditChangeProperty(ChangedEvent);
			// PostEditChangeProperty does not refresh the tags cached from the components.
			Effect.OnGameplayEffectChanged();
		}

		FScopedTransaction Transaction;
		UGameplayEffect& Effect;
		FProperty* Property;
	};

	const UGameplayEffectExecutionCalculation* GetExecutionCalculation(const UGameplayEffect& Effect, int32 ExecutionIndex, const TCHAR* FunctionName)
	{
		if (!Effect.Executions.IsValidIndex(ExecutionIndex))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: ExecutionIndex %d is outside the %d executions of %s"),
				FunctionName, ExecutionIndex, Effect.Executions.Num(), *Effect.GetName()));
			return nullptr;
		}
		const TSubclassOf<UGameplayEffectExecutionCalculation> CalculationClass = Effect.Executions[ExecutionIndex].CalculationClass;
		if (!CalculationClass)
		{
			RaiseScriptError(FString::Printf(TEXT("%s: execution %d of %s has no Calculation Class"), FunctionName, ExecutionIndex, *Effect.GetName()));
			return nullptr;
		}
		return CalculationClass->GetDefaultObject<UGameplayEffectExecutionCalculation>();
	}

	bool IsValidScopedModifier(const UGameplayEffect& Effect, int32 ExecutionIndex, int32 ModifierIndex, const TCHAR* FunctionName)
	{
		const TArray<FGameplayEffectExecutionScopedModifierInfo>& Modifiers = Effect.Executions[ExecutionIndex].CalculationModifiers;
		if (!Modifiers.IsValidIndex(ModifierIndex))
		{
			RaiseScriptError(FString::Printf(TEXT("%s: ModifierIndex %d is outside the %d scoped modifiers of execution %d"),
				FunctionName, ModifierIndex, Modifiers.Num(), ExecutionIndex));
			return false;
		}
		return true;
	}

	/**
	 * Sets the scoped modifier's backing data, undoably, unless it already has it. On a class default object or other archetype, the loaded
	 * Gameplay Effects whose Executions still match the archetype's get the change too, each recorded in the same transaction.
	 */
	void SetScopedModifierBackingData(UGameplayEffect& Effect, int32 ExecutionIndex, int32 ModifierIndex, const FText& Description,
		TFunctionRef<void(FGameplayEffectExecutionScopedModifierInfo&)> SetBackingData)
	{
		const FGameplayEffectExecutionScopedModifierInfo& CurrentModifier = Effect.Executions[ExecutionIndex].CalculationModifiers[ModifierIndex];
		FGameplayEffectExecutionScopedModifierInfo NewModifier = CurrentModifier;
		SetBackingData(NewModifier);
		if (FGameplayEffectExecutionScopedModifierInfo::StaticStruct()->CompareScriptStruct(&CurrentModifier, &NewModifier, PPF_None))
		{
			return;
		}

		FProperty* ExecutionsProperty = FindExecutionsProperty();
		const FScopedTransaction Transaction(Description);
		// Matching Executions have the same executions and scoped modifiers, so the indices are valid for every instance.
		for (UGameplayEffect* Instance : GatherInstancesWithSameValue(Effect, *ExecutionsProperty))
		{
			FScopedGameplayEffectEdit InstanceEdit(*Instance, ExecutionsProperty, Description);
			Instance->Executions[ExecutionIndex].CalculationModifiers[ModifierIndex] = NewModifier;
		}

		FScopedGameplayEffectEdit Edit(Effect, ExecutionsProperty, Description);
		Effect.Executions[ExecutionIndex].CalculationModifiers[ModifierIndex] = NewModifier;
	}
}

FGameplayAttribute UGameplayAbilitiesEditorSubsystem::MakeGameplayAttribute(TSubclassOf<UAttributeSet> AttributeSetClass, FName AttributeName) const
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	if (!AttributeSetClass)
	{
		RaiseScriptError(TEXT("MakeGameplayAttribute needs an Attribute Set class, not None"));
		return FGameplayAttribute();
	}
	FProperty* Property = FindFProperty<FProperty>(AttributeSetClass.Get(), AttributeName);
	if (Property == nullptr || !FGameplayAttribute::IsSupportedProperty(Property))
	{
		RaiseScriptError(FString::Printf(TEXT("MakeGameplayAttribute: %s has no attribute named '%s' (GetGameplayAttributes lists them)"),
			*AttributeSetClass->GetName(), *AttributeName.ToString()));
		return FGameplayAttribute();
	}
	return FGameplayAttribute(Property);
}

TArray<FGameplayAttribute> UGameplayAbilitiesEditorSubsystem::GetGameplayAttributes(TSubclassOf<UAttributeSet> AttributeSetClass) const
{
	TArray<FGameplayAttribute> Attributes;
	if (!AttributeSetClass)
	{
		UE::GameplayAbilitiesEditor::Private::RaiseScriptError(TEXT("GetGameplayAttributes needs an Attribute Set class, not None"));
		return Attributes;
	}
	UAttributeSet::GetAttributesFromSetClass(AttributeSetClass, Attributes);
	return Attributes;
}

FString UGameplayAbilitiesEditorSubsystem::GetGameplayAttributeName(const FGameplayAttribute& Attribute) const
{
	return Attribute.IsValid() ? Attribute.GetName() : FString();
}

UClass* UGameplayAbilitiesEditorSubsystem::GetGameplayAttributeOwnerClass(const FGameplayAttribute& Attribute) const
{
	const FProperty* Property = Attribute.GetUProperty();
	if (Property == nullptr)
	{
		return nullptr;
	}
	// Not GetAttributeSetClass, which asserts when the property belongs to a struct, as a reference set from script can.
	UClass* OwnerClass = Property->GetOwnerClass();
	if (OwnerClass == nullptr)
	{
		UE::GameplayAbilitiesEditor::Private::RaiseScriptError(FString::Printf(TEXT("GetGameplayAttributeOwnerClass: the attribute's property %s belongs to %s, not to a class"),
			*Property->GetName(), *GetNameSafe(Property->GetOwnerStruct())));
	}
	return OwnerClass;
}

TArray<UGameplayEffectComponent*> UGameplayAbilitiesEditorSubsystem::GetGameplayEffectComponents(UObject* GameplayEffect) const
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	TArray<UGameplayEffectComponent*> Result;
	UGameplayEffect* Effect = ResolveGameplayEffect(GameplayEffect, TEXT("GetGameplayEffectComponents"));
	if (TArray<TObjectPtr<UGameplayEffectComponent>>* Components = Effect ? GetComponents(*Effect, TEXT("GetGameplayEffectComponents")) : nullptr)
	{
		for (UGameplayEffectComponent* Component : *Components)
		{
			Result.Add(Component);
		}
	}
	return Result;
}

UGameplayEffectComponent* UGameplayAbilitiesEditorSubsystem::FindGameplayEffectComponent(UObject* GameplayEffect, TSubclassOf<UGameplayEffectComponent> ComponentClass) const
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	UGameplayEffect* Effect = ResolveGameplayEffect(GameplayEffect, TEXT("FindGameplayEffectComponent"));
	if (Effect == nullptr)
	{
		return nullptr;
	}
	if (!ComponentClass)
	{
		RaiseScriptError(TEXT("FindGameplayEffectComponent needs a Gameplay Effect component class, not None"));
		return nullptr;
	}
	return const_cast<UGameplayEffectComponent*>(Effect->FindComponent(ComponentClass));
}

UGameplayEffectComponent* UGameplayAbilitiesEditorSubsystem::AddGameplayEffectComponent(UObject* GameplayEffect, TSubclassOf<UGameplayEffectComponent> ComponentClass)
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	UGameplayEffect* Effect = ResolveGameplayEffectToEdit(GameplayEffect, TEXT("AddGameplayEffectComponent"));
	TArray<TObjectPtr<UGameplayEffectComponent>>* Components = Effect ? GetComponents(*Effect, TEXT("AddGameplayEffectComponent")) : nullptr;
	if (Components == nullptr)
	{
		return nullptr;
	}
	if (!ComponentClass || ComponentClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		RaiseScriptError(FString::Printf(TEXT("AddGameplayEffectComponent needs a Gameplay Effect component class that can be instanced; got %s"),
			*GetNameSafe(ComponentClass.Get())));
		return nullptr;
	}

	FArrayProperty* ComponentsProperty = FindComponentsProperty();
	const FText Description = LOCTEXT("AddComponent", "Add Gameplay Effect Component");
	const FScopedTransaction Transaction(Description);
	const TArray<UGameplayEffect*> MatchingInstances = GatherInstancesWithSameValue(*Effect, *ComponentsProperty);

	// Subobjects of a class default object are matched to their archetype by name (by the undo buffer and by
	// UGameplayEffect::PostCDOCompiledFixupSubobjects too), and names are unique per outer only. So the new component's name must also be free in
	// every loaded object based on the effect: a component one of them added and removed earlier, still alive for undo, can hold it.
	TArray<UObject*> NameScope;
	if (Effect->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		Effect->GetArchetypeInstances(NameScope);
	}
	NameScope.Add(Effect);
	FName ComponentName;
	for (int32 Number = 0; ComponentName.IsNone(); ++Number)
	{
		const FName Candidate(ComponentClass->GetFName(), NAME_EXTERNAL_TO_INTERNAL(Number));
		if (!NameScope.ContainsByPredicate([&Candidate](UObject* Outer) { return StaticFindObjectFast(nullptr, Outer, Candidate) != nullptr; }))
		{
			ComponentName = Candidate;
		}
	}

	UGameplayEffectComponent* Component = nullptr;
	{
		FScopedGameplayEffectEdit Edit(*Effect, ComponentsProperty, Description);
		// As UGameplayEffect::AddComponent creates them, so a component of a class default object is an archetype like the details panel's.
		Component = NewObject<UGameplayEffectComponent>(Effect, ComponentClass, ComponentName, Effect->GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional);
		Components->Add(Component);
	}

	// As the details panel does, the loaded Gameplay Effects whose components matched get the new component too: a copy of their own, named
	// like it so it is based on it, as the copies UGameplayEffect::PostCDOCompiledFixupSubobjects makes are.
	for (UGameplayEffect* Instance : MatchingInstances)
	{
		if (TArray<TObjectPtr<UGameplayEffectComponent>>* InstanceComponents = GetComponents(*Instance, TEXT("AddGameplayEffectComponent")))
		{
			FScopedGameplayEffectEdit InstanceEdit(*Instance, ComponentsProperty, Description);
			InstanceComponents->Add(NewObject<UGameplayEffectComponent>(Instance, ComponentClass, ComponentName,
				Instance->GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional, Component));
		}
	}
	return Component;
}

void UGameplayAbilitiesEditorSubsystem::RemoveGameplayEffectComponent(UObject* GameplayEffect, UGameplayEffectComponent* Component)
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	UGameplayEffect* Effect = ResolveGameplayEffectToEdit(GameplayEffect, TEXT("RemoveGameplayEffectComponent"));
	TArray<TObjectPtr<UGameplayEffectComponent>>* Components = Effect ? GetComponents(*Effect, TEXT("RemoveGameplayEffectComponent")) : nullptr;
	if (Components == nullptr)
	{
		return;
	}
	if (Component == nullptr || !Components->Contains(Component))
	{
		RaiseScriptError(FString::Printf(TEXT("RemoveGameplayEffectComponent: %s is not a component of %s (GetGameplayEffectComponents lists them)"),
			*GetNameSafe(Component), *Effect->GetName()));
		return;
	}
	// UGameplayEffect::PostCDOCompiledFixupSubobjects adds the components a parent lists back to a child class default object, so a child cannot
	// remove one it inherits. One the parent no longer lists is the child's own, and other Gameplay Effect objects are not fixed up.
	const UGameplayEffectComponent* Archetype = Cast<UGameplayEffectComponent>(Component->GetArchetype());
	const UGameplayEffect* ArchetypeOwner = Archetype ? Cast<UGameplayEffect>(Archetype->GetOuter()) : nullptr;
	if (Effect->HasAnyFlags(RF_ClassDefaultObject) && ArchetypeOwner && ListsComponent(*ArchetypeOwner, Archetype))
	{
		RaiseScriptError(FString::Printf(TEXT("RemoveGameplayEffectComponent: %s is inherited from %s; remove it from that Gameplay Effect instead"),
			*Component->GetName(), *GetNameSafe(Archetype->GetOuter())));
		return;
	}

	FArrayProperty* ComponentsProperty = FindComponentsProperty();
	const FText Description = LOCTEXT("RemoveComponent", "Remove Gameplay Effect Component");
	const FScopedTransaction Transaction(Description);
	// Identical lists hold the component at the same index.
	const int32 ComponentIndex = Components->Find(Component);
	for (UGameplayEffect* Instance : GatherInstancesWithSameValue(*Effect, *ComponentsProperty))
	{
		if (TArray<TObjectPtr<UGameplayEffectComponent>>* InstanceComponents = GetComponents(*Instance, TEXT("RemoveGameplayEffectComponent")))
		{
			FScopedGameplayEffectEdit InstanceEdit(*Instance, ComponentsProperty, Description);
			InstanceComponents->RemoveAt(ComponentIndex);
		}
	}

	FScopedGameplayEffectEdit Edit(*Effect, ComponentsProperty, Description);
	Components->RemoveAt(ComponentIndex);
}

TArray<FGameplayEffectAttributeCaptureDefinition> UGameplayAbilitiesEditorSubsystem::GetScopedModifierCaptureOptions(UObject* GameplayEffect, int32 ExecutionIndex) const
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	TArray<FGameplayEffectAttributeCaptureDefinition> Captures;
	const UGameplayEffect* Effect = ResolveGameplayEffect(GameplayEffect, TEXT("GetScopedModifierCaptureOptions"));
	if (const UGameplayEffectExecutionCalculation* Calculation = Effect ? GetExecutionCalculation(*Effect, ExecutionIndex, TEXT("GetScopedModifierCaptureOptions")) : nullptr)
	{
		Calculation->GetValidScopedModifierAttributeCaptureDefinitions(Captures);
	}
	return Captures;
}

FGameplayTagContainer UGameplayAbilitiesEditorSubsystem::GetScopedModifierTemporaryVariableOptions(UObject* GameplayEffect, int32 ExecutionIndex) const
{
	using namespace UE::GameplayAbilitiesEditor::Private;

	const UGameplayEffect* Effect = ResolveGameplayEffect(GameplayEffect, TEXT("GetScopedModifierTemporaryVariableOptions"));
	const UGameplayEffectExecutionCalculation* Calculation = Effect ? GetExecutionCalculation(*Effect, ExecutionIndex, TEXT("GetScopedModifierTemporaryVariableOptions")) : nullptr;
	return Calculation ? Calculation->GetValidTransientAggregatorIdentifiers() : FGameplayTagContainer();
}

void UGameplayAbilitiesEditorSubsystem::SetScopedModifierCapturedAttribute(UObject* GameplayEffect, int32 ExecutionIndex, int32 ModifierIndex,
	const FGameplayAttribute& Attribute, EGameplayEffectAttributeCaptureSource Source, bool bSnapshot)
{
	using namespace UE::GameplayAbilitiesEditor::Private;
	static const TCHAR* FunctionName = TEXT("SetScopedModifierCapturedAttribute");

	UGameplayEffect* Effect = ResolveGameplayEffectToEdit(GameplayEffect, FunctionName);
	const UGameplayEffectExecutionCalculation* Calculation = Effect ? GetExecutionCalculation(*Effect, ExecutionIndex, FunctionName) : nullptr;
	if (Calculation == nullptr || !IsValidScopedModifier(*Effect, ExecutionIndex, ModifierIndex, FunctionName))
	{
		return;
	}

	const FGameplayEffectAttributeCaptureDefinition Capture(Attribute, Source, bSnapshot);
	TArray<FGameplayEffectAttributeCaptureDefinition> Options;
	Calculation->GetValidScopedModifierAttributeCaptureDefinitions(Options);
	const int32 OptionIndex = Options.Find(Capture);
	if (OptionIndex == INDEX_NONE)
	{
		RaiseScriptError(FString::Printf(TEXT("%s: %s is not a capture %s offers for scoped modifiers (GetScopedModifierCaptureOptions lists them)"),
			FunctionName, *Capture.ToSimpleString(), *Calculation->GetClass()->GetName()));
		return;
	}

	SetScopedModifierBackingData(*Effect, ExecutionIndex, ModifierIndex, LOCTEXT("SetScopedModifierCapture", "Set Scoped Modifier Backing Data"),
		// The calculation's own capture definition, as the backing data list stores it: equality compares only the attribute's property.
		[&Option = Options[OptionIndex]](FGameplayEffectExecutionScopedModifierInfo& Modifier)
		{
			Modifier.AggregatorType = EGameplayEffectScopedModifierAggregatorType::CapturedAttributeBacked;
			Modifier.CapturedAttribute = Option;
			Modifier.TransientAggregatorIdentifier = FGameplayTag::EmptyTag;
		});
}

void UGameplayAbilitiesEditorSubsystem::SetScopedModifierTemporaryVariable(UObject* GameplayEffect, int32 ExecutionIndex, int32 ModifierIndex, FGameplayTag Identifier)
{
	using namespace UE::GameplayAbilitiesEditor::Private;
	static const TCHAR* FunctionName = TEXT("SetScopedModifierTemporaryVariable");

	UGameplayEffect* Effect = ResolveGameplayEffectToEdit(GameplayEffect, FunctionName);
	const UGameplayEffectExecutionCalculation* Calculation = Effect ? GetExecutionCalculation(*Effect, ExecutionIndex, FunctionName) : nullptr;
	if (Calculation == nullptr || !IsValidScopedModifier(*Effect, ExecutionIndex, ModifierIndex, FunctionName))
	{
		return;
	}
	if (!Identifier.IsValid() || !Calculation->GetValidTransientAggregatorIdentifiers().HasTagExact(Identifier))
	{
		RaiseScriptError(FString::Printf(TEXT("%s: '%s' is not a temporary variable %s offers (GetScopedModifierTemporaryVariableOptions lists them)"),
			FunctionName, *Identifier.ToString(), *Calculation->GetClass()->GetName()));
		return;
	}

	SetScopedModifierBackingData(*Effect, ExecutionIndex, ModifierIndex, LOCTEXT("SetScopedModifierVariable", "Set Scoped Modifier Backing Data"),
		[&Identifier](FGameplayEffectExecutionScopedModifierInfo& Modifier)
		{
			Modifier.AggregatorType = EGameplayEffectScopedModifierAggregatorType::Transient;
			Modifier.CapturedAttribute = FGameplayEffectAttributeCaptureDefinition();
			Modifier.TransientAggregatorIdentifier = Identifier;
		});
}

#undef LOCTEXT_NAMESPACE
