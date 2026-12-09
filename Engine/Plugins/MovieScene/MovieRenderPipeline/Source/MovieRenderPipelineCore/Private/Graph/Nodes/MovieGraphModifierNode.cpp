// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Graph/Nodes/MovieGraphModifierNode.h"

#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphPin.h"
#include "Graph/MovieGraphUtils.h"
#include "MoviePipelineTelemetry.h"
#include "MovieRenderPipelineCoreModule.h"
#include "Styling/AppStyle.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieGraphModifierNode)

#define LOCTEXT_NAMESPACE "MovieGraph"

namespace UE::MovieGraph::Private
{
	namespace
	{
		void ReportModifierPinNameCollision(const FName InPinName, const UClass* InModifierClass, const FProperty* InModifierProperty)
		{
			// The property info is queried often (eg, by the editor UI), so only warn once per pin name. Only the game thread is tracked, which
			// is where the editor and graph evaluation query it.
			if (!IsInGameThread())
			{
				return;
			}

			static TSet<FName> ReportedPinNames;
			bool bIsAlreadyReported = false;
			ReportedPinNames.Add(InPinName, &bIsAlreadyReported);
			if (!bIsAlreadyReported)
			{
				UE_LOGF(LogMovieRenderPipeline, Warning,
					"Modifier property '%ls.%ls' can't be promoted to a pin: its pin name '%ls' is already used by another property on the same Modifier node.",
					*InModifierClass->GetName(), *InModifierProperty->GetName(), *InPinName.ToString());
			}
		}
	}
}

void UMovieGraphMergeableModifierContainer::Merge(const IMovieGraphTraversableObject* InSourceObject)
{
	const UMovieGraphMergeableModifierContainer* InSourceModifiers = Cast<UMovieGraphMergeableModifierContainer>(InSourceObject);
	checkf(InSourceModifiers, TEXT("UMovieGraphMergeableModifierContainer cannot merge with null or an object of another type."));

	// Modifiers that only exist on the source (eg, custom modifiers added with AddModifier()) need to be added to this container, otherwise
	// they would be dropped. The default modifiers already exist on every container.
	for (const TObjectPtr<UMovieGraphCollectionModifier>& SourceModifier : InSourceModifiers->Modifiers)
	{
		if (SourceModifier)
		{
			FindOrAddModifierForMerge(SourceModifier->GetClass());
		}
	}

	for (TObjectPtr<UMovieGraphCollectionModifier>& ModifierInstance : Modifiers)
	{
		// Find the equivalent modifier in the source modifier container
		if (UMovieGraphCollectionModifier* SourceModifier = ModifierInstance ? InSourceModifiers->FindModifier(ModifierInstance->GetClass()) : nullptr)
		{
			MergeProperties(ModifierInstance, SourceModifier);
		}
	}
}

TArray<TPair<FString, FString>> UMovieGraphMergeableModifierContainer::GetMergedProperties() const
{
	TArray<TPair<FString, FString>> MergedProperties;

	// Include properties from modifiers if they have a bOverride_* counterpart
	for (const TObjectPtr<UMovieGraphCollectionModifier>& ModifierInstance : Modifiers)
	{
		for (TFieldIterator<FProperty> PropertyIterator(ModifierInstance->GetClass()); PropertyIterator; ++PropertyIterator)
		{
			const FProperty* ModifierProperty = *PropertyIterator;

			// Exclude the bOverride_* properties
			if (!UMovieGraphConfig::FindOverridePropertyForRealProperty(ModifierInstance->GetClass(), ModifierProperty))
			{
				continue;
			}
			
			// Prefix the property name with the modifier name to distinguish it from properties on other modifiers
#if WITH_EDITOR
			const FString ModifierClassName = ModifierInstance->GetClass()->GetDisplayNameText().ToString();
#else
			const FString ModifierClassName = ModifierInstance->GetClass()->GetName();
#endif
			const FString PropertyName = FString::Printf(TEXT("%s / %s"), *ModifierClassName, *ModifierProperty->GetName());
			
			TPair<FString, FString>& NewMergedProperty = MergedProperties.Add_GetRef(TPair<FString, FString>(PropertyName, FString()));

			// Use a string value of the property
			ModifierProperty->ExportTextItem_InContainer(NewMergedProperty.Value, ModifierInstance, nullptr, nullptr, PPF_None);
		}
	}
	
	return MergedProperties;
}

UMovieGraphCollectionModifier* UMovieGraphMergeableModifierContainer::FindOrAddModifierForMerge(UClass* InModifierClass)
{
	if (!InModifierClass || !InModifierClass->IsChildOf<UMovieGraphCollectionModifier>() || InModifierClass->HasAnyClassFlags(CLASS_Abstract))
	{
		return nullptr;
	}

	if (UMovieGraphCollectionModifier* ExistingModifier = FindModifier(InModifierClass))
	{
		return ExistingModifier;
	}

	// Modifiers are owned by the node (see UMovieGraphModifierNode::AddModifier()), which is this container's outer
	UMovieGraphCollectionModifier* NewModifier = NewObject<UMovieGraphCollectionModifier>(GetOuter(), InModifierClass);

	// The class defaults may mark properties as overridden. Clear them so that a property is only marked as overridden once a value has been
	// merged into it (the same as how flattened nodes are initialized).
	for (TFieldIterator<FProperty> PropertyIterator(InModifierClass); PropertyIterator; ++PropertyIterator)
	{
		if (const FBoolProperty* OverrideProperty = UMovieGraphConfig::FindOverridePropertyForRealProperty(InModifierClass, *PropertyIterator))
		{
			OverrideProperty->SetPropertyValue_InContainer(NewModifier, false);
		}
	}

	Modifiers.Add(NewModifier);
	return NewModifier;
}

UMovieGraphCollectionModifier* UMovieGraphMergeableModifierContainer::FindModifier(const UClass* InModifierClass) const
{
	const TObjectPtr<UMovieGraphCollectionModifier>* FoundModifier = Modifiers.FindByPredicate([InModifierClass](const TObjectPtr<UMovieGraphCollectionModifier>& Modifier)
	{
		return Modifier && (Modifier->GetClass() == InModifierClass);
	});

	return FoundModifier ? *FoundModifier : nullptr;
}

void UMovieGraphMergeableModifierContainer::MergeProperties(const TObjectPtr<UMovieGraphCollectionModifier>& InDestModifier, const TObjectPtr<UMovieGraphCollectionModifier>& InSourceModifier)
{
	for (TFieldIterator<FProperty> PropertyIterator(InDestModifier->GetClass()); PropertyIterator; ++PropertyIterator)
	{
		const FProperty* ModifierProperty = *PropertyIterator;
		const FBoolProperty* OverrideProp = UMovieGraphConfig::FindOverridePropertyForRealProperty(InSourceModifier->GetClass(), ModifierProperty);

		// Only consider properties which have a bOverride_* counterpart
		if (!OverrideProp)
		{
			continue;
		}

		// The graph is evaluated in reverse (Outputs to Inputs) so if this property has already been overridden on the dest, ignore the value.
		if (OverrideProp->GetPropertyValue_InContainer(InDestModifier))
		{
			continue;
		}

		// Set the value if the source has an override
		if (OverrideProp->GetPropertyValue_InContainer(InSourceModifier))
		{
			ModifierProperty->CopyCompleteValue_InContainer(InDestModifier, InSourceModifier);

			// Set the override indicator on the destination
			OverrideProp->SetPropertyValue_InContainer(InDestModifier, true);
		}
	}
}

UMovieGraphModifierNode::UMovieGraphModifierNode()
{
	ModifiersContainer = CreateDefaultSubobject<UMovieGraphMergeableModifierContainer>(TEXT("Modifiers"));
	
	// Add some default modifiers
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		AddModifier(UMovieGraphRenderPropertyModifier::StaticClass());
		AddModifier(UMovieGraphMaterialModifier::StaticClass());
	}
}

#if WITH_EDITOR
FText UMovieGraphModifierNode::GetNodeTitle(const bool bGetDescriptive) const
{
	static const FText ModifierNodeName = LOCTEXT("NodeName_Modifier", "Modifier");
	static const FText ModifierNodeDescription = LOCTEXT("NodeDescription_Modifier", "Modifier\n{0}");
	
	const FString ModifierNameDisp = ModifierName.IsEmpty() ? LOCTEXT("NodeNoNameWarning_Modifier", "NO NAME").ToString() : ModifierName;

	if (bGetDescriptive)
	{
		return FText::Format(ModifierNodeDescription, FText::FromString(ModifierNameDisp));
	}

	return ModifierNodeName;
}

FText UMovieGraphModifierNode::GetMenuCategory() const
{
	return LOCTEXT("CollectionNode_Category", "Utility");
}

FLinearColor UMovieGraphModifierNode::GetNodeTitleColor() const
{
	static const FLinearColor ModifierNodeColor = FLinearColor(0.6f, 0.113f, 0.113f);
	return ModifierNodeColor;
}

FSlateIcon UMovieGraphModifierNode::GetIconAndTint(FLinearColor& OutColor) const
{
	static const FSlateIcon ModifierIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit");

	OutColor = FLinearColor::White;
	return ModifierIcon;
}

void UMovieGraphModifierNode::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// Broadcast a node-changed delegate so that the node title's UI gets updated.
	if ((PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UMovieGraphModifierNode, ModifierName)) ||
		(PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UMovieGraphModifierNode, bOverride_ModifierName)))
	{
		OnNodeChangedDelegate.Broadcast(this);
	}
}
#endif // WITH_EDITOR

FString UMovieGraphModifierNode::GetNodeInstanceName() const
{
	return ModifierName;
}

void UMovieGraphModifierNode::UpdateTelemetry(FMoviePipelineShotRenderTelemetry* InTelemetry) const
{
	InTelemetry->bUsesModifier = true;
}

TArray<FMovieGraphPropertyInfo> UMovieGraphModifierNode::GetOverrideablePropertyInfo() const
{
	TArray<FMovieGraphPropertyInfo> PropertyInfo = Super::GetOverrideablePropertyInfo();

	TSet<FName> PinNames;
	PinNames.Reserve(PropertyInfo.Num());
	for (const FMovieGraphPropertyInfo& Info : PropertyInfo)
	{
		PinNames.Add(Info.Name);
	}

	// The modifier properties live on instanced sub-objects, so they are not found by the base implementation. Expose each promotable property
	// of each modifier, keyed by modifier class and property name (only one modifier of each class can be on the node).
	ForEachPromotableModifierProperty([&PropertyInfo, &PinNames](UMovieGraphCollectionModifier* InModifier, const FProperty* InProperty, const FName InPinName)
	{
		// A node property with the same name keeps its pin
		bool bIsAlreadyListed = false;
		PinNames.Add(InPinName, &bIsAlreadyListed);
		if (bIsAlreadyListed)
		{
			UE::MovieGraph::Private::ReportModifierPinNameCollision(InPinName, InModifier->GetClass(), InProperty);
			return true;
		}

		FMovieGraphPropertyInfo& Info = PropertyInfo.AddDefaulted_GetRef();
		Info.Name = InPinName;
		Info.bIsDynamicProperty = true;
		Info.ValueType = UE::MovieGraph::GetValueTypeFromProperty(InProperty, Info.ValueTypeObject);

#if WITH_EDITOR
		// These need to be deterministic (no instance data, and the same in every editor language), since the editor compares the saved
		// exposed property info with the overrideable property info for equality
		const FText ModifierDisplayName = InModifier->GetModifierName();
		const FText PropertyDisplayName = InProperty->GetDisplayNameText();
		Info.ContextMenuName = FText::Format(LOCTEXT("ModifierPropertyContextMenuName", "[{0}] {1}"), ModifierDisplayName, PropertyDisplayName);

		FString PromotionName = ModifierDisplayName.BuildSourceString() + PropertyDisplayName.BuildSourceString();
		PromotionName.RemoveSpacesInline();
		Info.PromotionName = FName(PromotionName);
#endif
		return true;
	});

	return PropertyInfo;
}

bool UMovieGraphModifierNode::GetCustomPromotionDefaultValue(const FMovieGraphPropertyInfo& InPropertyInfo, FString& OutSerializedValue) const
{
	UMovieGraphCollectionModifier* Modifier = nullptr;
	const FProperty* ModifierProperty = nullptr;
	if (ParseModifierPropertyPinName(InPropertyInfo.Name, Modifier, ModifierProperty))
	{
		// Promote with the modifier's current value, the same as native properties. If the property isn't overridden, connecting the pin starts
		// overriding it (with this value, until the variable is changed).
		OutSerializedValue.Reset();
		ModifierProperty->ExportTextItem_InContainer(OutSerializedValue, Modifier, nullptr, Modifier, PPF_None);
		return true;
	}

	return Super::GetCustomPromotionDefaultValue(InPropertyInfo, OutSerializedValue);
}

void UMovieGraphModifierNode::ApplyExposedSubObjectPropertiesForFlattening(UMovieGraphSettingNode* InFlattenedNode, const FMovieGraphEvaluationContext& InEvaluationContext) const
{
	Super::ApplyExposedSubObjectPropertiesForFlattening(InFlattenedNode, InEvaluationContext);

	UMovieGraphModifierNode* FlattenedModifierNode = CastChecked<UMovieGraphModifierNode>(InFlattenedNode);

	for (const FMovieGraphPropertyInfo& ExposedInfo : ExposedPropertyInfo)
	{
		UMovieGraphCollectionModifier* SourceModifier = nullptr;
		const FProperty* ModifierProperty = nullptr;
		if (!ParseModifierPropertyPinName(ExposedInfo.Name, SourceModifier, ModifierProperty))
		{
			continue;
		}

		UClass* ModifierClass = SourceModifier->GetClass();
		const FBoolProperty* OverrideProperty = UMovieGraphConfig::FindOverridePropertyForRealProperty(ModifierClass, ModifierProperty);
		UMovieGraphCollectionModifier* DestModifier = FlattenedModifierNode->ModifiersContainer->FindOrAddModifierForMerge(ModifierClass);
		if (!OverrideProperty || !DestModifier)
		{
			continue;
		}

		// The graph is evaluated in reverse (Outputs to Inputs), so if the property is already overridden, a downstream node has priority
		if (OverrideProperty->GetPropertyValue_InContainer(DestModifier))
		{
			continue;
		}

		// If the pin is not connected (or its value can't be resolved), this node's own value (if overridden) is merged in as usual
		FString ResolvedValue;
		if (!UE::MovieGraph::ResolveExposedPinValue(this, ExposedInfo.Name, InEvaluationContext, ResolvedValue))
		{
			continue;
		}

		if (ModifierProperty->ImportText_InContainer(*ResolvedValue, DestModifier, DestModifier, PPF_None))
		{
			// The merge for this node runs after this, and skips properties that are already overridden, so the pin value wins over this node's
			// own value
			OverrideProperty->SetPropertyValue_InContainer(DestModifier, true);
		}
		else
		{
			UE_LOGF(LogMovieRenderPipeline, Warning, "Modifier node '%ls': could not apply the value '%ls' supplied to pin '%ls'.",
				*ModifierName, *ResolvedValue, *ExposedInfo.Name.ToString());
		}
	}
}

FName UMovieGraphModifierNode::GetModifierPropertyPinName(TSubclassOf<UMovieGraphCollectionModifier> InModifierClass, const FName& InPropertyName)
{
	UClass* ModifierClass = InModifierClass.Get();
	if (!ModifierClass)
	{
		UE::MovieGraph::ReportScriptError(FString::Printf(TEXT("%hs: No modifier class was provided."), __FUNCTION__));
		return NAME_None;
	}

	const FProperty* ModifierProperty = FindFProperty<FProperty>(ModifierClass, InPropertyName);
	const FName PinName = GetModifierPropertyPinNameIfPromotable(ModifierClass, ModifierProperty);
	if (PinName.IsNone())
	{
		UE::MovieGraph::ReportScriptError(FString::Printf(
			TEXT("%hs: '%s' is not a promotable property of modifier class '%s'. Promotable properties are editable and have a bOverride_ property. Use the C++ property name (eg, 'bIsHidden')."),
			__FUNCTION__, *InPropertyName.ToString(), *ModifierClass->GetName()));
	}

	return PinName;
}

FName UMovieGraphModifierNode::GetModifierPropertyPinNameIfPromotable(UClass* InModifierClass, const FProperty* InProperty)
{
	if (!InModifierClass || !InProperty || !InModifierClass->IsChildOf<UMovieGraphCollectionModifier>())
	{
		return NAME_None;
	}

	// The same rules as for properties on the node (see UMovieGraphNode::GetOverrideablePropertyInfo()). Arrays and fixed-size arrays are
	// excluded because pins carry a single value (GetValueTypeFromProperty() maps an array to its element type, and rejects sets and maps).
	if (!InProperty->HasAnyPropertyFlags(CPF_Edit) || InProperty->HasAnyPropertyFlags(CPF_EditConst) || (InProperty->ArrayDim != 1)
		|| InProperty->IsA<FArrayProperty>())
	{
		return NAME_None;
	}

	if (!UMovieGraphConfig::FindOverridePropertyForRealProperty(InModifierClass, InProperty))
	{
		return NAME_None;
	}

	TObjectPtr<const UObject> ValueTypeObject;
	if (UE::MovieGraph::GetValueTypeFromProperty(InProperty, ValueTypeObject) == EMovieGraphValueType::None)
	{
		return NAME_None;
	}

	// This format is saved in graphs (exposed property info, pins, and edges), so it must not change
	return FName(FString::Printf(TEXT("%s_%s"), *InModifierClass->GetName(), *InProperty->GetName()));
}

bool UMovieGraphModifierNode::ParseModifierPropertyPinName(const FName& InPinName, UMovieGraphCollectionModifier*& OutModifier, const FProperty*& OutProperty) const
{
	OutModifier = nullptr;
	OutProperty = nullptr;

	if (InPinName.IsNone())
	{
		return false;
	}

	// Match against the modifiers on this node, rather than splitting the name, since class and property names can contain underscores
	ForEachPromotableModifierProperty([&InPinName, &OutModifier, &OutProperty](UMovieGraphCollectionModifier* InModifier, const FProperty* InProperty, const FName InCandidatePinName)
	{
		if (InCandidatePinName != InPinName)
		{
			return true;
		}

		OutModifier = InModifier;
		OutProperty = InProperty;
		return false;
	});

	return OutModifier != nullptr;
}

void UMovieGraphModifierNode::ForEachPromotableModifierProperty(TFunctionRef<bool(UMovieGraphCollectionModifier* InModifier, const FProperty* InProperty, const FName InPinName)> InFunction) const
{
	// Underscores in class and property names can make two pin names identical (eg, class Foo with property Bar_Baz, and class Foo_Bar with
	// property Baz). The first one keeps the pin, so a pin never drives a different property than the one listed for it.
	TSet<FName> VisitedPinNames;
	for (const TObjectPtr<UMovieGraphCollectionModifier>& Modifier : ModifiersContainer->Modifiers)
	{
		if (!Modifier)
		{
			continue;
		}

		UClass* ModifierClass = Modifier->GetClass();
		for (TFieldIterator<FProperty> PropertyIterator(ModifierClass); PropertyIterator; ++PropertyIterator)
		{
			const FProperty* ModifierProperty = *PropertyIterator;
			const FName PinName = GetModifierPropertyPinNameIfPromotable(ModifierClass, ModifierProperty);
			if (PinName.IsNone())
			{
				continue;
			}

			bool bIsAlreadyVisited = false;
			VisitedPinNames.Add(PinName, &bIsAlreadyVisited);
			if (bIsAlreadyVisited)
			{
				UE::MovieGraph::Private::ReportModifierPinNameCollision(PinName, ModifierClass, ModifierProperty);
				continue;
			}

			if (!InFunction(Modifier, ModifierProperty, PinName))
			{
				return;
			}
		}
	}
}

FName UMovieGraphModifierNode::GetModifierPropertyPinNameOnNode(const UMovieGraphModifierBase* InModifier, const FProperty* InProperty) const
{
	FName FoundPinName = NAME_None;
	if (!InModifier || !InProperty)
	{
		return FoundPinName;
	}

	ForEachPromotableModifierProperty([InModifier, InProperty, &FoundPinName](UMovieGraphCollectionModifier* InCandidateModifier, const FProperty* InCandidateProperty, const FName InPinName)
	{
		if ((InCandidateModifier != InModifier) || (InCandidateProperty != InProperty))
		{
			return true;
		}

		FoundPinName = InPinName;
		return false;
	});

	return FoundPinName;
}

UMovieGraphCollectionModifier* UMovieGraphModifierNode::GetModifier(TSubclassOf<UMovieGraphCollectionModifier> ModifierType) const
{
	return ModifiersContainer->FindModifier(ModifierType);
}

const TArray<UMovieGraphCollectionModifier*>& UMovieGraphModifierNode::GetModifiers() const
{
	return ModifiersContainer->Modifiers;
}

TArray<UMovieGraphModifierBase*> UMovieGraphModifierNode::GetAllModifiers() const
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const TArray<UMovieGraphCollectionModifier*>& Modifiers = GetModifiers();
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	
	TArray<UMovieGraphModifierBase*> BaseModifiers;
	for (UMovieGraphCollectionModifier* CollectionModifier : Modifiers)
	{
		BaseModifiers.Add(Cast<UMovieGraphModifierBase>(CollectionModifier));
	}
	
	return BaseModifiers;
}

UMovieGraphCollectionModifier* UMovieGraphModifierNode::AddModifier(TSubclassOf<UMovieGraphCollectionModifier> ModifierType)
{
	// Don't add duplicate modifiers
	if (ModifiersContainer->FindModifier(ModifierType))
	{
		return nullptr;
	}

#if WITH_EDITOR
	// The container is modified too, so that undo restores the modifiers along with the node's pins
	Modify();
	ModifiersContainer->Modify();
#endif

	if (const UClass* ModifierClass = ModifierType.Get())
	{
		UMovieGraphCollectionModifier* NewModifier = NewObject<UMovieGraphCollectionModifier>(this, ModifierType, ModifierClass->GetFName(), RF_Transactional);
		ModifiersContainer->Modifiers.Add(NewModifier);

		return NewModifier;
	}

	return nullptr;
}

bool UMovieGraphModifierNode::RemoveModifier(TSubclassOf<UMovieGraphCollectionModifier> ModifierType)
{
#if WITH_EDITOR
	// The container is modified too, so that undo restores the modifiers along with the node's pins
	Modify();
	ModifiersContainer->Modify();
#endif

	// Find the modifier's promoted properties before the modifier is removed (pin names are matched against the modifiers on the node)
	TArray<FName> PinNamesToUnpromote;
	ForEachPromotableModifierProperty([this, &ModifierType, &PinNamesToUnpromote](UMovieGraphCollectionModifier* InModifier, const FProperty* InProperty, const FName InPinName)
	{
		const bool bIsExposed = ExposedPropertyInfo.ContainsByPredicate([&InPinName](const FMovieGraphPropertyInfo& ExposedInfo)
		{
			return ExposedInfo.Name == InPinName;
		});

		if ((InModifier->GetClass() == ModifierType) && bIsExposed)
		{
			PinNamesToUnpromote.Add(InPinName);
		}

		return true;
	});

	const int32 NumRemoved = ModifiersContainer->Modifiers.RemoveAll([&ModifierType](const TObjectPtr<UMovieGraphCollectionModifier>& Modifier)
	{
		return Modifier && (Modifier->GetClass() == ModifierType);
	});

	if (!PinNamesToUnpromote.IsEmpty())
	{
		for (const FName& PinName : PinNamesToUnpromote)
		{
			if (UMovieGraphPin* Pin = GetInputPin(PinName))
			{
				Pin->BreakAllEdges();
			}

			ExposedPropertyInfo.RemoveAll([&PinName](const FMovieGraphPropertyInfo& ExposedInfo)
			{
				return ExposedInfo.Name == PinName;
			});
		}

		UpdatePins();
	}

	return NumRemoved > 0;
}

void UMovieGraphModifierNode::AddCollection(const FName& InCollectionName)
{
#if WITH_EDITOR
	Modify();
#endif
	
	if (InCollectionName == NAME_None)
	{
		return;
	}

	Collections.AddUnique(InCollectionName);
}

bool UMovieGraphModifierNode::RemoveCollection(const FName& InCollectionName)
{
#if WITH_EDITOR
	Modify();
#endif

	// Remove from disabled collections (in case this collection was disabled when it was deleted)
	DisabledCollections.Remove(InCollectionName);
	
	return Collections.Remove(InCollectionName) > 0;
}

const TArray<FName>& UMovieGraphModifierNode::GetCollections() const
{
	return Collections;
}

TArray<FName> UMovieGraphModifierNode::GetAllCollections() const
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	return GetCollections();
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

bool UMovieGraphModifierNode::SupportsCollections() const
{
	return true;
}

void UMovieGraphModifierNode::SetCollectionEnabled(const FName& InCollectionName, const bool bIsCollectionEnabled)
{
#if WITH_EDITOR
	Modify();
#endif
	
	if (bIsCollectionEnabled)
	{
		DisabledCollections.Remove(InCollectionName);
	}
	else
	{
		DisabledCollections.Add(InCollectionName);
	}
}

bool UMovieGraphModifierNode::IsCollectionEnabled(const FName& InCollectionName) const
{
	return !DisabledCollections.Contains(InCollectionName);
}

#undef LOCTEXT_NAMESPACE // "MovieGraph"
