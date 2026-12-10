// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGPythonScriptBase.h"

#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGParamData.h"
#include "PCGPin.h"
#include "Helpers/PCGPythonCodeGenerator.h"
#include "Helpers/PCGPythonHelpers.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"

#include "Misc/Paths.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGPythonScriptBase)

#define LOCTEXT_NAMESPACE "PCGPythonScriptSettingsBase"

namespace PCGPythonScriptBase
{
	/** Stands in for a derived node that has not declared a starting script. */
	static const FString EmptyScript;

	/** Tells the user which Python name each dynamic pin has, since the pin label is not always a valid identifier. */
	static void DescribeDynamicPins(TArray<FPCGPinProperties>& InOutPins, const int32 FirstDynamicIndex, const EPCGPinDirection Direction)
	{
		for (int32 Index = FirstDynamicIndex; Index < InOutPins.Num(); ++Index)
		{
			FPCGPinProperties& PinProperties = InOutPins[Index];
			const FText PythonName = FText::FromString(FPCGPythonCodeGenerator::ToPythonIdentifier(PinProperties.Label.ToString()));
			PinProperties.Tooltip = (Direction == EPCGPinDirection::Input)
										? FText::Format(LOCTEXT("InputPinTooltip", "Python variable '{0}'. The script reads the value connected here."), PythonName)
										: FText::Format(LOCTEXT("OutputPinTooltip", "Python variable '{0}'. Assign it in the script to emit it here."), PythonName);
		}
	}
}

const FName UPCGPythonScriptSettingsBase::ScriptSourcePinLabel = "Source";

FPCGDataTypeIdentifier UPCGPythonScriptSettingsBase::MakeAttributeSetPinType(const EPCGMetadataTypes ValueType)
{
	FPCGDataTypeIdentifier PinType = FPCGDataTypeInfoParam::AsId();
	PinType.CustomSubtype = static_cast<int32>(ValueType);
	return PinType;
}

const FString& UPCGPythonScriptSettingsBase::GetDefaultInlineScript() const
{
	return PCGPythonScriptBase::EmptyScript;
}

bool UPCGPythonScriptSettingsBase::CanEditChange(const FProperty* InProperty) const
{
	if (!InProperty || !Super::CanEditChange(InProperty))
	{
		return false;
	}

	if (ScriptInputMethod == EPCGPythonScriptInputMethod::Input
		&& InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UPCGPythonScriptSettingsBase, ScriptSource))
	{
		if (const UPCGNode* Node = Cast<UPCGNode>(GetOuter()))
		{
			const UPCGPin* Pin = Node->GetInputPin(ScriptSourcePinLabel);
			return (Pin && Pin->IsConnected()) || !IsPinDefaultValueActivated(ScriptSourcePinLabel);
		}
	}

	return true;
}

EPCGChangeType UPCGPythonScriptSettingsBase::GetChangeTypeForProperty(const FName& InPropertyName) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(InPropertyName);

	if (InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGPythonScriptSettingsBase, ScriptInputMethod))
	{
		ChangeType |= EPCGChangeType::Settings | EPCGChangeType::Structural | EPCGChangeType::Cosmetic;
	}
	else if (InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGPythonScriptSettingsBase, ScriptPath))
	{
		ChangeType |= EPCGChangeType::Settings | EPCGChangeType::Cosmetic;
	}

	return ChangeType;
}

EPCGSettingsType UPCGPythonScriptSettingsBase::GetType() const
{
	return EPCGSettingsType::Generic;
}

FString UPCGPythonScriptSettingsBase::GetAdditionalTitleInformation() const
{
	switch (ScriptInputMethod)
	{
		case EPCGPythonScriptInputMethod::Input:
			return LOCTEXT("InputTitleInformation", "Source Input").ToString();
		case EPCGPythonScriptInputMethod::File:
			return FText::Format(
				LOCTEXT("FileTitleInformation", "Source File: {0}"),
				FText::FromString(FPaths::GetCleanFilename(ScriptPath.FilePath))).ToString();
	}

	return {};
}

TArray<FPCGPinProperties> UPCGPythonScriptSettingsBase::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = GetCombinedPinProperties(EPCGPinDirection::Input);
	if (DescribesPinsAsVariables())
	{
		PCGPythonScriptBase::DescribeDynamicPins(Pins, GetStaticPinProperties(EPCGPinDirection::Input).Num(), EPCGPinDirection::Input);
	}

	return Pins;
}

TArray<FPCGPinProperties> UPCGPythonScriptSettingsBase::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = GetCombinedPinProperties(EPCGPinDirection::Output);
	if (DescribesPinsAsVariables())
	{
		PCGPythonScriptBase::DescribeDynamicPins(Pins, GetStaticPinProperties(EPCGPinDirection::Output).Num(), EPCGPinDirection::Output);
	}

	return Pins;
}

FPCGPinProperties UPCGPythonScriptSettingsBase::CreateDefaultDynamicPin(const EPCGPinDirection Direction) const
{
	const FName DefaultLabel = (Direction == EPCGPinDirection::Input) ? FName(TEXT("NewInput")) : FName(TEXT("NewOutput"));
	return FPCGPinProperties(DefaultLabel, EPCGDataType::Any);
}

void UPCGPythonScriptSettingsBase::OnPinRenamed(const FName OldLabel, const FName NewLabel, const EPCGPinDirection Direction)
{
	if (Direction != EPCGPinDirection::Input || OldLabel == NewLabel)
	{
		return;
	}

	// Whatever the new label carried before belongs to a pin that no longer exists, so drop it either way.
	DynamicPinInlineConstants.RemoveDefaultValueFromPin(NewLabel);

	if (!DynamicPinInlineConstants.PinIsMapped(OldLabel))
	{
		return;
	}

	// The inline constant map is keyed by pin label, so carry the registration across to the new key.
	const EPCGMetadataTypes InitialType = DynamicPinInlineConstants.GetPinInitialDefaultValueType(OldLabel);
	const EPCGMetadataTypes CurrentType = DynamicPinInlineConstants.GetPinDefaultValueType(OldLabel);
	const FString CurrentValue = DynamicPinInlineConstants.GetPinDefaultValueAsString(OldLabel);
	const bool bWasActivated = DynamicPinInlineConstants.IsPinDefaultValueActivated(OldLabel);

	DynamicPinInlineConstants.RemoveDefaultValueFromPin(OldLabel);

	RegisterDynamicPinDefaultValue(NewLabel, InitialType);

	if (CurrentType != InitialType)
	{
		ConvertDynamicPinConstantType(NewLabel, CurrentType);
	}

	DynamicPinInlineConstants.SetPinDefaultValue(NewLabel, CurrentValue);

	if (!bWasActivated)
	{
		DynamicPinInlineConstants.SetPinDefaultValueIsActivated(NewLabel, false);
	}
}

void UPCGPythonScriptSettingsBase::OnPinRemoved(const FName RemovedLabel, const EPCGPinDirection Direction)
{
	if (Direction == EPCGPinDirection::Input)
	{
		// Otherwise the entry outlives the pin, and a later pin reusing the label inherits its value.
		DynamicPinInlineConstants.RemoveDefaultValueFromPin(RemovedLabel);
	}
}

void UPCGPythonScriptSettingsBase::OnPinTypeChanged(const FName Label, const FPCGDataTypeIdentifier& NewType, const EPCGPinDirection Direction)
{
	if (Direction != EPCGPinDirection::Input || !FPCGDataTypeInfoParam::HasValidSubtype(NewType))
	{
		return;
	}

	const EPCGMetadataTypes ValueType = static_cast<EPCGMetadataTypes>(NewType.CustomSubtype);
	if (!DynamicPinsSupportDefaultValues() || InputDynamicPins.FindPinIndex(Label) == INDEX_NONE || !IsDynamicPinDefaultValueTypeValid(ValueType))
	{
		return;
	}

	ConvertDynamicPinConstantType(Label, ValueType);
}

bool UPCGPythonScriptSettingsBase::IsDynamicPinLabelReserved(const FName Label) const
{
	return Label == ScriptSourcePinLabel || Label == PCGPinConstants::DefaultExecutionDependencyLabel;
}

void UPCGPythonScriptSettingsBase::ConvertDynamicPinConstantType(const FName PinLabel, const EPCGMetadataTypes ValueType)
{
	RegisterDynamicPinDefaultValue(PinLabel);

	// The conversion asserts on a deactivated pin, so the pin is activated for it and put back afterward.
	const bool bWasActivated = DynamicPinInlineConstants.IsPinDefaultValueActivated(PinLabel);
	DynamicPinInlineConstants.SetPinDefaultValueIsActivated(PinLabel, true);
	DynamicPinInlineConstants.ConvertPinDefaultValueMetadataType(PinLabel, ValueType);

	if (!bWasActivated)
	{
		DynamicPinInlineConstants.SetPinDefaultValueIsActivated(PinLabel, false);
	}
}

bool UPCGPythonScriptSettingsBase::SyncConstantTypeToDynamicPin(const FName PinLabel)
{
	const int32 PinIndex = InputDynamicPins.FindPinIndex(PinLabel);
	if (PinIndex == INDEX_NONE || !IsPinDefaultValueEnabled(PinLabel))
	{
		return false;
	}

	const FPCGDataTypeIdentifier& PinType = InputDynamicPins.PinProperties[PinIndex].AllowedTypes;
	if (!FPCGDataTypeInfoParam::HasValidSubtype(PinType))
	{
		return false;
	}

	const EPCGMetadataTypes PinValueType = static_cast<EPCGMetadataTypes>(PinType.CustomSubtype);
	if (GetPinDefaultValueType(PinLabel) == PinValueType || !IsDynamicPinDefaultValueTypeValid(PinValueType))
	{
		return false;
	}

	ConvertDynamicPinConstantType(PinLabel, PinValueType);
	return true;
}

const FPCGDynamicPinContainer* UPCGPythonScriptSettingsBase::GetDynamicPinContainer(const EPCGPinDirection Direction) const
{
	return const_cast<UPCGPythonScriptSettingsBase&>(*this).GetMutableDynamicPinContainer(Direction);
}

FPCGDynamicPinContainer* UPCGPythonScriptSettingsBase::GetMutableDynamicPinContainer(const EPCGPinDirection Direction)
{
	switch (Direction)
	{
		case EPCGPinDirection::Input:
			return &InputDynamicPins;
		case EPCGPinDirection::Output:
			return &OutputDynamicPins;
		default:
			return nullptr;
	}
}

bool UPCGPythonScriptSettingsBase::DefaultValuesAreEnabled() const
{
	return true;
}

bool UPCGPythonScriptSettingsBase::IsPinDefaultValueEnabled(const FName PinLabel) const
{
	if (PinLabel == ScriptSourcePinLabel)
	{
		return ScriptInputMethod == EPCGPythonScriptInputMethod::Input && !OutputDynamicPins.ContainsPin(PinLabel);
	}

	// A label shared with an output pin would put the input constant on the output pin, because the interface identifies a pin by label alone.
	const int32 PinIndex = InputDynamicPins.FindPinIndex(PinLabel);
	if (!DynamicPinsSupportDefaultValues() || PinIndex == INDEX_NONE || OutputDynamicPins.ContainsPin(PinLabel))
	{
		return false;
	}

	// Only an attribute set pin has a value to hold. A pin typed as spatial data cannot show a constant.
	const FPCGDataTypeIdentifier AttributeSetType = FPCGDataTypeInfoParam::AsId();
	return AttributeSetType.IsChildOf(InputDynamicPins.PinProperties[PinIndex].AllowedTypes);
}

bool UPCGPythonScriptSettingsBase::IsPinDefaultValueActivated(const FName PinLabel) const
{
	if (!IsPinDefaultValueEnabled(PinLabel))
	{
		return false;
	}

	if (PinLabel == ScriptSourcePinLabel)
	{
		return bIsDefaultValueActivated;
	}

	// A pin enters the map on first edit, so one that is not there yet reports its starting state.
	return !DynamicPinInlineConstants.PinIsMapped(PinLabel) || DynamicPinInlineConstants.IsPinDefaultValueActivated(PinLabel);
}

EPCGMetadataTypes UPCGPythonScriptSettingsBase::GetPinDefaultValueType(const FName PinLabel) const
{
	if (PinLabel == ScriptSourcePinLabel)
	{
		return EPCGMetadataTypes::String;
	}

	if (!IsPinDefaultValueEnabled(PinLabel))
	{
		return EPCGMetadataTypes::Unknown;
	}

	const EPCGMetadataTypes CurrentType = DynamicPinInlineConstants.GetPinDefaultValueType(PinLabel);
	return (CurrentType != EPCGMetadataTypes::Unknown) ? CurrentType : GetDynamicPinInitialDefaultValueType();
}

bool UPCGPythonScriptSettingsBase::CreateInitialDefaultValueAttribute(const FName PinLabel, UPCGMetadata* OutMetadata) const
{
	if (!OutMetadata)
	{
		return false;
	}

	if (PinLabel == ScriptSourcePinLabel)
	{
		return OutMetadata->CreateAttribute<FString>(NAME_None, GetDefaultInlineScript(), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false) != nullptr;
	}

	// The interface default creates the zero value of the current constant type and yields false when the default value is disabled.
	return IPCGSettingsDefaultValueProvider::CreateInitialDefaultValueAttribute(PinLabel, OutMetadata);
}

bool UPCGPythonScriptSettingsBase::IsInputPinRequiredByExecution(const UPCGPin* InPin) const
{
	// The pin stays required unless its default value is both enabled and activated.
	return InPin
		&& (InPin->IsConnected()
			|| !IsPinDefaultValueEnabled(InPin->Properties.Label)
			|| !IsPinDefaultValueActivated(InPin->Properties.Label));
}

EPCGMetadataTypes UPCGPythonScriptSettingsBase::GetPinInitialDefaultValueType(const FName PinLabel) const
{
	if (PinLabel == ScriptSourcePinLabel)
	{
		return EPCGMetadataTypes::String;
	}

	return IsPinDefaultValueEnabled(PinLabel) ? GetDynamicPinInitialDefaultValueType() : EPCGMetadataTypes::Unknown;
}

const UPCGParamData* UPCGPythonScriptSettingsBase::CreateDynamicPinDefaultValueParamData(FPCGContext* InContext, const FName PinLabel) const
{
	if (!IsPinDefaultValueEnabled(PinLabel))
	{
		return nullptr;
	}

	if (const UPCGParamData* Data = DynamicPinInlineConstants.CreateDefaultValueParamData(InContext, PinLabel))
	{
		return Data;
	}

	// A pin only enters the map once edited, so without this an untouched pin would execute as None while displaying a number.
	UPCGParamData* InitialData = FPCGContext::NewObject_AnyThread<UPCGParamData>(InContext);
	if (!CreateInitialDefaultValueAttribute(PinLabel, InitialData->MutableMetadata()))
	{
		return nullptr;
	}

	InitialData->MutableMetadata()->AddEntry();
	return InitialData;
}

bool UPCGPythonScriptSettingsBase::IsPinDefaultValueMetadataTypeValid(const FName PinLabel, const EPCGMetadataTypes DataType) const
{
	if (PinLabel == ScriptSourcePinLabel)
	{
		return DataType == EPCGMetadataTypes::String;
	}

	return IsPinDefaultValueEnabled(PinLabel) && IsDynamicPinDefaultValueTypeValid(DataType);
}

void UPCGPythonScriptSettingsBase::RegisterDynamicPinDefaultValue(const FName PinLabel, const EPCGMetadataTypes InitialType)
{
	if (DynamicPinInlineConstants.PinIsMapped(PinLabel))
	{
		return;
	}

	FPCGPinDefaultValueInfo::FInitParams InitParams;
	InitParams.InitialType = (InitialType != EPCGMetadataTypes::Unknown) ? InitialType : GetDynamicPinInitialDefaultValueType();
	InitParams.bStartActivated = true;
	DynamicPinInlineConstants.AddDefaultValueToPin(PinLabel, MoveTemp(InitParams));
}

void UPCGPythonScriptSettingsBase::ResetDefaultValues()
{
	ResetDefaultValue(ScriptSourcePinLabel);

	Modify();
	const bool bWasReset = DynamicPinInlineConstants.ResetDefaultValues();

	// The pin type owns the constant type, so a reset gives the constant back the type of its pin.
	bool bWasRetyped = false;
	for (const FName PinLabel : InputDynamicPins.GetPinLabels())
	{
		bWasRetyped |= SyncConstantTypeToDynamicPin(PinLabel);
	}

	if (bWasReset || bWasRetyped)
	{
		OnSettingsChangedDelegate.Broadcast(this, EPCGChangeType::Settings);
	}
}

void UPCGPythonScriptSettingsBase::ResetDefaultValue(const FName PinLabel)
{
	if (PinLabel == ScriptSourcePinLabel)
	{
		SetPinDefaultValue(PinLabel, GetDefaultInlineScript());
		return;
	}

	if (!IsPinDefaultValueEnabled(PinLabel))
	{
		return;
	}

	Modify();
	const bool bWasReset = DynamicPinInlineConstants.ResetDefaultValue(PinLabel);
	const bool bWasRetyped = SyncConstantTypeToDynamicPin(PinLabel);

	if (bWasReset || bWasRetyped)
	{
		OnSettingsChangedDelegate.Broadcast(this, EPCGChangeType::Settings);
	}
}

void UPCGPythonScriptSettingsBase::SetPinDefaultValue(const FName PinLabel, const FString& DefaultValue, const bool bCreateIfNeeded)
{
	if (PinLabel == ScriptSourcePinLabel)
	{
		Modify();
		InlineScript = DefaultValue;
		OnSettingsChangedDelegate.Broadcast(this, EPCGChangeType::Node | EPCGChangeType::Edge);
		return;
	}

	if (!IsPinDefaultValueEnabled(PinLabel))
	{
		return;
	}

	Modify();
	RegisterDynamicPinDefaultValue(PinLabel);

	if (DynamicPinInlineConstants.SetPinDefaultValue(PinLabel, DefaultValue, bCreateIfNeeded))
	{
		OnSettingsChangedDelegate.Broadcast(this, EPCGChangeType::Settings);
	}
}

void UPCGPythonScriptSettingsBase::ConvertPinDefaultValueMetadataType(const FName PinLabel, const EPCGMetadataTypes DataType)
{
	if (PinLabel == ScriptSourcePinLabel || !IsPinDefaultValueEnabled(PinLabel))
	{
		return;
	}

	Modify();
	RegisterDynamicPinDefaultValue(PinLabel);

	if (DynamicPinInlineConstants.ConvertPinDefaultValueMetadataType(PinLabel, DataType))
	{
		// The pin type follows its constant, so the pin color shows the type the script receives.
		InputDynamicPins.SetPinType(InputDynamicPins.FindPinIndex(PinLabel), MakeAttributeSetPinType(DataType));
		OnSettingsChangedDelegate.Broadcast(this, EPCGChangeType::Node | EPCGChangeType::Edge | EPCGChangeType::Settings);
	}
}

void UPCGPythonScriptSettingsBase::SetPinDefaultValueIsActivated(const FName PinLabel, const bool bIsActivated, const bool bDirtySettings)
{
	if (PinLabel == ScriptSourcePinLabel)
	{
		if (bIsDefaultValueActivated == bIsActivated)
		{
			return;
		}

		if (bDirtySettings)
		{
			Modify();
		}

		bIsDefaultValueActivated = bIsActivated;

		if (bDirtySettings)
		{
			OnSettingsChangedDelegate.Broadcast(this, EPCGChangeType::Node | EPCGChangeType::Edge);
		}

		return;
	}

	if (!IsPinDefaultValueEnabled(PinLabel))
	{
		return;
	}

	if (bDirtySettings)
	{
		Modify();
	}

	RegisterDynamicPinDefaultValue(PinLabel);

	if (DynamicPinInlineConstants.SetPinDefaultValueIsActivated(PinLabel, bIsActivated) && bDirtySettings)
	{
		OnSettingsChangedDelegate.Broadcast(this, EPCGChangeType::Node | EPCGChangeType::Edge | EPCGChangeType::Settings);
	}
}

FString UPCGPythonScriptSettingsBase::GetPinDefaultValueAsString(const FName PinLabel) const
{
	if (PinLabel == ScriptSourcePinLabel)
	{
		return InlineScript;
	}

	if (!IsPinDefaultValueEnabled(PinLabel))
	{
		return {};
	}

	return DynamicPinInlineConstants.PinIsMapped(PinLabel)
			   ? DynamicPinInlineConstants.GetPinDefaultValueAsString(PinLabel)
			   : GetPinInitialDefaultValueString(PinLabel);
}

FString UPCGPythonScriptSettingsBase::GetPinInitialDefaultValueString(const FName PinLabel) const
{
	if (PinLabel == ScriptSourcePinLabel)
	{
		return GetDefaultInlineScript();
	}

	if (!IsPinDefaultValueEnabled(PinLabel))
	{
		return {};
	}

	return PCG::Private::MetadataTraits<double>::ZeroValueString();
}

EPCGSettingDefaultValueExtraFlags UPCGPythonScriptSettingsBase::GetDefaultValueExtraFlags(const FName PinLabel) const
{
	if (PinLabel == ScriptSourcePinLabel)
	{
		return EPCGSettingDefaultValueExtraFlags::WideText | EPCGSettingDefaultValueExtraFlags::MultiLineText;
	}

	return EPCGSettingDefaultValueExtraFlags::None;
}

bool UPCGPythonScriptSettingsBase::ResolveScript(FPCGContext* InContext, FString& OutScript) const
{
	check(InContext);

	if (ScriptInputMethod == EPCGPythonScriptInputMethod::File)
	{
		return ScriptPath.FilePath.IsEmpty()
			|| PCG::Python::Helpers::LoadScriptFile(InContext, ScriptPath.FilePath, OutScript);
	}

	if (InContext->InputData.GetInputCountByPin(ScriptSourcePinLabel) < 1)
	{
		if (IsPinDefaultValueActivated(ScriptSourcePinLabel))
		{
			OutScript = GetPinDefaultValueAsString(ScriptSourcePinLabel);
		}

		return true;
	}

	// Each string on the pin becomes one line of the script.
	TStringBuilder<2048> ScriptBuilder;
	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(ScriptSourcePinLabel))
	{
		TArray<FString> Values;
		if (!PCGAttributeAccessorHelpers::ExtractAllValues(Input.Data, ScriptSource, Values, InContext, EPCGAttributeAccessorFlags::StrictType))
		{
			return false;
		}

		for (const FString& Value : Values)
		{
			ScriptBuilder.Append(Value);
			ScriptBuilder.Append(TEXT("\n"));
		}
	}

	OutScript = FString(ScriptBuilder);
	return true;
}

#undef LOCTEXT_NAMESPACE
