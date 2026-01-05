// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/Nodes/MovieGraphClassPropertyModifier.h"

#include "Engine/World.h"
#include "Graph/MovieGraphValueUtils.h"
#include "Graph/Nodes/MovieGraphLightModifierNode.h"
#include "Kismet/GameplayStatics.h"
#include "MovieRenderPipelineCoreModule.h"

FMovieGraphPropertyReference::FMovieGraphPropertyReference(
	const TObjectPtr<UClass>& InPropertyClass,
	const TSubclassOf<UActorComponent>& InComponentClass,
	const FName& InPropertyName,
	FProperty* InProperty)
	: PropertyClass(InPropertyClass)
	, ComponentClass(InComponentClass)
	, PropertyName(InPropertyName)
	, Property(InProperty)
{
	PopulateDerivedData();
}

EMovieGraphValueType FMovieGraphPropertyReference::GetValueType() const
{
	return ValueType;
}

UObject* FMovieGraphPropertyReference::GetValueTypeObject() const
{
	return ValueTypeObject.Get();
}

FProperty* FMovieGraphPropertyReference::GetProperty() const
{
	return Property;
}

FName FMovieGraphPropertyReference::GetPropertyName() const
{
	return PropertyName;
}

TSubclassOf<AActor> FMovieGraphPropertyReference::GetPropertyClass() const
{
	return PropertyClass;
}

TSubclassOf<UActorComponent> FMovieGraphPropertyReference::GetComponentClass() const
{
	return ComponentClass;
}

bool FMovieGraphPropertyReference::IsValidProperty() const
{
	return !!Property && PropertyClass.Get() && !PropertyName.IsNone();
}

void FMovieGraphPropertyReference::PostSerialize(const FArchive& Ar)
{
	if (Ar.IsLoading())
	{
		// FProperty cannot be serialized, so we re-derive it upon loading (and any other calculated members)
		PopulateDerivedData();
	}
}

void FMovieGraphPropertyReference::PopulateDerivedData()
{
	// If the property is part of a component, use the component as the container property; otherwise, use the class.
	if (!Property)
	{
		if (ComponentClass.Get())
		{
			Property = FindFProperty<FProperty>(ComponentClass.Get(), PropertyName);
		}
		else if (PropertyClass.Get())
		{
			Property = FindFProperty<FProperty>(PropertyClass.Get(), PropertyName);
		}
	}

	if (!Property)
	{
		UE_LOG(LogMovieRenderPipeline, Warning, TEXT("Could not find property with name [%s]. Functionality relating to this property may be broken."), *PropertyName.ToString());
	}

	if (Property)
	{
		UE::MovieGraph::ValueUtils::GetTypesForFProperty(Property, ValueType, ValueTypeObject);
	}
}

UMovieGraphClassPropertyModifier::UMovieGraphClassPropertyModifier()
{
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		UpdatedPropertyValuesView = NewObject<UMovieGraphMutableValueView>(this, TEXT("UpdatedPropertyValuesView"));
		UpdatedPropertyValuesView->ViewProperties(&UpdatedPropertyValues);

		PreviousPropertyValuesView = NewObject<UMovieGraphMutableValueView>(this, TEXT("PreviousPropertyValuesView"));
		PreviousPropertyValuesView->ViewProperties(&PreviousPropertyValues);
	}
}

void UMovieGraphClassPropertyModifier::ApplyModifier(const UWorld* World)
{
	TArray<TSubclassOf<AActor>> TargetActorClasses;
	PropertiesToModifyByActorClass.GetKeys(TargetActorClasses);

	// Keep track of the components that were updated; they need their render state marked as dirty so the render thread gets the update(s).
	TArray<UActorComponent*> DirtiedComponents;

	for (const TObjectPtr<UMovieGraphCollection>& Collection : Collections)
	{
		if (!Collection)
		{
			continue;
		}

		FMovieGraphEvaluationResult EvaluationResult = Collection->EvaluateActorsAndComponents(World);

		for (const TObjectPtr<AActor>& MatchingActor : EvaluationResult.MatchingActors)
		{
			UClass* ActorClass = MatchingActor->GetClass();

			// The modifier only applies to specific actor types
			if (!TargetActorClasses.Contains(ActorClass))
			{
				continue;
			}

			for (const FMovieGraphPropertyReference& PropertyReference : PropertiesToModifyByActorClass[ActorClass])
			{
				// If the property is part of a component, use the component as the container property; otherwise, use the actor itself.
				UObject* PropertyContainer = nullptr;
				if (PropertyReference.GetComponentClass())
				{
					PropertyContainer = MatchingActor->GetComponentByClass(PropertyReference.GetComponentClass());
					DirtiedComponents.Add(Cast<UActorComponent>(PropertyContainer));
				}
				else
				{
					PropertyContainer = MatchingActor;
				}

				if (!PropertyContainer)
				{
					continue;
				}

				// TODO: Ideally the below export/import aren't string based, but that would require a lot of specialized code in order to
				// properly handle every type. This will do for now, but could potentially be optimized in the future if this is a bottleneck
				// or causes issues.

				// Cache the current value so it can be restored later
				FString CurrentValue;
				PropertyReference.GetProperty()->ExportTextItem_InContainer(CurrentValue, PropertyContainer, nullptr, nullptr, PPF_None);
				PreviousPropertyValuesView->SetValueSerializedString(PropertyReference.AuxPropertyName, CurrentValue);
				ModifiedProperties.Add({ PropertyContainer, PropertyReference });
				
				// Set the property to its new value
				const FString PropertyValue = UpdatedPropertyValuesView->GetValueSerializedString(PropertyReference.AuxPropertyName);
				PropertyReference.GetProperty()->ImportText_InContainer(*PropertyValue, PropertyContainer, PropertyContainer, 0);
			}
		}
	}

	// The render thread needs the updates that were made here.
	for (UActorComponent* DirtyComponent : DirtiedComponents)
	{
		if (DirtyComponent)
		{
			DirtyComponent->MarkRenderStateDirty();
		}
	}
}

void UMovieGraphClassPropertyModifier::UndoModifier()
{
	for (const TPair<UObject*, FMovieGraphPropertyReference>& ModifiedPropertyPair : ModifiedProperties)
	{
		UObject* ModifiedObject = ModifiedPropertyPair.Key;
		const FMovieGraphPropertyReference& ModifiedPropertyReference = ModifiedPropertyPair.Value;
		const FProperty* ModifiedProperty = ModifiedPropertyPair.Value.GetProperty();

		if (ModifiedProperty && ModifiedObject)
		{
			// Restore the property value to what it was prior to being updated by the modifier
			const FString PreviousValue = PreviousPropertyValuesView->GetValueSerializedString(ModifiedPropertyReference.AuxPropertyName);
			ModifiedProperty->ImportText_InContainer(*PreviousValue, ModifiedObject, ModifiedObject, 0);

			// Ensure the render thread gets this update
			if (UActorComponent* ActorComponent = Cast<UActorComponent>(ModifiedObject))
			{
				ActorComponent->MarkRenderStateDirty();
			}
		}
	}

	ModifiedProperties.Reset();
}

FText UMovieGraphClassPropertyModifier::GetModifierName()
{
	static const FText ModifierName = NSLOCTEXT("MovieGraph", "ClassPropertyModifierName", "Class Property");
	return ModifierName;
}

FMovieGraphPropertyReference UMovieGraphClassPropertyModifier::MakePropertyReference(
	UClass* InPropertyClass,
	const TSubclassOf<UActorComponent>& InComponentClass,
	const FName& InPropertyName)
{
	return FMovieGraphPropertyReference(InPropertyClass, InComponentClass, InPropertyName);
}

void UMovieGraphClassPropertyModifier::AddProperties(const TArray<FMovieGraphPropertyReference>& InProperties)
{
	TArray<FMovieGraphValueViewProperty> PropertiesToAdd;

	PropertiesToAdd.Reserve(InProperties.Num());

	// Intentionally iterated by value instead of reference. The AuxPropertyName needs to be added to the reference, and the reference will be
	// copied anyway when added to the PropertiesToModify array.
	for (FMovieGraphPropertyReference PropertyReference : InProperties)
	{
		if (!PropertyReference.IsValidProperty())
		{
			continue;
		}

		// Populate the AuxPropertyName; this is the "internal" name of the property within the modifier which is used in the property bags.
		PropertyReference.AuxPropertyName = GetInternalPropertyName(PropertyReference);

		// Batch up this property to be added to the internal property bags.
		PropertiesToAdd.Emplace(FMovieGraphValueViewProperty(
			PropertyReference.AuxPropertyName, PropertyReference.GetValueType(), PropertyReference.GetValueTypeObject(), {}));

		PropertiesToModifyByActorClass.FindOrAdd(PropertyReference.GetPropertyClass()).Add(PropertyReference);
	}

	// With all the data about the properties found, add all of them in one batch for efficiency.
	UpdatedPropertyValuesView->AddProperties(PropertiesToAdd);
	PreviousPropertyValuesView->AddProperties(PropertiesToAdd);
}

FName UMovieGraphClassPropertyModifier::GetPropertyNameForSettingCustomValue(const FMovieGraphPropertyReference& InPropertyReference)
{
	return GetInternalPropertyName(InPropertyReference);
}

UMovieGraphFixedValueView* UMovieGraphClassPropertyModifier::GetPropertiesForSettingValues()
{
	if (!UserFacingPropertiesView)
	{
		UserFacingPropertiesView = NewObject<UMovieGraphFixedValueView>(this, TEXT("UserFacingPropertiesView"));
		UserFacingPropertiesView->ViewProperties(&UpdatedPropertyValues);
	}

	return UserFacingPropertiesView;
}

FName UMovieGraphClassPropertyModifier::GetInternalPropertyName(const FMovieGraphPropertyReference& InPropertyReference)
{
	// If the property reference includes a component, that needs to be included in the property name in order to properly disambiguate it.
	// Otherwise, using the class name is sufficient.

	if (InPropertyReference.GetComponentClass().Get() && InPropertyReference.GetPropertyClass())
	{
		return FName(FString::Format(TEXT("{0}_{1}_{2}"), {
			InPropertyReference.GetPropertyClass()->GetName(),
			InPropertyReference.GetComponentClass()->GetName(),
			InPropertyReference.GetPropertyName().ToString() }));
	}

	if (InPropertyReference.GetPropertyClass())
	{
		return FName(FString::Format(TEXT("{0}_{1}"), {
			InPropertyReference.GetPropertyClass()->GetName(),
			InPropertyReference.GetPropertyName().ToString() }));
	}

	UE_LOG(LogMovieRenderPipeline, Warning, TEXT("Attempting to modify a property via the Property Modifier with an invalid actor class and/or component class."));

	return FName(TEXT("INVALID"));
}
