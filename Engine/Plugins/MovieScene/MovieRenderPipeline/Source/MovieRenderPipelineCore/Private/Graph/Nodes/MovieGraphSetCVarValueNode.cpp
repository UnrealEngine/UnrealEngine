// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/Nodes/MovieGraphSetCVarValueNode.h"

#include "Algo/AllOf.h"
#include "Graph/MovieGraphConfig.h"
#include "Internationalization/FastDecimalFormat.h"
#include "Math/BasicMathExpressionEvaluator.h"
#include "MoviePipelineTelemetry.h"
#include "MovieRenderPipelineCoreObjectVersion.h"
#include "Styling/AppStyle.h"

#if WITH_EDITOR
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieGraphSetCVarValueNode)

namespace UE::MovieGraph::Private
{
FString GetNormalizedCVarName(const FString& InName)
{
	return InName.TrimStartAndEnd();
}

FName GetCVarPropertyStorageName(const FName& InExposedName)
{
	// Encode each UTF-16 code unit as an underscore followed by four zero-padded uppercase hex digits (eg, '.' becomes
	// "_002E"). Encoding every character, including underscores, makes the storage name reversible and collision-free.
	FString StorageName(TEXT("CVar"));
	for (const TCHAR Character : InExposedName.ToString())
	{
		StorageName += FString::Printf(TEXT("_%04X"), static_cast<uint16>(Character));
	}
	return FName(StorageName);
}

FName GetCVarPropertyExposedName(const FName& InStorageName)
{
	FString RemainingName = InStorageName.ToString();
	if (!RemainingName.RemoveFromStart(TEXT("CVar"), ESearchCase::CaseSensitive))
	{
		return InStorageName;
	}

	FString ExposedName;
	while (!RemainingName.IsEmpty())
	{
		if (RemainingName.Len() < 5 || RemainingName[0] != TEXT('_'))
		{
			return InStorageName;
		}

		const FStringView HexCodeUnit(RemainingName.GetCharArray().GetData() + 1, 4);
		if (!Algo::AllOf(HexCodeUnit, [](const TCHAR Character) { return FChar::IsHexDigit(Character); }))
		{
			return InStorageName;
		}

		ExposedName.AppendChar(static_cast<TCHAR>(FParse::HexNumber(*FString(HexCodeUnit))));
		RemainingName.RightChopInline(5, EAllowShrinking::No);
	}

	return FName(ExposedName);
}
}

UMovieGraphSetCVarValueNode::UMovieGraphSetCVarValueNode()
	: bOverride_Name(false)
	, bOverride_Value(false)
{
}

FString UMovieGraphSetCVarValueNode::GetNodeInstanceName() const
{
	// Unlike the old single-CVar node, each multi-CVar node must remain a separate flattened setting to prevent collisions from other cvar nodes.
	return GetGuid().IsValid() ? GetGuid().ToString(EGuidFormats::DigitsWithHyphens) : GetPathName();
}

EMovieGraphBranchRestriction UMovieGraphSetCVarValueNode::GetBranchRestriction() const
{
	return EMovieGraphBranchRestriction::Globals;
}

void UMovieGraphSetCVarValueNode::UpdateTelemetry(FMoviePipelineShotRenderTelemetry* InTelemetry) const
{
	InTelemetry->bSetsConsoleVariables |= GetConsoleVariablesForEvaluation().ContainsByPredicate([](const FMoviePipelineConsoleVariableEntry& Entry)
	{
		return Entry.bIsEnabled && !UE::MovieGraph::Private::GetNormalizedCVarName(Entry.Name).IsEmpty();
	});
}

TArray<FMovieGraphPropertyInfo> UMovieGraphSetCVarValueNode::GetOverrideablePropertyInfo() const
{
	TArray<FMovieGraphPropertyInfo> PropertyInfo = Super::GetOverrideablePropertyInfo();

	PropertyInfo.RemoveAll([](const FMovieGraphPropertyInfo& Info)
	{
		return !Info.bIsDynamicProperty;
	});

	for (FMovieGraphPropertyInfo& Info : PropertyInfo)
	{
		Info.ContextMenuName = FText::Format(
			NSLOCTEXT("MovieGraphNodes", "SetCvarValueNode_ValuePromotionContextMenuName", "Value ({0})"),
			FText::FromName(Info.Name));
		Info.PromotionName = Info.Name;
	}

	return PropertyInfo;
}

TArray<FPropertyBagPropertyDesc> UMovieGraphSetCVarValueNode::GetDynamicPropertyDescriptions() const
{
	static const FName HideInActiveRenderSettingsMetaDataKey(TEXT("HideInActiveRenderSettings"));
	TArray<FPropertyBagPropertyDesc> Descriptions;
	TSet<FName> AddedNames;

	for (const FMoviePipelineConsoleVariableEntry& Entry : GetConsoleVariablesForEvaluation())
	{
		const FName CVarName(UE::MovieGraph::Private::GetNormalizedCVarName(Entry.Name));
		if (CVarName.IsNone() || AddedNames.Contains(CVarName))
		{
			continue;
		}

		AddedNames.Add(CVarName);

		FPropertyBagPropertyDesc ValueDesc(CVarName, EPropertyBagPropertyType::Float);
#if WITH_EDITOR
		ValueDesc.MetaData.Add(FPropertyBagPropertyDescMetaData(HideInActiveRenderSettingsMetaDataKey, FString()));
#endif
		Descriptions.Add(MoveTemp(ValueDesc));

		Descriptions.Emplace(FName(FString::Printf(TEXT("bOverride_%s"), *CVarName.ToString())), EPropertyBagPropertyType::Bool);
	}

	return Descriptions;
}

FName UMovieGraphSetCVarValueNode::GetDynamicPropertyStorageName(const FName& InExposedName) const
{
	return UE::MovieGraph::Private::GetCVarPropertyStorageName(InExposedName);
}

FName UMovieGraphSetCVarValueNode::GetDynamicPropertyExposedName(const FName& InStorageName) const
{
	return UE::MovieGraph::Private::GetCVarPropertyExposedName(InStorageName);
}

float UMovieGraphSetCVarValueNode::GetDefaultValueForCVar(const FName CVarName) const
{
	const TArray<FMoviePipelineConsoleVariableEntry> EvaluationConsoleVariables = GetConsoleVariablesForEvaluation();
	const FMoviePipelineConsoleVariableEntry* LastMatchingEntry = nullptr;
	for (int32 Index = EvaluationConsoleVariables.Num() - 1; Index >= 0; --Index)
	{
		const FMoviePipelineConsoleVariableEntry& Entry = EvaluationConsoleVariables[Index];
		if (FName(UE::MovieGraph::Private::GetNormalizedCVarName(Entry.Name)) != CVarName)
		{
			continue;
		}

		LastMatchingEntry = LastMatchingEntry ? LastMatchingEntry : &Entry;
		if (Entry.bIsEnabled)
		{
			return Entry.Value;
		}
	}

	// Disabled-only names remain exposable; use the last row as their editor/promotion default.
	return LastMatchingEntry ? LastMatchingEntry->Value : 0.f;
}

bool UMovieGraphSetCVarValueNode::GetDynamicPropertyValue(const FName PropertyName, FString& OutValue)
{
	if (GetDynamicPropertyDescriptions().ContainsByPredicate([PropertyName](const FPropertyBagPropertyDesc& Desc)
		{ return Desc.Name == PropertyName && Desc.ValueType == EPropertyBagPropertyType::Float; }))
	{
		if (IsDynamicPropertyOverridden(PropertyName))
		{
			return Super::GetDynamicPropertyValue(PropertyName, OutValue);
		}
		OutValue = LexToString(GetDefaultValueForCVar(PropertyName));
		return true;
	}

	return false;
}

bool UMovieGraphSetCVarValueNode::GetCustomPromotionDefaultValue(
	const FMovieGraphPropertyInfo& InPropertyInfo, FString& OutSerializedValue) const
{
	if (InPropertyInfo.bIsDynamicProperty)
	{
		OutSerializedValue = LexToString(GetDefaultValueForCVar(InPropertyInfo.Name));
		return true;
	}

	return Super::GetCustomPromotionDefaultValue(InPropertyInfo, OutSerializedValue);
}

void UMovieGraphSetCVarValueNode::PrepareForFlattening(const UMovieGraphSettingNode* InSourceNode)
{
	Super::PrepareForFlattening(InSourceNode);

	if (const UMovieGraphSetCVarValueNode* SourceNode = Cast<UMovieGraphSetCVarValueNode>(InSourceNode))
	{
		// Dynamic property declarations depend on the array, so prime it before the flattened property bag is initialized.
		ConsoleVariables = SourceNode->GetConsoleVariablesForEvaluation();
	}
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
TArray<FMoviePipelineConsoleVariableEntry> UMovieGraphSetCVarValueNode::GetConsoleVariablesForEvaluation() const
{
	TArray<FMoviePipelineConsoleVariableEntry> Result = ConsoleVariables;
	if (bOverride_Name && !UE::MovieGraph::Private::GetNormalizedCVarName(Name).IsEmpty())
	{
		// Keep the deprecated source API functional even when the node also contains new-style entries. Appending the
		// legacy entry gives it the same last-entry precedence that a single-CVar caller historically expected.
		Result.Emplace(Name, bOverride_Value ? Value : 0.f, true);
	}
	return Result;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

TArray<TPair<FString, float>> UMovieGraphSetCVarValueNode::GetConsoleVariableValues() const
{
	TArray<TPair<FString, float>> Values;

	for (const FMoviePipelineConsoleVariableEntry& Entry : GetConsoleVariablesForEvaluation())
	{
		const FString CVarName = UE::MovieGraph::Private::GetNormalizedCVarName(Entry.Name);
		if (!Entry.bIsEnabled || CVarName.IsEmpty())
		{
			continue;
		}

		float ResolvedValue = Entry.Value;
		const FName PropertyName(CVarName);
		if (IsDynamicPropertyOverridden(PropertyName))
		{
			const TValueOrError<float, EPropertyBagResult> DynamicValue =
				GetMutableDynamicProperties_Unsafe()->GetValueFloat(GetDynamicPropertyStorageName(PropertyName));
			if (DynamicValue.IsValid())
			{
				ResolvedValue = DynamicValue.GetValue();
			}
		}

		if (TPair<FString, float>* ExistingValue = Values.FindByPredicate([&CVarName](const TPair<FString, float>& Pair)
			{ return Pair.Key == CVarName; }))
		{
			ExistingValue->Value = ResolvedValue;
		}
		else
		{
			Values.Emplace(CVarName, ResolvedValue);
		}
	}

	return Values;
}

void UMovieGraphSetCVarValueNode::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);
	Ar.UsingCustomVersion(FMovieRenderPipelineCoreObjectVersion::GUID);
}

void UMovieGraphSetCVarValueNode::PostLoad()
{
	Super::PostLoad();

	MigrateLegacyProperties();
	RefreshDynamicProperties();

#if WITH_EDITOR
	UpdateCachedConsoleVariableNames();
#endif
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
void UMovieGraphSetCVarValueNode::MigrateLegacyProperties()
{
	if (HasAnyFlags(RF_ClassDefaultObject)
		|| GetLinkerCustomVersion(FMovieRenderPipelineCoreObjectVersion::GUID) >= FMovieRenderPipelineCoreObjectVersion::SetCVarNodeUsesArray)
	{
		return;
	}

	const FString MigratedName = UE::MovieGraph::Private::GetNormalizedCVarName(Name);
	const bool bShouldMigrateLegacyEntry = bOverride_Name && !MigratedName.IsEmpty();
	if (bShouldMigrateLegacyEntry)
	{
		ConsoleVariables.Emplace(MigratedName, bOverride_Value ? Value : 0.f, true);
	}

	// The old Name pin has no equivalent. Remove it and its runtime connection.
	if (UMovieGraphPin* LegacyNamePin = GetInputPin(TEXT("Name")))
	{
		LegacyNamePin->BreakAllEdges();
		InputPins.Remove(LegacyNamePin);
	}
	ExposedPropertyInfo.RemoveAll([](const FMovieGraphPropertyInfo& Info)
	{
		return Info.Name == TEXT("Name");
	});

	UMovieGraphPin* LegacyValuePin = GetInputPin(TEXT("Value"));
	FMovieGraphPropertyInfo* LegacyValueInfo = ExposedPropertyInfo.FindByPredicate([](const FMovieGraphPropertyInfo& Info)
	{
		return Info.Name == TEXT("Value");
	});

	if (!bShouldMigrateLegacyEntry)
	{
		if (LegacyValuePin)
		{
			LegacyValuePin->BreakAllEdges();
			InputPins.Remove(LegacyValuePin);
		}
		ExposedPropertyInfo.RemoveAll([](const FMovieGraphPropertyInfo& Info) { return Info.Name == TEXT("Value"); });
	}
	else if (LegacyValueInfo)
	{
		const FName MigratedPropertyName(MigratedName);
		LegacyValueInfo->Name = MigratedPropertyName;
		LegacyValueInfo->ContextMenuName = FText::Format(
			NSLOCTEXT("MovieGraphNodes", "SetCvarValueNode_ValuePromotionContextMenuName", "Value ({0})"), FText::FromName(MigratedPropertyName));
		LegacyValueInfo->PromotionName = MigratedPropertyName;
		LegacyValueInfo->bIsDynamicProperty = true;
		LegacyValueInfo->ValueType = EMovieGraphValueType::Float;
		LegacyValueInfo->ValueTypeObject = nullptr;
		if (LegacyValuePin)
		{
			LegacyValuePin->Properties.Label = MigratedPropertyName;
		}
	}

#if WITH_EDITOR
	// The above migration handled the data model; now handle the graph-side changes
	if (GraphNode)
	{
		if (UEdGraphPin* LegacyNameEditorPin = GraphNode->FindPin(TEXT("Name"), EGPD_Input))
		{
			LegacyNameEditorPin->BreakAllPinLinks();
			GraphNode->Pins.Remove(LegacyNameEditorPin);
			LegacyNameEditorPin->MarkAsGarbage();
		}

		if (UEdGraphPin* LegacyValueEditorPin = GraphNode->FindPin(TEXT("Value"), EGPD_Input))
		{
			if (!bShouldMigrateLegacyEntry)
			{
				LegacyValueEditorPin->BreakAllPinLinks();
				GraphNode->Pins.Remove(LegacyValueEditorPin);
				LegacyValueEditorPin->MarkAsGarbage();
			}
			else
			{
				LegacyValueEditorPin->PinName = FName(MigratedName);
			}
		}
	}
#endif

	// ConsoleVariables is canonical after migration. Keeping the serialized values supports legacy readers while
	// clearing the toggles prevents the migrated pair from being applied a second time.
	bOverride_Name = false;
	bOverride_Value = false;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

void UMovieGraphSetCVarValueNode::RefreshDynamicProperties()
{
	UpdateDynamicProperties();
	UpdatePins();
}

#if WITH_EDITOR
FString UMovieGraphSetCVarValueNode::GetNodeInstanceNameForDisplay() const
{
	const TArray<TPair<FString, float>> EffectiveValues = GetConsoleVariableValues();
	if (EffectiveValues.Num() == 1)
	{
		return EffectiveValues[0].Key;
	}
	if (EffectiveValues.Num() > 1)
	{
		return FString::Printf(TEXT("%d CVARs"), EffectiveValues.Num());
	}

	return FString();
}

void UMovieGraphSetCVarValueNode::RemoveExposedProperty(const FName PropertyName)
{
	if (UMovieGraphPin* Pin = GetInputPin(PropertyName))
	{
		Pin->BreakAllEdges();
	}
	ExposedPropertyInfo.RemoveAll([PropertyName](const FMovieGraphPropertyInfo& Info) { return Info.Name == PropertyName; });
}

void UMovieGraphSetCVarValueNode::RenameExposedProperty(const FName OldPropertyName, const FName NewPropertyName)
{
	FMovieGraphPropertyInfo* OldInfo = ExposedPropertyInfo.FindByPredicate([OldPropertyName](const FMovieGraphPropertyInfo& Info)
	{
		return Info.Name == OldPropertyName;
	});
	if (!OldInfo)
	{
		return;
	}

	const bool bDestinationIsExposed = ExposedPropertyInfo.ContainsByPredicate([NewPropertyName](const FMovieGraphPropertyInfo& Info)
	{
		return Info.Name == NewPropertyName;
	});
	if (bDestinationIsExposed)
	{
		// Coalescing exposed duplicates keeps the destination pin and intentionally drops the redundant source connection.
		RemoveExposedProperty(OldPropertyName);
		return;
	}

	OldInfo->Name = NewPropertyName;
	OldInfo->ContextMenuName = FText::Format(
		NSLOCTEXT("MovieGraphNodes", "SetCvarValueNode_ValuePromotionContextMenuName", "Value ({0})"), FText::FromName(NewPropertyName));
	OldInfo->PromotionName = NewPropertyName;

	if (UMovieGraphPin* Pin = GetInputPin(OldPropertyName))
	{
		Pin->Modify();
		Pin->Properties.Label = NewPropertyName;
	}

#if WITH_EDITOR
	if (GraphNode)
	{
		if (UEdGraphPin* EditorPin = GraphNode->FindPin(OldPropertyName, EGPD_Input))
		{
			EditorPin->Modify();
			EditorPin->PinName = NewPropertyName;
		}
	}
#endif
}

void UMovieGraphSetCVarValueNode::ReconcileConsoleVariableNames(const bool bAllowRenames)
{
	TArray<FString> CurrentNames;
	CurrentNames.Reserve(ConsoleVariables.Num());
	for (const FMoviePipelineConsoleVariableEntry& Entry : GetConsoleVariablesForEvaluation())
	{
		CurrentNames.Add(UE::MovieGraph::Private::GetNormalizedCVarName(Entry.Name));
	}

	TSet<FName> OldUniqueNames;
	TSet<FName> NewUniqueNames;
	for (const FString& CachedName : CachedConsoleVariableNames)
	{
		if (!CachedName.IsEmpty())
		{
			OldUniqueNames.Add(FName(CachedName));
		}
	}
	for (const FString& CurrentName : CurrentNames)
	{
		if (!CurrentName.IsEmpty())
		{
			NewUniqueNames.Add(FName(CurrentName));
		}
	}

	// Pair index-aligned removed/added names as renames. This preserves the old pin object and its connection.
	const int32 CommonCount = bAllowRenames ? FMath::Min(CachedConsoleVariableNames.Num(), CurrentNames.Num()) : 0;
	TSet<FName> RenamedOldNames;
	for (int32 Index = 0; Index < CommonCount; ++Index)
	{
		const FName OldName(CachedConsoleVariableNames[Index]);
		const FName NewName(CurrentNames[Index]);
		if (OldName.IsNone() || NewName.IsNone() || OldName == NewName || NewUniqueNames.Contains(OldName))
		{
			continue;
		}

		RenameExposedProperty(OldName, NewName);
		RenamedOldNames.Add(OldName);
	}

	for (const FName OldName : OldUniqueNames)
	{
		if (!NewUniqueNames.Contains(OldName) && !RenamedOldNames.Contains(OldName))
		{
			RemoveExposedProperty(OldName);
		}
	}
}

void UMovieGraphSetCVarValueNode::UpdateCachedConsoleVariableNames()
{
	CachedConsoleVariableNames.Reset(ConsoleVariables.Num());
	for (const FMoviePipelineConsoleVariableEntry& Entry : ConsoleVariables)
	{
		CachedConsoleVariableNames.Add(UE::MovieGraph::Private::GetNormalizedCVarName(Entry.Name));
	}
}

FText UMovieGraphSetCVarValueNode::GetNodeTitle(const bool bGetDescriptive) const
{
	static const FText SetCVarNodeName = NSLOCTEXT("MovieGraphNodes", "NodeName_SetCVar", "Set Console Variable");
	static const FText SetCVarNodeDescription = NSLOCTEXT("MovieGraphNodes", "NodeDescription_SetCVar", "Set Console Variable\n{0} ({1})");
	static const FText SetCVarNodeCountDescription = NSLOCTEXT("MovieGraphNodes", "NodeDescription_SetCVarCount", "Set Console Variable\n{0} CVARs");

	if (!bGetDescriptive)
	{
		return SetCVarNodeName;
	}

	const TArray<TPair<FString, float>> EffectiveValues = GetConsoleVariableValues();

	if (EffectiveValues.Num() >= 2)
	{
		return FText::Format(SetCVarNodeCountDescription, FText::AsNumber(EffectiveValues.Num()));
	}

	if (EffectiveValues.Num() == 1)
	{
		const FNumberFormattingOptions NumberFormattingOptions = FNumberFormattingOptions()
			.SetUseGrouping(false)
			.SetMinimumFractionalDigits(0)
			.SetMaximumFractionalDigits(4);
		const FString CVarValue = FastDecimalFormat::NumberToString(
			GetDefaultValueForCVar(FName(EffectiveValues[0].Key)), ExpressionParser::GetLocalizedNumberFormattingRules(), NumberFormattingOptions);
		return FText::Format(SetCVarNodeDescription, FText::FromString(EffectiveValues[0].Key), FText::FromString(CVarValue));
	}

	return SetCVarNodeName;
}

FText UMovieGraphSetCVarValueNode::GetMenuCategory() const
{
	return NSLOCTEXT("MovieGraphNodes", "SetCVarGraphNode_Category", "Utility");
}

FText UMovieGraphSetCVarValueNode::GetKeywords() const
{
	return NSLOCTEXT("MovieGraphNodes", "SetCVarGraphNode_Keywords", "cvar console variable");
}

FLinearColor UMovieGraphSetCVarValueNode::GetNodeTitleColor() const
{
	return FLinearColor(0.04f, 0.22f, 0.36f);
}

FSlateIcon UMovieGraphSetCVarValueNode::GetIconAndTint(FLinearColor& OutColor) const
{
	static const FSlateIcon SetCVarValueIcon(FAppStyle::GetAppStyleSetName(), "MainFrame.BrowseCVars");
	OutColor = FLinearColor::White;
	return SetCVarValueIcon;
}

void UMovieGraphSetCVarValueNode::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.ChangeType == EPropertyChangeType::Interactive)
	{
		return;
	}

	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UMovieGraphSetCVarValueNode, ConsoleVariables))
	{
		const bool bNameWasEdited = PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FMoviePipelineConsoleVariableEntry, Name);
		ReconcileConsoleVariableNames(bNameWasEdited);
		RefreshDynamicProperties();
		UpdateCachedConsoleVariableNames();
		OnNodeChangedDelegate.Broadcast(this);
	}
}

void UMovieGraphSetCVarValueNode::PostEditUndo()
{
	Super::PostEditUndo();
	RefreshDynamicProperties();
	UpdateCachedConsoleVariableNames();
	OnNodeChangedDelegate.Broadcast(this);
}
#endif // WITH_EDITOR
