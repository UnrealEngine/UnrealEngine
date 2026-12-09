// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Graph/Nodes/MovieGraphApplyCVarPresetNode.h"

#include "ConsoleVariablesAsset.h"
#include "Graph/MovieGraphConfig.h"
#include "MoviePipelineTelemetry.h"
#include "MovieRenderPipelineCoreModule.h"
#include "Sections/MovieSceneConsoleVariableTrackInterface.h"
#include "Styling/AppStyle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieGraphApplyCVarPresetNode)

namespace UE::MovieGraph::Private::ApplyCVarPresetNode
{
namespace
{
	/** Gets the name of the variable created when the preset is promoted, which keeps the name the deprecated property had. */
	FName GetPresetPromotionName()
	{
		static const FName PresetPromotionName(TEXT("ConsoleVariablePreset"));
		return PresetPromotionName;
	}

	/** Gets the cvars in the preset. UConsoleVariablesAsset only exposes them through the (non-const) interface. */
	TArray<TTuple<FString, FString>> GetConsoleVariables(UConsoleVariablesAsset* InPreset, const bool bInOnlyIncludeChecked)
	{
		TArray<TTuple<FString, FString>> ConsoleVariables;
		if (IMovieSceneConsoleVariableTrackInterface* PresetInterface = InPreset)
		{
			PresetInterface->GetConsoleVariablesForTrack(bInOnlyIncludeChecked, ConsoleVariables);
		}

		return ConsoleVariables;
	}

	bool IsPresetPropertyInfo(const FMovieGraphPropertyInfo& InPropertyInfo)
	{
		return !InPropertyInfo.bIsDynamicProperty && (InPropertyInfo.Name == GET_MEMBER_NAME_CHECKED(UMovieGraphApplyCVarPresetNode, ConsoleVariablePresetAsset));
	}
}
}

UConsoleVariablesAsset* UMovieGraphApplyCVarPresetNode::GetPresetAsset() const
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (UConsoleVariablesAsset* DeprecatedPreset = Cast<UConsoleVariablesAsset>(ConsoleVariablePreset.GetObject()))
	{
		return DeprecatedPreset;
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	return ConsoleVariablePresetAsset;
}

FString UMovieGraphApplyCVarPresetNode::GetNodeInstanceName() const
{
	// Flattening merges nodes of the same class that share an instance name, so nodes that apply the same preset are normally merged into
	// one. When the preset is exposed as a pin, each node can get a different preset from the variable connected to it, so merging would
	// drop all but one of them. Give each such node a unique name to prevent that: its path, since duplicated graphs keep their nodes' GUIDs.
	if (ExposedPropertyInfo.ContainsByPredicate(&UE::MovieGraph::Private::ApplyCVarPresetNode::IsPresetPropertyInfo))
	{
		return GetPathName();
	}

	const UConsoleVariablesAsset* Preset = GetPresetAsset();
	return Preset ? Preset->GetName() : FString();
}

EMovieGraphBranchRestriction UMovieGraphApplyCVarPresetNode::GetBranchRestriction() const
{
	return EMovieGraphBranchRestriction::Globals;
}

void UMovieGraphApplyCVarPresetNode::UpdateTelemetry(FMoviePipelineShotRenderTelemetry* InTelemetry) const
{
	if (GetPresetAsset())
	{
		InTelemetry->bUsesConsoleVariablePreset = true;
	}
}

TArray<FMovieGraphPropertyInfo> UMovieGraphApplyCVarPresetNode::GetOverrideablePropertyInfo() const
{
	TArray<FMovieGraphPropertyInfo> PropertyInfo = Super::GetOverrideablePropertyInfo();

	for (FMovieGraphPropertyInfo& Info : PropertyInfo)
	{
		if (UE::MovieGraph::Private::ApplyCVarPresetNode::IsPresetPropertyInfo(Info))
		{
			Info.ContextMenuName = NSLOCTEXT("MovieGraphNodes", "ApplyCVarPresetNode_PresetPromotionContextMenuName", "Console Variable Preset");
			Info.PromotionName = UE::MovieGraph::Private::ApplyCVarPresetNode::GetPresetPromotionName();
			continue;
		}

		if (!Info.bIsDynamicProperty)
		{
			continue;
		}

		Info.ContextMenuName = FText::Format(NSLOCTEXT("MovieGraphNodes", "ApplyCVarPresetNode_ValuePromotionContextMenuName", "Value ({0})"), FText::FromName(Info.Name));
		Info.PromotionName = Info.Name;
	}

	return PropertyInfo;
}

TArray<FPropertyBagPropertyDesc> UMovieGraphApplyCVarPresetNode::GetDynamicPropertyDescriptions() const
{
	static const FName HideInActiveRenderSettingsMetaDataKey(TEXT("HideInActiveRenderSettings"));
	
	TArray<FPropertyBagPropertyDesc> CvarDescs;

	// No dynamic properties if the console variable preset has not yet been chosen or is invalid
	UConsoleVariablesAsset* Preset = GetDynamicPropertySchemaPreset();
	if (!Preset)
	{
		return CvarDescs;
	}

	constexpr bool bOnlyIncludeChecked = true;
	const TArray<TTuple<FString, FString>> ConsoleVariables = UE::MovieGraph::Private::ApplyCVarPresetNode::GetConsoleVariables(Preset, bOnlyIncludeChecked);

	// Add in properties which correspond to the cvars within the preset
	for (const TTuple<FString, FString>& CVarPair : ConsoleVariables)
	{
		const FName CVarName = FName(CVarPair.Key);

		// Flattening treats any property whose name matches a dynamic property as dynamic, so a cvar named like one of this node's own
		// properties (eg, ConsoleVariablePresetAsset) would hijack that property
		if (FindFProperty<FProperty>(GetClass(), CVarName))
		{
			continue;
		}

		// Hide these dynamic properties in the Active Render Settings. They will not show correct values if they're not connected to a variable.
		// Cvars still need to be fully resolved, and these properties are not the place for that.
		FPropertyBagPropertyDesc NewDesc(CVarName, EPropertyBagPropertyType::Float);
#if WITH_EDITOR
		NewDesc.MetaData.Add(FPropertyBagPropertyDescMetaData(HideInActiveRenderSettingsMetaDataKey, FString()));
#endif
		CvarDescs.Add(MoveTemp(NewDesc));

		// Need a bOverride_* property in order for this to be picked up properly by graph evaluation
		const FString OverrideName = FString::Printf(TEXT("bOverride_%s"), *CVarName.ToString());
		FPropertyBagPropertyDesc OverrideDesc(FName(OverrideName), EPropertyBagPropertyType::Bool);
		CvarDescs.Add(MoveTemp(OverrideDesc));
	}

	return CvarDescs;
}

bool UMovieGraphApplyCVarPresetNode::GetDynamicPropertyValue(const FName PropertyName, FString& OutValue)
{
	// This node uses dynamic properties to enable cvars within the preset to be promoted to pins. However, the DynamicProperties property bag does
	// not track the value of the cvars within the preset (that would be a syncing nightmare). Instead, resolve the value of the cvar on-demand here.

	constexpr bool bOnlyIncludeChecked = true;
	const TArray<TTuple<FString, FString>> ConsoleVariables =
		UE::MovieGraph::Private::ApplyCVarPresetNode::GetConsoleVariables(GetDynamicPropertySchemaPreset(), bOnlyIncludeChecked);

	for (const TPair<FString, FString>& CVarPair : ConsoleVariables)
	{
		if (CVarPair.Key == PropertyName)
		{
			OutValue = CVarPair.Value;
			return true;
		}
	}

	return false;
}

void UMovieGraphApplyCVarPresetNode::TogglePromotePropertyToPin(const FName& PropertyName)
{
	Super::TogglePromotePropertyToPin(PropertyName);
	
	UpdateDynamicProperties();
}

void UMovieGraphApplyCVarPresetNode::PrepareForEvaluation()
{
	Super::PrepareForEvaluation();

	MigrateDeprecatedPreset();
}

void UMovieGraphApplyCVarPresetNode::PrepareForFlattening(const UMovieGraphSettingNode* InSourceNode)
{
	Super::PrepareForFlattening(InSourceNode);

	// This node's dynamic properties rely on the cvar preset being valid and correct in order to be properly initialized.
	if (const UMovieGraphApplyCVarPresetNode* SourcePresetNode = Cast<UMovieGraphApplyCVarPresetNode>(InSourceNode))
	{
		ConsoleVariablePresetAsset = SourcePresetNode->GetPresetAsset();
		DynamicPropertySchemaPreset = ConsoleVariablePresetAsset;
	}
}

TArray<TPair<FString, float>> UMovieGraphApplyCVarPresetNode::GetConsoleVariableOverrides() const
{
	TArray<TPair<FString, float>> OverrideValues;
	
	for (const FPropertyBagPropertyDesc& Desc : GetDynamicPropertyDescriptions())
	{
		if (IsDynamicPropertyOverridden(Desc.Name))
		{
			TPair<FString, float> NewOverride(Desc.Name.ToString(), DynamicProperties.GetValueFloat(Desc.Name).GetValue());
			OverrideValues.Add(MoveTemp(NewOverride));
		}
	}

	return OverrideValues;
}

UConsoleVariablesAsset* UMovieGraphApplyCVarPresetNode::GetDynamicPropertySchemaPreset() const
{
	return DynamicPropertySchemaPreset ? DynamicPropertySchemaPreset.Get() : GetPresetAsset();
}

void UMovieGraphApplyCVarPresetNode::PostLoad()
{
	Super::PostLoad();

	MigrateDeprecatedPreset();
}

void UMovieGraphApplyCVarPresetNode::PostEditImport()
{
	Super::PostEditImport();

	// Nodes copied before the deprecation paste their preset into the deprecated property
	MigrateDeprecatedPreset();
}

void UMovieGraphApplyCVarPresetNode::MigrateDeprecatedPreset()
{
	if (HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		return;
	}

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (UObject* DeprecatedPresetObject = ConsoleVariablePreset.GetObject())
	{
		if (UConsoleVariablesAsset* DeprecatedPresetAsset = Cast<UConsoleVariablesAsset>(DeprecatedPresetObject))
		{
			ConsoleVariablePresetAsset = DeprecatedPresetAsset;

			// A script may set the deprecated override flag before the deprecated preset; each set migrates on its own, so don't let the
			// second migration clear the flag that the first one moved.
			bOverride_ConsoleVariablePresetAsset |= bOverride_ConsoleVariablePreset;

			ConsoleVariablePreset = nullptr;
			bOverride_ConsoleVariablePreset = false;
		}
		else
		{
			// GetPresetAsset() still can't apply this, so leave it in place rather than lose it
			UE_LOGF(LogMovieRenderPipeline, Warning,
				"The console variable preset '%ls' on node '%ls' can't be moved to the Console Variable Preset property because it isn't a Console Variables Asset. Assign a Console Variables Asset to the node's Console Variable Preset property instead.",
				*DeprecatedPresetObject->GetPathName(), *GetPathName());
		}
	}
	else if (bOverride_ConsoleVariablePreset)
	{
		bOverride_ConsoleVariablePresetAsset = true;
		bOverride_ConsoleVariablePreset = false;
	}

	const FName DeprecatedPropertyName = GET_MEMBER_NAME_CHECKED(UMovieGraphApplyCVarPresetNode, ConsoleVariablePreset);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	// Interface properties have no pin type, so exposing the deprecated property never created a pin (or allowed edges or promotion to a
	// variable). Its exposed entry is stale, and removing it doesn't change the node's pins.
	ExposedPropertyInfo.RemoveAll([&DeprecatedPropertyName](const FMovieGraphPropertyInfo& InInfo)
	{
		return !InInfo.bIsDynamicProperty && (InInfo.Name == DeprecatedPropertyName);
	});
}

#if WITH_EDITOR
FString UMovieGraphApplyCVarPresetNode::GetNodeInstanceNameForDisplay() const
{
	const UConsoleVariablesAsset* Preset = GetPresetAsset();
	return Preset ? Preset->GetName() : FString();
}

FText UMovieGraphApplyCVarPresetNode::GetNodeTitle(const bool bGetDescriptive) const
{
	static const FText ApplyCVarPresetNodeName = NSLOCTEXT("MovieGraphNodes", "NodeName_ApplyCVarPreset", "Apply Console Variable Preset");
	static const FText ApplyCVarPresetNodeDescription = NSLOCTEXT("MovieGraphNodes", "NodeDescription_ApplyCVarPreset", "Apply Console Variable Preset\n{0} ({1} CVars)");

	UConsoleVariablesAsset* Preset = GetPresetAsset();
	if (bGetDescriptive && Preset)
	{
		constexpr bool bOnlyIncludeChecked = true;
		const int32 NumConsoleVariables = UE::MovieGraph::Private::ApplyCVarPresetNode::GetConsoleVariables(Preset, bOnlyIncludeChecked).Num();
		
		return FText::Format(ApplyCVarPresetNodeDescription, FText::FromString(Preset->GetName()), FText::FromString(LexToString(NumConsoleVariables)));
	}
	
	return ApplyCVarPresetNodeName;
}

FText UMovieGraphApplyCVarPresetNode::GetMenuCategory() const
{
	return NSLOCTEXT("MovieGraphNodes", "ApplyCVarPresetGraphNode_Category", "Utility");
}

FText UMovieGraphApplyCVarPresetNode::GetKeywords() const
{
	static const FText Keywords = NSLOCTEXT("MovieGraphNodes", "ApplyCVarPresetGraphNode_Keywords", "cvar console variable preset");
	return Keywords;
}

FLinearColor UMovieGraphApplyCVarPresetNode::GetNodeTitleColor() const
{
	static const FLinearColor ApplyCVarPresetNodeColor = FLinearColor(0.04f, 0.22f, 0.36f);
	return ApplyCVarPresetNodeColor;
}

FSlateIcon UMovieGraphApplyCVarPresetNode::GetIconAndTint(FLinearColor& OutColor) const
{
	static const FSlateIcon ApplyCVarPresetIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "MainFrame.BrowseCVars");

	OutColor = FLinearColor::White;
	return ApplyCVarPresetIcon;
}

void UMovieGraphApplyCVarPresetNode::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	
	const FName PropertyName = PropertyChangedEvent.GetPropertyName();

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const bool bDeprecatedPresetChanged = (PropertyName == GET_MEMBER_NAME_CHECKED(UMovieGraphApplyCVarPresetNode, ConsoleVariablePreset))
		|| (PropertyName == GET_MEMBER_NAME_CHECKED(UMovieGraphApplyCVarPresetNode, bOverride_ConsoleVariablePreset));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	// Scripts can still set the deprecated properties (eg, with set_editor_property)
	if (bDeprecatedPresetChanged)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		if ((PropertyName == GET_MEMBER_NAME_CHECKED(UMovieGraphApplyCVarPresetNode, ConsoleVariablePreset)) && !ConsoleVariablePreset.GetObject())
		{
			ConsoleVariablePresetAsset = nullptr;
		}
		else if (PropertyName == GET_MEMBER_NAME_CHECKED(UMovieGraphApplyCVarPresetNode, bOverride_ConsoleVariablePreset))
		{
			bOverride_ConsoleVariablePresetAsset = bOverride_ConsoleVariablePreset;
			bOverride_ConsoleVariablePreset = false;
		}
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		MigrateDeprecatedPreset();
	}

	if (bDeprecatedPresetChanged || (PropertyName == GET_MEMBER_NAME_CHECKED(UMovieGraphApplyCVarPresetNode, ConsoleVariablePresetAsset)))
	{
		// Update the available cvars to override based on the preset that is chosen
		UpdateDynamicProperties();
		
		OnNodeChangedDelegate.Broadcast(this);
	}
}
#endif // WITH_EDITOR
