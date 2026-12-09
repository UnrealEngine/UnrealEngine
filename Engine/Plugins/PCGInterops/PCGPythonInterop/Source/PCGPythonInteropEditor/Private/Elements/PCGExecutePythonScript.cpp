// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGExecutePythonScript.h"

#include "PCGContext.h"
#include "PCGParamData.h"
#include "PCGPythonInteropEditorModule.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGSpatialData.h"
#include "Data/PCGSplineData.h"
#include "Data/PCGSurfaceData.h"
#include "Data/PCGVolumeData.h"
#include "Helpers/PCGPythonCodeGenerator.h"
#include "Helpers/PCGPythonHelpers.h"
#include "Metadata/PCGMetadataAttributeTraits.h"
#include "Utils/PCGLogErrors.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"

#include "IPythonScriptPlugin.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGExecutePythonScript)

#define LOCTEXT_NAMESPACE "PCGExecutePythonScriptElement"

const FString UPCGExecutePythonScriptSettings::DefaultInlineScript = LOCTEXT("InlineScriptDefault", "print(\"Hello PCG World!\")").ToString();

UPCGExecutePythonScriptSettings::UPCGExecutePythonScriptSettings()
{
	InlineScript = DefaultInlineScript;
}

namespace PCGExecutePythonScript::Helpers
{
	/** Reads the first value of the data as ValueType and formats it as a Python literal. Returns false for a type the script cannot carry. */
	template <typename ValueType>
	static bool ReadLiteral(const UPCGData* InData, const FPCGAttributePropertyInputSelector& Selector, const EPCGAttributeAccessorFlags Flags, FString& OutLiteral)
	{
		ValueType Value{};
		if (!PCGAttributeAccessorHelpers::ExtractParamValue<ValueType>(InData, Selector, Value, nullptr, Flags, /*bQuiet=*/true))
		{
			return false;
		}

		if constexpr (std::is_same_v<ValueType, FName>)
		{
			OutLiteral = FPCGPythonCodeGenerator::MakeLiteral(Value.ToString());
		}
		else if constexpr (std::is_same_v<ValueType, bool>)
		{
			OutLiteral = FPCGPythonCodeGenerator::MakeLiteral(Value);
		}
		else if constexpr (std::is_floating_point_v<ValueType>)
		{
			OutLiteral = FPCGPythonCodeGenerator::MakeLiteral(static_cast<double>(Value));
		}
		else if constexpr (std::is_integral_v<ValueType>)
		{
			OutLiteral = FPCGPythonCodeGenerator::MakeLiteral(static_cast<int64>(Value));
		}
		else if constexpr (requires { FPCGPythonCodeGenerator::MakeLiteral(Value); })
		{
			OutLiteral = FPCGPythonCodeGenerator::MakeLiteral(Value);
		}
		else
		{
			return false;
		}

		return true;
	}

	/** Returns the value type an attribute set pin declares. */
	static EPCGMetadataTypes GetDeclaredValueType(const FPCGDataTypeIdentifier& PinType)
	{
		const EPCGMetadataTypes ValueType = static_cast<EPCGMetadataTypes>(PinType.CustomSubtype);
		return (FPCGDataTypeInfoParam::HasValidSubtype(PinType) && FPCGPythonCodeGenerator::IsSupportedMetadataType(ValueType)) ? ValueType : EPCGMetadataTypes::Unknown;
	}

	/** Formats the first value of the data's latest attribute as a Python literal, converted to ExpectedType unless it is Unknown. Returns false if it cannot be read. */
	static bool ExtractFirstValueLiteral(const UPCGData* InData, const EPCGMetadataTypes ExpectedType, FString& OutLiteral, int32& OutEntryCount)
	{
		if (!InData)
		{
			return false;
		}

		const FPCGAttributePropertyInputSelector Selector = FPCGAttributePropertyInputSelector().CopyAndFixLast(InData);

		const TUniquePtr<const IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(InData, Selector);
		const TUniquePtr<const IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateConstKeys(InData, Selector);
		if (!Accessor || !Keys || Keys->GetNum() < 1)
		{
			return false;
		}

		OutEntryCount = Keys->GetNum();

		const bool bConvert = (ExpectedType != EPCGMetadataTypes::Unknown);
		const EPCGMetadataTypes ReadType = bConvert ? ExpectedType : static_cast<EPCGMetadataTypes>(Accessor->GetUnderlyingType());
		constexpr EPCGAttributeAccessorFlags ConvertFlags = EPCGAttributeAccessorFlags::AllowBroadcast | EPCGAttributeAccessorFlags::AllowConstructible;
		const EPCGAttributeAccessorFlags Flags = bConvert ? ConvertFlags : EPCGAttributeAccessorFlags::StrictType;

		return PCGMetadataAttribute::CallbackWithRightType(static_cast<uint16>(ReadType), [InData, &Selector, Flags, &OutLiteral](auto TypeTag) -> bool
		{
			return ReadLiteral<decltype(TypeTag)>(InData, Selector, Flags, OutLiteral);
		});
	}

	/** Logs that the value of an input pin could not be read, so the script receives None. */
	static void LogUnreadableInput(FPCGContext* InContext, const FName PinLabel, const EPCGMetadataTypes DeclaredType)
	{
		const FText Message = (DeclaredType == EPCGMetadataTypes::Unknown)
			? FText::Format(
				LOCTEXT("UnreadableUntypedInput", "Could not read a value from input pin '{0}'. It will be None in Python."),
				FText::FromName(PinLabel))
			: FText::Format(
				LOCTEXT("UnreadableScalarInput", "Could not read a {1} value from input pin '{0}'. It will be None in Python."),
				FText::FromName(PinLabel),
				PCG::Private::GetTypeNameText(static_cast<uint16>(DeclaredType)));
		PCGLog::LogWarningOnGraph(Message, InContext);
	}

	/** Returns the descriptor of one dynamic input pin. Logs a warning for anything the script cannot receive, which then arrives as None. */
	static FPCGPythonCodeGenerator::FInputPin ResolveInputPin(FPCGContext* InContext, const UPCGExecutePythonScriptSettings* InSettings, const FPCGPinProperties& PinProperties)
	{
		FPCGPythonCodeGenerator::FInputPin InputPin;
		InputPin.Label = PinProperties.Label;

		const EPCGMetadataTypes DeclaredType = GetDeclaredValueType(PinProperties.AllowedTypes);
		int32 EntryCount = 0;

		const TArray<FPCGTaggedData> PinData = InContext->InputData.GetInputsByPin(PinProperties.Label);
		if (PinData.IsEmpty() || !PinData[0].Data)
		{
			// An unconnected pin falls back to the inline constant the user set on it.
			if (InSettings->IsPinDefaultValueActivated(PinProperties.Label))
			{
				// A pin that cannot hold a constant has no data here, and None is the expected value for it.
				const UPCGParamData* ConstantData = InSettings->CreateDynamicPinDefaultValueParamData(InContext, PinProperties.Label);
				if (ConstantData && !ExtractFirstValueLiteral(ConstantData, DeclaredType, InputPin.PythonLiteral, EntryCount))
				{
					LogUnreadableInput(InContext, PinProperties.Label, DeclaredType);
				}
			}

			return InputPin;
		}

		const UPCGData* Data = PinData[0].Data;

		// Param data carries a value, so it becomes a Python value. Any other data crosses as an object.
		if (!Data->IsA<UPCGParamData>())
		{
			// The script gets its own copy, because data that came from upstream is shared and cached.
			if (const UPCGData* DataCopy = Data->DuplicateData(InContext))
			{
				InputPin.ObjectPath = DataCopy->GetPathName();
			}
			else
			{
				const FText Message = FText::Format(
					LOCTEXT("UncopyableInput", "Could not copy the data on input pin '{0}'. It will be None in Python."),
					FText::FromName(PinProperties.Label));
				PCGLog::LogWarningOnGraph(Message, InContext);
			}

			return InputPin;
		}

		if (!ExtractFirstValueLiteral(Data, DeclaredType, InputPin.PythonLiteral, EntryCount))
		{
			// Without entries the data has nothing to read, which is a different problem than a value of the wrong type.
			if (EntryCount == 0)
			{
				const FText Message = FText::Format(
					LOCTEXT("EmptyScalarInput", "Input pin '{0}' has no entries. It will be None in Python."),
					FText::FromName(PinProperties.Label));
				PCGLog::LogWarningOnGraph(Message, InContext);
			}
			else
			{
				LogUnreadableInput(InContext, PinProperties.Label, DeclaredType);
			}

			return InputPin;
		}

		if (EntryCount > 1)
		{
			const FText Message = FText::Format(
				LOCTEXT("ExtraScalarEntries", "Input pin '{0}' has {1} entries. Python receives the first one."),
				FText::FromName(PinProperties.Label),
				FText::AsNumber(EntryCount));
			PCGLog::LogWarningOnGraph(Message, InContext);
		}

		return InputPin;
	}

	/** Builds the code generator input descriptor for every dynamic input pin, in declaration order. */
	static TArray<FPCGPythonCodeGenerator::FInputPin> GatherInputPins(FPCGContext* InContext, const UPCGExecutePythonScriptSettings* InSettings)
	{
		TArray<FPCGPythonCodeGenerator::FInputPin> InputPins;
		InputPins.Reserve(InSettings->InputDynamicPins.Num());

		for (const FPCGPinProperties& PinProperties : InSettings->InputDynamicPins.PinProperties)
		{
			InputPins.Add(ResolveInputPin(InContext, InSettings, PinProperties));
		}

		return InputPins;
	}

	/** Builds the code generator output descriptor for every dynamic output pin, in declaration order. */
	static TArray<FPCGPythonCodeGenerator::FOutputPin> GatherOutputPins(const UPCGExecutePythonScriptSettings* InSettings)
	{
		TArray<FPCGPythonCodeGenerator::FOutputPin> OutputPins;
		OutputPins.Reserve(InSettings->OutputDynamicPins.Num());

		for (const FPCGPinProperties& PinProperties : InSettings->OutputDynamicPins.PinProperties)
		{
			OutputPins.Add({PinProperties.Label, PinProperties.AllowedTypes});
		}

		return OutputPins;
	}

	/** Reports pins in either direction whose labels collapse to the same Python name. */
	static void WarnOnIdentifierCollisions(FPCGContext* InContext, const UPCGExecutePythonScriptSettings* InSettings)
	{
		TMap<FString, FName> SeenIdentifiers;
		SeenIdentifiers.Reserve(InSettings->OutputDynamicPins.Num() + InSettings->InputDynamicPins.Num());

		// Outputs come first so that a collision names the output pin as the one already holding the name.
		for (const FPCGDynamicPinContainer* Container : {&InSettings->OutputDynamicPins, &InSettings->InputDynamicPins})
		{
			for (const FPCGPinProperties& PinProperties : Container->PinProperties)
			{
				FString Identifier = FPCGPythonCodeGenerator::ToPythonIdentifier(PinProperties.Label.ToString());
				if (const FName* Existing = SeenIdentifiers.Find(Identifier))
				{
					// An input and an output with the same label share one variable on purpose.
					if (*Existing == PinProperties.Label)
					{
						continue;
					}

					const FText Message = FText::Format(
						LOCTEXT("IdentifierCollision", "Pins '{0}' and '{1}' both become the Python name '{2}'. Only one of them is usable."),
						FText::FromName(*Existing),
						FText::FromName(PinProperties.Label),
						FText::FromString(Identifier));
					PCGLog::LogWarningOnGraph(Message, InContext);
					continue;
				}

				SeenIdentifiers.Add(MoveTemp(Identifier), PinProperties.Label);
			}
		}
	}
} // namespace PCGExecutePythonScript::Helpers

FName UPCGExecutePythonScriptSettings::GetDefaultNodeName() const
{
	return FName(TEXT("ExecutePythonScript"));
}

FText UPCGExecutePythonScriptSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Execute Python Script");
}

FText UPCGExecutePythonScriptSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Execute a Python script where every pin is a Python variable.\n"
		"- Each input pin name holds a copy of the connected data, or a value when the pin carries an attribute set.\n"
		"- Each output pin name starts as None. Assign it in the script to emit that value.\n"
		"- A pin with a value type always gives the script that type and only accepts that type back.\n"
		"- A list assigned to an output pin becomes one entry per item.\n"
		"- An unconnected input pin falls back to its inline constant.\n"
		"- Add pins with the [+] buttons on the node. Rename a pin to rename its variable. Change a pin type from its context menu.");
}

FPCGPinProperties UPCGExecutePythonScriptSettings::CreateDefaultDynamicPin(const EPCGPinDirection Direction) const
{
	FPCGPinProperties PinProperties = Super::CreateDefaultDynamicPin(Direction);

	// An input pin is a single Python variable, so it takes one data from one connection. It starts typed like its inline constant.
	if (Direction == EPCGPinDirection::Input)
	{
		PinProperties.AllowedTypes = MakeAttributeSetPinType(GetDynamicPinInitialDefaultValueType());
		PinProperties.bAllowMultipleData = false;
		PinProperties.SetAllowMultipleConnections(false);
	}

	return PinProperties;
}

TArray<FPCGDataTypeIdentifier> UPCGExecutePythonScriptSettings::GetSelectableDynamicPinTypes(const EPCGPinDirection Direction) const
{
	// An attribute set without a value type takes the type of whatever crosses it.
	TArray<FPCGDataTypeIdentifier> PinTypes = {FPCGDataTypeIdentifier(EPCGDataType::Any), FPCGDataTypeIdentifier(FPCGDataTypeInfoParam::AsId())};

	for (uint8 TypeIndex = 0; TypeIndex < static_cast<uint8>(EPCGMetadataTypes::Count); ++TypeIndex)
	{
		const EPCGMetadataTypes ValueType = static_cast<EPCGMetadataTypes>(TypeIndex);
		if (FPCGPythonCodeGenerator::IsSupportedMetadataType(ValueType))
		{
			PinTypes.Add(MakeAttributeSetPinType(ValueType));
		}
	}

	PinTypes.Add(FPCGDataTypeIdentifier(FPCGDataTypeInfoPoint::AsId()));
	PinTypes.Add(FPCGDataTypeIdentifier(FPCGDataTypeInfoSpline::AsId()));
	PinTypes.Add(FPCGDataTypeIdentifier(FPCGDataTypeInfoSurface::AsId()));
	PinTypes.Add(FPCGDataTypeIdentifier(FPCGDataTypeInfoVolume::AsId()));
	PinTypes.Add(FPCGDataTypeIdentifier(FPCGDataTypeInfoSpatial::AsId()));

	return PinTypes;
}

bool UPCGExecutePythonScriptSettings::IsDynamicPinDefaultValueTypeValid(const EPCGMetadataTypes DataType) const
{
	return FPCGPythonCodeGenerator::IsSupportedMetadataType(DataType);
}

FPCGElementPtr UPCGExecutePythonScriptSettings::CreateElement() const
{
	return MakeShared<FPCGExecutePythonScriptElement>();
}

TArray<FPCGPinProperties> UPCGExecutePythonScriptSettings::GetStaticPinProperties(const EPCGPinDirection Direction) const
{
	TArray<FPCGPinProperties> StaticPins;

	if (Direction == EPCGPinDirection::Input)
	{
		if (ScriptInputMethod == EPCGPythonScriptInputMethod::Input)
		{
			FPCGPinProperties& ScriptSourcePin = StaticPins.Emplace_GetRef(ScriptSourcePinLabel, EPCGDataType::Param);
			ScriptSourcePin.Tooltip = LOCTEXT("ScriptSourcePinTooltip", "The script may be passed in as an FString attribute input.");
		}
	}
	else
	{
		FPCGPinProperties& DependencyPin = StaticPins.Emplace_GetRef(PCGPinConstants::DefaultExecutionDependencyLabel, EPCGDataType::Any);
		DependencyPin.Tooltip = PCGPinConstants::Tooltips::ExecutionDependencyTooltip;
		DependencyPin.Usage = EPCGPinUsage::DependencyOnly;
	}

	return StaticPins;
}

bool FPCGExecutePythonScriptElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGExecutePythonScriptElement::Execute);
	check(InContext);

	using namespace PCGExecutePythonScript::Helpers;

	const UPCGExecutePythonScriptSettings* Settings = InContext->GetInputSettings<UPCGExecutePythonScriptSettings>();
	check(Settings);

	IPythonScriptPlugin* PythonPlugin = PCG::Python::Helpers::GetAvailablePythonPlugin(InContext);
	if (!PythonPlugin)
	{
		return true;
	}

	FString UserScript;
	if (!Settings->ResolveScript(InContext, UserScript) || UserScript.IsEmpty())
	{
		return true;
	}

	WarnOnIdentifierCollisions(InContext, Settings);

	const TArray<FPCGPythonCodeGenerator::FInputPin> InputPins = GatherInputPins(InContext, Settings);
	const TArray<FPCGPythonCodeGenerator::FOutputPin> OutputPins = GatherOutputPins(Settings);
	const FString ScriptFilePath = (Settings->ScriptInputMethod == EPCGPythonScriptInputMethod::File) ? Settings->ScriptPath.FilePath : FString();

	FPCGPythonCodeGenerator CodeGenerator(*PythonPlugin);
	const FPCGPythonCodeGenerator::FExecutionResult Result = CodeGenerator.Execute(InContext, UserScript, ScriptFilePath, InputPins, OutputPins, Settings->bLogGeneratedScript);

	for (const FPCGPythonCodeGenerator::FWarning& Warning : Result.Warnings)
	{
		PCGLog::LogWarningOnGraph(FText::FromString(Warning.Message), InContext);
	}

	const bool bSucceeded = (Result.Status == FPCGPythonCodeGenerator::EExecutionStatus::Success);
	if (!bSucceeded)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("PythonExecutionFailed", "Python: {0}"), FText::FromString(Result.ErrorSummary)), InContext);
		UE_LOGF(LogPCGPython, Error, "Python traceback:\n%ls", *Result.FullTraceback);
	}

	PCG::Python::Helpers::DispatchExecutionToast(InContext, Settings->bMuteEditorToast, bSucceeded);

	return true;
}

#undef LOCTEXT_NAMESPACE
