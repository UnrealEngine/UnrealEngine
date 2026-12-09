// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGPythonDataProcessor.h"

#include "PCGContext.h"
#include "Utils/PCGLogErrors.h"

#include "Helpers/PCGPythonDataBridge.h"
#include "Helpers/PCGPythonHelpers.h"
#include "PCGPythonInteropEditorModule.h"

#include "IPythonScriptPlugin.h"
#include "PythonScriptTypes.h"
#include "String/LineEndings.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "PCGPythonDataProcessorElement"

namespace PCG::Python::DataProcessor::Constants
{
	static constexpr TCHAR BridgeVariableName[] = TEXT("_pcg_bridge");
	static constexpr TCHAR InputVariableName[] = TEXT("data_in");
	static constexpr TCHAR OutputVariableName[] = TEXT("data_out");
	static constexpr int32 ScriptBuilderInlineSize = 2048;
}

UPCGPythonDataProcessorSettings::UPCGPythonDataProcessorSettings()
{
	InlineScript = DefaultInlineScript;

	FPCGPinProperties& InputPin = InputDynamicPins.PinProperties.Emplace_GetRef(TEXT("Input"), EPCGDataType::Any, /*bMultiConnections=*/true, /*bMultiData=*/true);
	FPCGPinProperties& OutputPin = OutputDynamicPins.PinProperties.Emplace_GetRef(TEXT("Output"), EPCGDataType::Any, /*bMultiConnections=*/true, /*bMultiData=*/true);
#if WITH_EDITOR
	InputPin.Tooltip = LOCTEXT("DefaultInputPinTooltip", "Access data from this pin in your Python script via `data_in.get_typed_inputs_by_pin_label('Input', <unreal.PCGDataType>)`.");
	OutputPin.Tooltip = LOCTEXT("DefaultOutputPinTooltip", "Emit data to this pin in your Python script via `data_out.add_to_collection(<data>, 'Output', [<tags>])`.");
#endif // WITH_EDITOR
}

const FString UPCGPythonDataProcessorSettings::DefaultInlineScript = TEXT(
	"# This example expects PCGPointData on the 'Input' pin.\n"
	"data_list, _ = data_in.get_typed_inputs_by_pin_label('Input', unreal.PCGPointData)\n"
	"for data in data_list:\n"
	"    points = data.get_points()\n"
	"    # Halve the density of each point\n"
	"    new_points = []\n"
	"    for point in points:\n"
	"        point.density = 0.5\n"
	"        new_points.append(point)\n"
	"    result = unreal.PCGPointData()\n"
	"    result.set_points(new_points)\n"
	"    data_out.add_to_collection(result, 'Output', [])\n"
);

#if WITH_EDITOR

FName UPCGPythonDataProcessorSettings::GetDefaultNodeName() const
{
	return FName(TEXT("PythonDataProcessor"));
}

FText UPCGPythonDataProcessorSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Python Data Processor");
}

FText UPCGPythonDataProcessorSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Execute a Python script with direct access to PCG data collections.\n"
		"- `data_in`: the input collection containing all data from input pins.\n"
		"- `data_out`: the output writer. Call methods on it (e.g. `add_to_collection`, `set_output_collection`) to emit results to output pins.\n"
		"Dynamic pins accept any PCG data.");
}

#endif // WITH_EDITOR

FPCGElementPtr UPCGPythonDataProcessorSettings::CreateElement() const
{
	return MakeShared<FPCGPythonDataProcessorElement>();
}

TArray<FPCGPinProperties> UPCGPythonDataProcessorSettings::GetStaticPinProperties(const EPCGPinDirection Direction) const
{
	TArray<FPCGPinProperties> StaticPins;

	if (Direction == EPCGPinDirection::Input)
	{
		if (ScriptInputMethod == EPCGPythonScriptInputMethod::Input)
		{
			FPCGPinProperties& ScriptSourcePin = StaticPins.Emplace_GetRef(ScriptSourcePinLabel, EPCGDataType::Param, /*bMultiConnections=*/false, /*bMultiData=*/false);
			ScriptSourcePin.AllowedTypes = MakeAttributeSetPinType(EPCGMetadataTypes::String);
#if WITH_EDITOR
			ScriptSourcePin.Tooltip = LOCTEXT("ScriptSourcePinTooltip", "The script may be passed in as an FString attribute input.");
#endif // WITH_EDITOR
		}
	}
	else
	{
		FPCGPinProperties& DependencyPin = StaticPins.Emplace_GetRef(PCGPinConstants::DefaultExecutionDependencyLabel, EPCGDataType::Any);
#if WITH_EDITOR
		DependencyPin.Tooltip = PCGPinConstants::Tooltips::ExecutionDependencyTooltip;
#endif // WITH_EDITOR
		DependencyPin.Usage = EPCGPinUsage::DependencyOnly;
		DependencyPin.SetAdvancedPin();
	}

	return StaticPins;
}

bool FPCGPythonDataProcessorElement::ExecuteInternal(FPCGContext* InContext) const
{
	using namespace PCG::Python::DataProcessor::Constants;
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGPythonDataProcessorElement::Execute);
	check(InContext);

#if WITH_EDITOR
	const UPCGPythonDataProcessorSettings* Settings = InContext->GetInputSettings<UPCGPythonDataProcessorSettings>();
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

	UPCGPythonDataBridge* Bridge = NewObject<UPCGPythonDataBridge>(GetTransientPackage());
	Bridge->Initialize(InContext->InputData);

	// Generate the script with bridge injection. The user script is wrapped in try/finally so that
	// the injected names are always removed from the public scope, even if the script raises.
	const FString BridgePath = Bridge->GetPathName();

	TStringBuilder<ScriptBuilderInlineSize> ScriptBuilder;
	ScriptBuilder.Appendf(TEXT("%s = unreal.find_object(None, '%s')\n"), BridgeVariableName, *BridgePath);
	ScriptBuilder.Appendf(TEXT("%s = %s.get_input_collection()\n"), InputVariableName, BridgeVariableName);
	ScriptBuilder.Appendf(TEXT("%s = %s\n"), OutputVariableName, BridgeVariableName);

	// Normalize line endings, expand tabs, and trim so the 4-space indent below cannot produce a Python
	// TabError or leave `finally:` sitting on an indented line.
	FString NormalizedScript = MoveTemp(UserScript);
	UE::String::FromHostLineEndingsInline(NormalizedScript);
	NormalizedScript.ReplaceInline(TEXT("\t"), TEXT("    "));
	NormalizedScript.TrimEndInline();

	ScriptBuilder.Append(TEXT("try:\n    "));
	ScriptBuilder.Append(NormalizedScript.Replace(TEXT("\n"), TEXT("\n    ")));
	ScriptBuilder.Append(TEXT("\n"));
	ScriptBuilder.Appendf(TEXT("finally:\n    del %s, %s, %s\n"), BridgeVariableName, InputVariableName, OutputVariableName);

	FPythonCommandEx ExecCmd;
	ExecCmd.Command = FString(ScriptBuilder);
	ExecCmd.ExecutionMode = EPythonCommandExecutionMode::ExecuteFile;
	ExecCmd.FileExecutionScope = EPythonFileExecutionScope::Public;

	const bool bExecSucceeded = PythonPlugin->ExecPythonCommandEx(ExecCmd);
	if (!bExecSucceeded)
	{
		const FString ErrorSummary = PCG::Python::Helpers::ExtractErrorSummary(ExecCmd.CommandResult);
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("PythonExecFailed", "Python: {0}"), FText::FromString(ErrorSummary)), InContext);
	}
	else if (Bridge->HasOutputCollection())
	{
		InContext->OutputData = Bridge->GetOutputCollection();
	}

	Bridge->MarkAsGarbage();

	PCG::Python::Helpers::DispatchExecutionToast(InContext, Settings->bMuteEditorToast, bExecSucceeded);

#else // WITH_EDITOR
	PCGLog::LogErrorOnGraph(LOCTEXT("NodeIsEditorOnly", "The Python Data Processor node is currently Editor-only and should not be used at runtime."), InContext);
#endif // WITH_EDITOR

	return true;
}

#undef LOCTEXT_NAMESPACE
