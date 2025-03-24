// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/Elements/PCGCustomHLSLKernel.h"

#include "PCGComputeGraphElement.h"
#include "PCGContext.h"
#include "PCGModule.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/Elements/PCGCustomHLSL.h"

#include "Internationalization/Regex.h"
#include "Containers/StaticArray.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGCustomHLSLKernel)

#define LOCTEXT_NAMESPACE "PCGCustomHLSLKernel"

namespace PCGCustomHLSLKernel
{
	constexpr TCHAR AttributeFunctionGet[] = { TEXT("Get") };
	constexpr TCHAR AttributeFunctionSet[] = { TEXT("Set") };

	void ConvertObjectPathToShaderFilePath(FString& InOutPath)
	{
		// Shader compiler recognizes "/Engine/Generated/..." path as special. 
		// It doesn't validate file suffix etc.
		InOutPath = FString::Printf(TEXT("/Engine/Generated/UObject%s.ush"), *InOutPath);
		// Shader compilation result parsing will break if it finds ':' where it doesn't expect.
		InOutPath.ReplaceCharInline(TEXT(':'), TEXT('@'));
	}

	FString GetKernelAttributeKeyAsString(const FPCGKernelAttributeKey& Key)
	{
		return FString::Format(TEXT("'{0}'"), { Key.Name.ToString() });
	}

	FString GetDataTypeString(EPCGDataType Type)
	{
		const UEnum* DataTypeEnum = StaticEnum<EPCGDataType>();
		check(DataTypeEnum);

		return DataTypeEnum->GetValueOrBitfieldAsString(static_cast<int64>(Type));
	}
}

#if WITH_EDITOR
void UPCGCustomHLSLKernel::Initialize(const UPCGSettings* InSettings, bool bLogDescriptions)
{
	Super::Initialize(InSettings, bLogDescriptions);

	InitEntryPoint();

	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);

	FRegexMatcher FunctionsModuleMatcher(FRegexPattern(PCGHLSLElement::AttributeFunctionPattern), CustomHLSLSettings->ShaderFunctions);

	auto ParseAttributeFunctions = [](const FString& SourceToParse, TArray<FPCGParsedAttributeFunction>& OutParsedAttributeFunctions)
	{
		const UEnum* AttributeTypeEnum = StaticEnum<EPCGKernelAttributeType>();
		check(AttributeTypeEnum);

		FRegexMatcher ModuleMatcher(FRegexPattern(PCGHLSLElement::AttributeFunctionPattern), SourceToParse);

		while (ModuleMatcher.FindNext())
		{
			const int64 AttributeType = AttributeTypeEnum->GetValueByNameString(ModuleMatcher.GetCaptureGroup(PCGHLSLElement::AttributeTypeCaptureGroup));

			OutParsedAttributeFunctions.Emplace(
				ModuleMatcher.GetCaptureGroup(PCGHLSLElement::AttributePinCaptureGroup),
				ModuleMatcher.GetCaptureGroup(PCGHLSLElement::AttributeFunctionCaptureGroup),
				AttributeType,
				ModuleMatcher.GetCaptureGroup(PCGHLSLElement::AttributeNameCaptureGroup),
				ModuleMatcher.GetMatchBeginning());
		}
	};

	ParseAttributeFunctions(CustomHLSLSettings->ShaderSource, SourceParsedAttributeFunctions);
	ParseAttributeFunctions(CustomHLSLSettings->ShaderFunctions, FunctionsParsedAttributeFunctions);

	auto ParseCopyElementFunctions = [](const FString& SourceToParse, TArray<FPCGParsedCopyElementFunction>& OutParsedCopyElementFunctions)
	{
		/** Regex for parsing usages of CopyElementFrom function. */
		constexpr TCHAR CopyElementPattern[] = { TEXT(/*TargetPin*/"([a-zA-Z0-9]+)" "_CopyElementFrom_" /*SourcePin*/"([a-zA-Z0-9]+)\\s*\\(") };
		constexpr int CopyElementTargetPinCaptureGroup = 1;
		constexpr int CopyElementSourcePinCaptureGroup = 2;

		FRegexMatcher ModuleMatcher(FRegexPattern(CopyElementPattern), SourceToParse);

		while (ModuleMatcher.FindNext())
		{
			OutParsedCopyElementFunctions.Emplace(
				ModuleMatcher.GetCaptureGroup(CopyElementSourcePinCaptureGroup),
				ModuleMatcher.GetCaptureGroup(CopyElementTargetPinCaptureGroup));
		}
	};

	ParseCopyElementFunctions(CustomHLSLSettings->ShaderSource, SourceParsedCopyElementFunctions);
	ParseCopyElementFunctions(CustomHLSLSettings->ShaderFunctions, FunctionsParsedCopyElementFunctions);
}
#endif // WITH_EDITOR

const UPCGSettings* UPCGCustomHLSLKernel::GetSettings() const
{
	return Settings;
}

bool UPCGCustomHLSLKernel::IsKernelDataValid(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGCustomHLSLKernel::IsKernelDataValid);

	if (!Super::IsKernelDataValid(InContext))
	{
		return false;
	}

	if (InContext)
	{
		FText* ErrorTextPtr = nullptr;
#if PCG_KERNEL_LOGGING_ENABLED
		FText ErrorText;
		ErrorTextPtr = &ErrorText;
#endif

		if (!AreAttributesValid(InContext, ErrorTextPtr))
		{
			if (ErrorTextPtr)
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, *ErrorTextPtr);
			}
			return false;
		}
	}

	return true;
}

bool UPCGCustomHLSLKernel::ComputeOutputBindingDataDesc(const UPCGComputeGraph* InGraph, FName InOutputPinLabel, UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const
{
	check(InGraph);
	check(InBinding);
	
	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);

	FPCGDataCollectionDesc OutputDataDesc;

	const FPCGPinPropertiesGPU* OutputPinProperties = CustomHLSLSettings->OutputPins.FindByPredicate([InOutputPinLabel](const FPCGPinPropertiesGPU& InProps) {return InProps.Label == InOutputPinLabel; });
	if (!OutputPinProperties)
	{
		OutDataDesc = {};
		return true;
	}

	const FName FirstOutputPinLabel = CustomHLSLSettings->OutputPins[0].Label;

	// The primary output pin follows any rules prescribed by kernel type.
	if (InOutputPinLabel == FirstOutputPinLabel && CustomHLSLSettings->KernelType == EPCGKernelType::PointProcessor)
	{
		FPCGDataCollectionDesc InputDesc;

		if (const FPCGPinProperties* FirstInputPinProps = GetFirstPointInputPin())
		{
			const FPCGKernelPin FirstKernelPin(KernelIndex, FirstInputPinProps->Label, /*bIsInput=*/true);

			if (!InBinding->ComputeKernelPinDataDesc(FirstKernelPin, &InputDesc))
			{
				ensure(false);
				return false;
			}
		}

		OutputDataDesc = MoveTemp(InputDesc);
	}
	else if (InOutputPinLabel == FirstOutputPinLabel && CustomHLSLSettings->KernelType == EPCGKernelType::PointGenerator)
	{
		// Generators always produce a single point data with known point count.
		OutputDataDesc.DataDescs.Emplace(EPCGDataType::Point, CustomHLSLSettings->PointCount);
	}
	else if (ensure(OutputPinProperties))
	{
		ComputeDataDescFromPinProperties(*OutputPinProperties, MakeArrayView(CustomHLSLSettings->InputPins), InBinding, OutputDataDesc);
	}

	for (const FPCGKernelAttributeKey& AttributeKey : CustomHLSLSettings->KernelAttributeKeys)
	{
		// Add attributes that will be created for this pin on the GPU.
		if (const TArray<TTuple<FPCGKernelAttributeKey, bool>>* Keys = CustomHLSLSettings->PinToAttributeKeys.Find(InOutputPinLabel))
		{
			const TTuple<FPCGKernelAttributeKey, bool>* Pair = Keys->FindByPredicate([AttributeKey](const TTuple<FPCGKernelAttributeKey, bool>& Pair) { return Pair.Key == AttributeKey; });
			if (!Pair || !Pair->Value)
			{
				// Not created on GPU.
				continue;
			}

			for (FPCGDataDesc& DataDesc : OutputDataDesc.DataDescs)
			{
				const int32 AttributeId = InBinding->GetAttributeId(AttributeKey);

				if (AttributeId != INDEX_NONE)
				{
					const FPCGKernelAttributeDesc AttributeDesc(AttributeId, AttributeKey.Type, AttributeKey.Name);
					DataDesc.AttributeDescs.AddUnique(AttributeDesc);
				}
			}
		}
	}

	// Try to propagate string keys across node. Not trivial because there could be one or more string key attributes on input pins and on output pins,
	// and it is in general hard to determine from source which string keys from input are being written to outputs. Try first collecting all string keys
	// from matching attribute names (across all input pins), and then fall back to collecting keys from all string key attributes across all inputs.
	bool bOutputHasStringKeys = false;

	for (const FPCGDataDesc& DataDesc : OutputDataDesc.DataDescs)
	{
		auto HasStringKey = [](const FPCGKernelAttributeDesc& InAttributeDesc)
			{
				return InAttributeDesc.Type == EPCGKernelAttributeType::StringKey || InAttributeDesc.Type == EPCGKernelAttributeType::Name;
			};

		if (DataDesc.AttributeDescs.FindByPredicate(HasStringKey))
		{
			bOutputHasStringKeys = true;
			break;
		}
	}

	if (bOutputHasStringKeys)
	{
		TArray<FPCGDataCollectionDesc> RelevantInputDataDescs;

		// Collect descriptions of input data items that have string key attributes.
		for(const FPCGPinProperties& PinProps : CustomHLSLSettings->InputPins)
		{
			FPCGDataCollectionDesc InputPinDesc;
			const FPCGKernelPin InputKernelPin(KernelIndex, PinProps.Label, /*bIsInput=*/true);
			ensure(InBinding->ComputeKernelPinDataDesc(InputKernelPin, &InputPinDesc));

			bool bFoundStringKeyAttribute = false;

			for (FPCGDataDesc& DataDesc : OutputDataDesc.DataDescs)
			{
				for (FPCGKernelAttributeDesc& AttributeDesc : DataDesc.AttributeDescs)
				{
					bFoundStringKeyAttribute |= (AttributeDesc.Type == EPCGKernelAttributeType::StringKey || AttributeDesc.Type == EPCGKernelAttributeType::Name);
				}
			}

			if (bFoundStringKeyAttribute)
			{
				RelevantInputDataDescs.Add(InputPinDesc);
			}
		}

		if (!RelevantInputDataDescs.IsEmpty())
		{
			for (FPCGDataDesc& DataDesc : OutputDataDesc.DataDescs)
			{
				for (FPCGKernelAttributeDesc& AttributeDesc : DataDesc.AttributeDescs)
				{
					if (AttributeDesc.Type != EPCGKernelAttributeType::StringKey && AttributeDesc.Type != EPCGKernelAttributeType::Name)
					{
						continue;
					}

					bool bFoundMatchingAttribute = false;

					for (const FPCGDataCollectionDesc& InputPinDataDesc : RelevantInputDataDescs)
					{
						// Try to find string keys for matching attributes on inputs. E.g. if we are processing an output attribute named 'MeshPath',
						// look at data on all input pins for an attribute named MeshPath and assume we could use any of its values - copy the string keys.
						for (const FPCGDataDesc& InputDataDesc : InputPinDataDesc.DataDescs)
						{
							for (const FPCGKernelAttributeDesc& InputAttributeDesc : InputDataDesc.AttributeDescs)
							{
								const bool bIsString = InputAttributeDesc.Type == EPCGKernelAttributeType::StringKey || InputAttributeDesc.Type == EPCGKernelAttributeType::Name;
								if (bIsString && InputAttributeDesc.Name == AttributeDesc.Name)
								{
									AttributeDesc.AddUniqueStringKeys(InputAttributeDesc.GetUniqueStringKeys());
									bFoundMatchingAttribute = true;
									break;
								}
							}
						}
					}

					if (!bFoundMatchingAttribute)
					{
						// We didn't find an exact attribute. Fall back to finding any and all string keys. This is concerning and perhaps we can
						// have additional hinting mechanisms in the kernel source or in the node UI.
						for (const FPCGDataCollectionDesc& InputPinDataDesc : RelevantInputDataDescs)
						{
							// Try to find string keys for matching attributes on inputs. E.g. if we are processing an output attribute named 'MeshPath',
							// look at data on all input pins for an attribute named MeshPath and assume we could use any of its values - copy the string keys.
							for (const FPCGDataDesc& InputDataDesc : InputPinDataDesc.DataDescs)
							{
								for (const FPCGKernelAttributeDesc& InputAttributeDesc : InputDataDesc.AttributeDescs)
								{
									if (InputAttributeDesc.Type == EPCGKernelAttributeType::StringKey || InputAttributeDesc.Type == EPCGKernelAttributeType::Name)
									{
										AttributeDesc.AddUniqueStringKeys(InputAttributeDesc.GetUniqueStringKeys());
									}
								}
							}
						}
					}
				}
			}
		}
		else
		{
			// If there were no string keys found on any input pin then we are in a bad place. String values cannot be built on the GPU, they must
			// come in through an input.
			UE_LOG(LogPCG, Warning, TEXT("No incoming attributes to obtain string keys from."));
		}
	}

	OutDataDesc = MoveTemp(OutputDataDesc);
	return true;
}

#if WITH_EDITOR
FString UPCGCustomHLSLKernel::GetCookedSource(const UPCGComputeGraph* InComputeGraph) const
{
	check(InComputeGraph);

	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);
	FString Source = CustomHLSLSettings->ShaderSource;
	FString Functions = TEXT("\n\n// User kernel functions\n") + CustomHLSLSettings->ShaderFunctions;

	ProcessShaderSource(InComputeGraph, Source, Functions);

	FString ShaderPathName = CustomHLSLSettings->GetPathName();
	PCGCustomHLSLKernel::ConvertObjectPathToShaderFilePath(ShaderPathName);

	//const bool bHasKernelKeyword = Source.Contains(TEXT("KERNEL"), ESearchCase::CaseSensitive);

	FString Includes;
	{
		// Add with caution: Pulling in external includes has the danger that 1) we may pull in more than we expect
		// if they include additional things in the future, and 2) if their functions change it could break user's
		// kernel source. The latter may be mitigated by branching our own PCG version of these if needed in the future.

		// TODO bring these in via additional sources so that their contents get hashed. Also these could generate declarations.
		Includes += TEXT("#include \"/Engine/Private/ComputeShaderUtils.ush\"\n");
		Includes += TEXT("#include \"/Engine/Private/Quaternion.ush\"\n");
		Includes += TEXT("#include \"/Plugin/PCG/Private/PCGShaderUtils.ush\"\n");
		Includes += TEXT("#include \"/Plugin/PCG/Private/PCGShaderUtilsInternal.ush\"\n");
	}

	const FIntVector GroupSize(PCGComputeConstants::THREAD_GROUP_SIZE, 1, 1);
	const FString KernelFunc = FString::Printf(
		TEXT("[numthreads(%d, %d, %d)]\nvoid %s(uint3 GroupId : SV_GroupID, uint GroupIndex : SV_GroupIndex)"),
		GroupSize.X, GroupSize.Y, GroupSize.Z, *GetEntryPoint());

	const FString UnWrappedDispatchThreadId = FString::Printf(
		TEXT("GetUnWrappedDispatchThreadId(GroupId, GroupIndex, %d)"),
		GroupSize.X * GroupSize.Y * GroupSize.Z
	);

	// Used to signal that a kernel has executed. Set the most significant bit in NumData.
	FString SetAsExecuted = TEXT("    // Signal kernel executed by setting the most significant bit of NumData.\n");

	for (const FPCGPinPropertiesGPU& PinProps : CustomHLSLSettings->OutputPins)
	{
		SetAsExecuted += FString::Format(TEXT("    if (all(GroupId == 0u) && GroupIndex == 0) {0}_SetAsExecutedInternal();\n"), { PinProps.Label.ToString() });
	}

	// Per-kernel-type preamble. Set up shader inputs and initialize output data.
	FString KernelSpecificPreamble = TEXT("    // Kernel preamble\n");

	auto AddThreadInfoForPin = [&KernelSpecificPreamble](FName PinLabel)
		{
			KernelSpecificPreamble += FString::Format(TEXT(
				"    uint {0}_DataIndex;\n"
				"    if (!{0}_GetThreadData(ThreadIndex, {0}_DataIndex, ElementIndex)) return;\n"),
				{ PinLabel.ToString() });
		};

	if (CustomHLSLSettings->KernelType == EPCGKernelType::PointProcessor)
	{
		const FPCGPinProperties* InputPin = GetFirstPointInputPin();
		const FPCGPinPropertiesGPU* OutputPin = GetFirstPointOutputPin();

		if (InputPin && OutputPin)
		{
			KernelSpecificPreamble += TEXT("    uint ElementIndex; // Assumption - element index identical in input and output data.\n");

			AddThreadInfoForPin(InputPin->Label);
			AddThreadInfoForPin(OutputPin->Label);

			// If input point is invalid, mark output point as invalid and abort.
			KernelSpecificPreamble += FString::Format(TEXT(
				"    if ({0}_IsPointRemoved({0}_DataIndex, ElementIndex))\n"
				"    {\n"
				"        {1}_RemovePoint({1}_DataIndex, ElementIndex);\n"
				"        return;\n"
				"    }\n"),
				{ InputPin->Label.ToString(), OutputPin->Label.ToString() });

			// Automatically copy value of all attributes for this element.
			// TODO pass in IDs of attributes that are actually present.
			KernelSpecificPreamble += FString::Format(TEXT(
				"\n"
				"// Point processor always initializes outputs by copying input data elements.\n"
				"PCG_COPY_ALL_ATTRIBUTES_TO_OUTPUT({1}, {0}, {1}_DataIndex, ElementIndex, {0}_DataIndex, ElementIndex);\n"),
				{ InputPin->Label.ToString(), OutputPin->Label.ToString() });
		}
	}
	else if (CustomHLSLSettings->KernelType == EPCGKernelType::PointGenerator)
	{
		KernelSpecificPreamble += FString::Format(TEXT("    const uint NumPoints = {0};\n"), { CustomHLSLSettings->PointCount });

		if (const FPCGPinPropertiesGPU* OutputPin = GetFirstPointOutputPin())
		{
			KernelSpecificPreamble += TEXT("uint ElementIndex; // Assumption - element index identical in input and output data.\n");

			AddThreadInfoForPin(OutputPin->Label);

			KernelSpecificPreamble += FString::Format(TEXT(
				"    \n"
				"    // Initialize all values to defaults for output pin {0}\n"
				"    {0}_InitializePoint({0}_DataIndex, ElementIndex);\n"),
				{ OutputPin->Label.ToString() });
		}
	}

	FString Result;

	// TODO: Support KERNEL keyword in shader source. Could be handy for external source assets and breaking kernels into sections to
	// support pin/attribute declarations, etc.
	/*if (bHasKernelKeyword)
	{
		Source.ReplaceInline(TEXT("KERNEL"), TEXT("void __kernel_func(uint ThreadIndex)"), ESearchCase::CaseSensitive);

		Result = FString::Printf(TEXT(
			"#line 0 \"%s\"\n" // ShaderPathName
			"%s\n" // Includes
			"%s\n" // Functions
			"%s\n" // Source
			"%s { __kernel_func(%s); }\n"), // KernelFunc, UnWrappedDispatchThreadId
			*ShaderPathName, *Includes, *Functions, *Source, *KernelFunc, *UnWrappedDispatchThreadId);
	}
	else*/
	{
		Result = FString::Printf(TEXT(
			"%s\n\n" // Includes
			"%s\n\n" // Functions
			"%s\n" // KernelFunc
			"{\n"
			"%s\n" // SetAsExecuted
			"	const uint ThreadIndex = %s;\n" // UnWrappedDispatchThreadId
			"	if (ThreadIndex >= GetNumThreads().x) return;\n"
			"%s\n" // KernelSpecificPreamble
			"#line 0 \"%s\"\n" // ShaderPathName
			"%s\n" // Source
			"}\n"),
			*Includes, *Functions, *KernelFunc, *SetAsExecuted, *UnWrappedDispatchThreadId, *KernelSpecificPreamble, *ShaderPathName, *Source);
	}

	return Result;
}
#endif // WITH_EDITOR

int UPCGCustomHLSLKernel::ComputeThreadCount(const UPCGDataBinding* InBinding) const
{
	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);
	int ThreadCount = 0;

	if (CustomHLSLSettings->KernelType == EPCGKernelType::PointGenerator)
	{
		// Point generator has fixed thread count.
		ThreadCount = CustomHLSLSettings->PointCount;
	}
	else if (CustomHLSLSettings->KernelType == EPCGKernelType::PointProcessor)
	{
		// Processing volume depends on data arriving on primary pin.
		if (const FPCGPinProperties* InputPin = GetFirstPointInputPin())
		{
			ThreadCount = GetElementCountForInputPin(*InputPin, InBinding);
		}
	}
	else if (CustomHLSLSettings->KernelType == EPCGKernelType::Custom)
	{
		if (CustomHLSLSettings->DispatchThreadCount == EPCGDispatchThreadCount::FromFirstOutputPin)
		{
			if (const FPCGPinPropertiesGPU* OutputPin = CustomHLSLSettings->OutputPins.IsEmpty() ? nullptr : &CustomHLSLSettings->OutputPins[0])
			{
				const FPCGDataCollectionDesc* Desc = InBinding->GetCachedKernelPinDataDesc(this, OutputPin->Label, /*bIsInput=*/false);
				ThreadCount = Desc ? OutputPin->GetElementCountMultiplier() * Desc->ComputeDataElementCount(EPCGDataType::Any) : 0;
			}
		}
		else if (CustomHLSLSettings->DispatchThreadCount == EPCGDispatchThreadCount::FromProductOfInputPins)
		{
			for (const FName& PinLabel : CustomHLSLSettings->ThreadCountInputPinLabels)
			{
				if (const FPCGPinProperties* InputPin = CustomHLSLSettings->InputPins.FindByPredicate([PinLabel](const FPCGPinProperties& InProps) { return InProps.Label == PinLabel; }))
				{
					ThreadCount = FMath::Max(ThreadCount, 1) * GetElementCountForInputPin(*InputPin, InBinding);
				}
			}
		}
		else if (CustomHLSLSettings->DispatchThreadCount == EPCGDispatchThreadCount::Fixed)
		{
			ThreadCount = CustomHLSLSettings->FixedThreadCount;
		}
	}
	else
	{
		checkNoEntry();
	}

	if (IsThreadCountMultiplierInUse())
	{
		ThreadCount *= CustomHLSLSettings->ThreadCountMultiplier;
	}

	return ThreadCount;
}

void UPCGCustomHLSLKernel::GetDataLabels(FName InPinLabel, TArray<FString>& OutDataLabels) const
{
	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);

	// Matches against {PinName}_AnyFunction('{DataLabel}'...
	const FString Pattern = FString::Format(TEXT("{0}_.*?[\\s]*?\\([\\s]*?'([a-zA-Z0-9_].*?)'"), { *InPinLabel.ToString() });
	const FString Source = CustomHLSLSettings->ShaderFunctions + TEXT("\n") + CustomHLSLSettings->ShaderSource;

	// First capture: Data label (supports a - z, A - Z, 0 - 9, and underscores).
	constexpr int LabelCaptureGroup = 1;

	FRegexMatcher ModuleMatcher(FRegexPattern(Pattern), Source);
	while (ModuleMatcher.FindNext())
	{
		OutDataLabels.AddUnique(ModuleMatcher.GetCaptureGroup(LabelCaptureGroup));
	}
}

void UPCGCustomHLSLKernel::GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const
{
	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);
	OutKeys.Append(CustomHLSLSettings->KernelAttributeKeys);
}

uint32 UPCGCustomHLSLKernel::GetThreadCountMultiplier() const
{
	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);
	return CustomHLSLSettings->ThreadCountMultiplier;
}

uint32 UPCGCustomHLSLKernel::GetElementCountMultiplier(FName InOutputPinLabel) const
{
	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);

	if (const FPCGPinPropertiesGPU* PinProps = CustomHLSLSettings->OutputPins.FindByPredicate([InOutputPinLabel](const FPCGPinPropertiesGPU& InProps) { return InProps.Label == InOutputPinLabel; }))
	{
		return PinProps->GetElementCountMultiplier();
	}
	else
	{
		ensure(false);
		return 1u;
	}
}

void UPCGCustomHLSLKernel::GetInputPins(TArray<FPCGPinProperties>& OutPins) const
{
	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);
	OutPins = CustomHLSLSettings->InputPins;
}

void UPCGCustomHLSLKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);
	OutPins = CustomHLSLSettings->OutputPins;
}

#if WITH_EDITOR
void UPCGCustomHLSLKernel::InitEntryPoint()
{
	check(Settings);

	// Record the node title - used to name the kernel and shows up in profiling.
	const UPCGNode* Node = Cast<UPCGNode>(Settings->GetOuter());
	if (Node && Node->HasAuthoredTitle())
	{
		EntryPoint = Node->GetAuthoredTitleName().ToString();
	}
	else
	{
		EntryPoint = Settings->GetDefaultNodeTitle().ToString();
	}

	// We append the PCG kernel name here because of a weird issue on Mac where if the last word of the name of a
	// shader parameter matches the kernel name, the value for the parameter is always zero for unknown reasons
	// (e.g. parameter named "XXXWeight" & kernel also named "Weight"). Adding this bit of "random" string after
	// the user provided kernel name should greatly reduce the chance of things like that happening. We don't include
	// the full fname with number as this will change across executions and cause DDC misses.
	EntryPoint += TEXT("_") + GetFName().GetPlainNameString();

	const TCHAR InvalidCharacters[] = {
		TCHAR('\"'), TCHAR('\\'), TCHAR('\''), TCHAR('\"'), TCHAR(' '), TCHAR(','), TCHAR('.'), TCHAR('|'), TCHAR('&'), TCHAR('!'),
		TCHAR('~'), TCHAR('\n'), TCHAR('\r'), TCHAR('\t'), TCHAR('@'), TCHAR('#'), TCHAR('/'), TCHAR('('), TCHAR(')'), TCHAR('{'),
		TCHAR('}'), TCHAR('['), TCHAR(']'), TCHAR('='), TCHAR(';'), TCHAR(':'), TCHAR('^'), TCHAR('%'), TCHAR('$'), TCHAR('`') };

	for (TCHAR Char : InvalidCharacters)
	{
		EntryPoint.ReplaceCharInline(Char, TCHAR('_'));
	}
}

bool UPCGCustomHLSLKernel::PerformStaticValidation()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGCustomHLSLKernel::PerformStaticValidation);

	if (!Super::PerformStaticValidation())
	{
		return false;
	}

	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);

	if (CustomHLSLSettings->OutputPins.IsEmpty())
	{
#if PCG_KERNEL_LOGGING_ENABLED
		StaticLogEntries.Emplace(LOCTEXT("NoOutputs", "Custom HLSL nodes must have at least one output."), EPCGKernelLogVerbosity::Error);
#endif
		return false;
	}

	auto CheckPinLabel = [Settings=CustomHLSLSettings, &StaticLogEntries=StaticLogEntries](FName PinLabel)
	{
		if (PinLabel == NAME_None)
		{
#if PCG_KERNEL_LOGGING_ENABLED
			StaticLogEntries.Emplace(LOCTEXT("InvalidPinLabelNone", "Pin label 'None' is not a valid pin label."), EPCGKernelLogVerbosity::Error);
#endif
			return false;
		}

		bool bFoundPinLabel = false;

		auto IsAlreadyFound = [Settings, &StaticLogEntries, PinLabel, &bFoundPinLabel](const FPCGPinProperties PinProps)
		{
			if (PinProps.Label == PinLabel)
			{
				if (bFoundPinLabel)
				{
#if PCG_KERNEL_LOGGING_ENABLED
					StaticLogEntries.Emplace(FText::Format(LOCTEXT("DuplicatedPinLabels", "Duplicate pin label '{0}', all labels must be unique."), FText::FromName(PinLabel)), EPCGKernelLogVerbosity::Error);
#endif
					return true;
				}

				bFoundPinLabel = true;
			}

			return false;
		};

		for (const FPCGPinProperties& PinProps : Settings->InputPins)
		{
			if (IsAlreadyFound(PinProps))
			{
				return false;
			}
		}

		for (const FPCGPinProperties& PinProps : Settings->OutputPins)
		{
			if (IsAlreadyFound(PinProps))
			{
				return false;
			}
		}

		return true;
	};

	// Validate input pins
	bool bIsFirstInputPin = true;
	for (const FPCGPinProperties& Properties : CustomHLSLSettings->InputPins)
	{
		if (!CheckPinLabel(Properties.Label))
		{
			return false;
		}

		if (bIsFirstInputPin && CustomHLSLSettings->KernelType == EPCGKernelType::PointProcessor)
		{
			if (Properties.AllowedTypes != EPCGDataType::Point)
			{
#if PCG_KERNEL_LOGGING_ENABLED
				StaticLogEntries.Emplace(FText::Format(
					LOCTEXT("InvalidNonPointPrimaryInput", "'Point Processor' nodes require primary input pin to be of type 'Point', but found '{0}'."),
					FText::FromString(PCGCustomHLSLKernel::GetDataTypeString(Properties.AllowedTypes))),
					EPCGKernelLogVerbosity::Error);
#endif
				return false;
			}
		}

		if (!PCGComputeHelpers::IsTypeAllowedAsInput(Properties.AllowedTypes))
		{
#if PCG_KERNEL_LOGGING_ENABLED
			StaticLogEntries.Emplace(FText::Format(
				LOCTEXT("InvalidInputType", "Unsupported input type '{0}', found on pin '{1}'."),
				FText::FromString(PCGCustomHLSLKernel::GetDataTypeString(Properties.AllowedTypes)),
				FText::FromName(Properties.Label)),
				EPCGKernelLogVerbosity::Error);
#endif
			return false;
		}

		bIsFirstInputPin = false;
	}

	// Validate output pins
	bool bIsFirstOutputPin = true;
	for (const FPCGPinPropertiesGPU& Properties : CustomHLSLSettings->OutputPins)
	{
		if (!CheckPinLabel(Properties.Label))
		{
			return false;
		}

		const bool bPinIsDefinedByKernel = bIsFirstOutputPin && (CustomHLSLSettings->KernelType == EPCGKernelType::PointGenerator || CustomHLSLSettings->KernelType == EPCGKernelType::PointProcessor);

		if (bPinIsDefinedByKernel)
		{
			if (Properties.AllowedTypes != EPCGDataType::Point)
			{
#if PCG_KERNEL_LOGGING_ENABLED
				StaticLogEntries.Emplace(FText::Format(
					LOCTEXT("InvalidNonPointPrimaryOutput", "'Point Processor' and 'Point Generator' nodes require primary output pin to be of type 'Point', but found '{0}'."),
					FText::FromString(PCGCustomHLSLKernel::GetDataTypeString(Properties.AllowedTypes))),
					EPCGKernelLogVerbosity::Error);
#endif
				return false;
			}
		}

		if (!PCGComputeHelpers::IsTypeAllowedAsOutput(Properties.AllowedTypes))
		{
#if PCG_KERNEL_LOGGING_ENABLED
			StaticLogEntries.Emplace(FText::Format(
				LOCTEXT("InvalidOutputType", "Unsupported output type '{0}', found on pin '{1}'."),
				FText::FromString(PCGCustomHLSLKernel::GetDataTypeString(Properties.AllowedTypes)),
				FText::FromName(Properties.Label)),
				EPCGKernelLogVerbosity::Error);
#endif
			return false;
		}

		if (!bPinIsDefinedByKernel)
		{
			const FPCGPinPropertiesGPUStruct& Props = Properties.PropertiesGPU;

			if (Props.InitializationMode == EPCGPinInitMode::FromInputPins)
			{
				if (Props.PinsToInititalizeFrom.IsEmpty())
				{
#if PCG_KERNEL_LOGGING_ENABLED
					StaticLogEntries.Emplace(FText::Format(
						LOCTEXT("InitFromEmptyPins", "Output pin '{0}' tried to initialize from input pins, but no pins were specified."),
						FText::FromName(Properties.Label)),
						EPCGKernelLogVerbosity::Error);
#endif
					return false;
				}

				for (const FName InitPinName : Props.PinsToInititalizeFrom)
				{
					const FPCGPinProperties* InitPinProps = CustomHLSLSettings->InputPins.FindByPredicate([InitPinName](const FPCGPinProperties& InPinProps)
					{
						return InPinProps.Label == InitPinName;
					});

					if (InitPinProps)
					{
						if (!PCGComputeHelpers::IsTypeAllowedInDataCollection(InitPinProps->AllowedTypes))
						{
#if PCG_KERNEL_LOGGING_ENABLED
							StaticLogEntries.Emplace(FText::Format(
								LOCTEXT("InitFromInvalidPinType", "Output pin '{0}' tried to initialize from input pin '{1}', but pin '{1}' has an invalid type."),
								FText::FromName(Properties.Label),
								FText::FromName(InitPinName)),
								EPCGKernelLogVerbosity::Error);
#endif
							return false;
						}
					}
					else
					{
#if PCG_KERNEL_LOGGING_ENABLED
						StaticLogEntries.Emplace(FText::Format(
							LOCTEXT("InitFromNonExistentPin", "Output pin '{0}' tried to initialize from non-existent input pin '{1}'."),
							FText::FromName(Properties.Label),
							FText::FromName(InitPinName)),
							EPCGKernelLogVerbosity::Error);
#endif
						return false;
					}
				}

				// TODO: Could do validation on data multiplicity for Pairwise, checking that data counts are 1 or N, but maybe that should be a runtime error instead.
			}

			const bool bUsingFixedDataCount = Props.InitializationMode == EPCGPinInitMode::Custom || Props.DataCountMode == EPCGDataCountMode::Fixed;

			if (bUsingFixedDataCount)
			{
				if (Props.DataCount < 1)
				{
#if PCG_KERNEL_LOGGING_ENABLED
					StaticLogEntries.Emplace(FText::Format(
						LOCTEXT("InvalidDataCount", "Invalid fixed data count {0} on output pin '{1}'. Must be greater than 0."),
						FText::AsNumber(Props.DataCount),
						FText::FromName(Properties.Label)),
						EPCGKernelLogVerbosity::Error);
#endif
					return false;
				}
			}

			const bool bUsingFixedElemCount = Props.InitializationMode == EPCGPinInitMode::Custom || Props.ElementCountMode == EPCGElementCountMode::Fixed;

			if (bUsingFixedElemCount)
			{
				if (Props.ElementCount < 1)
				{
#if PCG_KERNEL_LOGGING_ENABLED
					StaticLogEntries.Emplace(FText::Format(
						LOCTEXT("InvalidElementCount", "Invalid fixed element count {0} on output pin '{1}'. Must be greater than 0."),
						FText::AsNumber(Props.ElementCount),
						FText::FromName(Properties.Label)),
						EPCGKernelLogVerbosity::Error);
#endif
					return false;
				}
			}

			if (Props.ElementCountMultiplier < 1)
			{
#if PCG_KERNEL_LOGGING_ENABLED
				StaticLogEntries.Emplace(FText::Format(
					LOCTEXT("InvalidElementCountMultiplier", "Invalid element count multiplier {0} on output pin '{1}'. Must be greater than 0."),
					FText::AsNumber(Props.ElementCountMultiplier),
					FText::FromName(Properties.Label)),
					EPCGKernelLogVerbosity::Error);
#endif
				return false;
			}
		}

		bIsFirstOutputPin = false;
	}

	if (CustomHLSLSettings->KernelType == EPCGKernelType::Custom && CustomHLSLSettings->DispatchThreadCount == EPCGDispatchThreadCount::FromProductOfInputPins)
	{
		if (CustomHLSLSettings->ThreadCountInputPinLabels.IsEmpty())
		{
#if PCG_KERNEL_LOGGING_ENABLED
			StaticLogEntries.Emplace(LOCTEXT("MissingThreadCountPins", "Dispatch thread count is based on input pins but no labels have been set in Input Pins array."), EPCGKernelLogVerbosity::Error);
#endif
			return false;
		}

		for (const FName& Label : CustomHLSLSettings->ThreadCountInputPinLabels)
		{
			if (!CustomHLSLSettings->InputPins.FindByPredicate([Label](const FPCGPinProperties& InProps) { return InProps.Label == Label; }))
			{
#if PCG_KERNEL_LOGGING_ENABLED
				StaticLogEntries.Emplace(FText::Format(LOCTEXT("MissingThreadCountPin", "Invalid pin specified in Input Pins array: '{0}'."), FText::FromName(Label)), EPCGKernelLogVerbosity::Error);
#endif
				return false;
			}
		}
	}

	if (IsThreadCountMultiplierInUse())
	{
		if (CustomHLSLSettings->ThreadCountMultiplier < 1)
		{
#if PCG_KERNEL_LOGGING_ENABLED
			StaticLogEntries.Emplace(FText::Format(LOCTEXT("InvalidThreadCountMultiplier", "Thread Count Multiplier has invalid value ({0}). Must be greater than 0."), CustomHLSLSettings->ThreadCountMultiplier), EPCGKernelLogVerbosity::Error);
#endif
			return false;
		}
	}

	for (const FPCGKernelAttributeKey& AttributeKey : CustomHLSLSettings->KernelAttributeKeys)
	{
		if (AttributeKey.Type == EPCGKernelAttributeType::Invalid)
		{
			const UEnum* AttributeTypeEnum = StaticEnum<EPCGKernelAttributeType>();
			check(AttributeTypeEnum);

#if PCG_KERNEL_LOGGING_ENABLED
			StaticLogEntries.Emplace(FText::Format(
				LOCTEXT("InvalidAttributeTypeNone", "Attribute '{0}' has invalid GPU attribute type '{1}', check the 'Attributes to Create' array on your pins."),
				FText::FromName(AttributeKey.Name),
				FText::FromString(AttributeTypeEnum->GetNameStringByValue(static_cast<int64>(AttributeKey.Type)))),
				EPCGKernelLogVerbosity::Error);
#endif
			return false;
		}
	}

	if (!ValidateShaderSource(StaticLogEntries))
	{
		return false;
	}

	if (!CustomHLSLSettings->bMuteUnwrittenPinDataErrors && !AreAllOutputPinsWritten(StaticLogEntries))
	{
		return false;
	}

	return true;
}

bool UPCGCustomHLSLKernel::ValidateShaderSource(TArray<FPCGKernelLogEntry>& OutLogEntries) const
{
	auto ParseCopyElementFunctions = [Settings=Settings, &OutLogEntries](const TArray<FPCGParsedCopyElementFunction>& ParsedFunctions)
	{
		const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);

		for (const FPCGParsedCopyElementFunction& ParsedFunction : ParsedFunctions)
		{
			const FPCGPinProperties* SourcePinProps = CustomHLSLSettings->InputPins.FindByPredicate([Label=FName(*ParsedFunction.SourcePin)](const FPCGPinProperties& InProps) { return InProps.Label == Label; });
			const FPCGPinPropertiesGPU* TargetPinProps = CustomHLSLSettings->OutputPins.FindByPredicate([Label=FName(*ParsedFunction.TargetPin)](const FPCGPinPropertiesGPU& InProps) { return InProps.Label == Label; });

			if (!SourcePinProps)
			{
#if PCG_KERNEL_LOGGING_ENABLED
				OutLogEntries.Emplace(FText::Format(LOCTEXT("InvalidCopySourcePin", "Invalid input pin '{0}' used in copy element expression."), FText::FromString(ParsedFunction.SourcePin)), EPCGKernelLogVerbosity::Error);
#endif
				return false;
			}

			if (!TargetPinProps)
			{
#if PCG_KERNEL_LOGGING_ENABLED
				OutLogEntries.Emplace(FText::Format(LOCTEXT("InvalidCopyTargetPin", "Invalid output pin '{0}' used in copy element expression."), FText::FromString(ParsedFunction.TargetPin)), EPCGKernelLogVerbosity::Error);
#endif
				return false;
			}

			if (SourcePinProps && TargetPinProps && SourcePinProps->AllowedTypes != TargetPinProps->AllowedTypes)
			{
#if PCG_KERNEL_LOGGING_ENABLED
				OutLogEntries.Emplace(LOCTEXT("InvalidCopyPinTypes", "CopyFromElement only allowed across pins of matching type."), EPCGKernelLogVerbosity::Error);
#endif
				return false;
			}
		}

		return true;
	};

	if (!ParseCopyElementFunctions(SourceParsedCopyElementFunctions))
	{
		return false;
	}

	if (!ParseCopyElementFunctions(FunctionsParsedCopyElementFunctions))
	{
		return false;
	}

	// @todo_pcg: Validation of parsed attribute functions could be done here?

	return true;
}

void UPCGCustomHLSLKernel::ProcessShaderSource(const UPCGComputeGraph* InComputeGraph, FString& OutShaderSource, FString& OutShaderFunctions) const
{
	// We inject attribute IDs directly into the source. This is most efficient and saves us passing them into the kernel. However
	// the trade off is that a shader with a shared source will generate multiple variants if used in different compute graphs with
	// different attribute IDs.
	auto ReplaceAttributeNamesWithIds = [InComputeGraph](FString& InOutSource, const TArray<FPCGParsedAttributeFunction>& ParsedAttributeFunctions)
	{
		TArray<TTuple<int32, int32, int32>> Replacements;

		const UEnum* AttributeTypeEnum = StaticEnum<EPCGKernelAttributeType>();
		check(AttributeTypeEnum);

		for (const FPCGParsedAttributeFunction& ParsedFunction : ParsedAttributeFunctions)
		{
			const int64 AttrType = ParsedFunction.AttributeType;

			if (!ensure(AttrType != INDEX_NONE))
			{
				break;
			}

			const FPCGKernelAttributeKey AttributeKey(FName(*ParsedFunction.AttributeName), static_cast<EPCGKernelAttributeType>(AttrType));
			const FString SourceDefinition = PCGCustomHLSLKernel::GetKernelAttributeKeyAsString(AttributeKey);

			const int32 AttributeIndex = InComputeGraph->GetStaticAttributeTable().GetAttributeId(AttributeKey);
			const int32 ReplaceStartIndex = InOutSource.Find(SourceDefinition, ESearchCase::CaseSensitive, ESearchDir::FromStart, ParsedFunction.MatchBeginning);
			const int32 ReplaceEndIndex = ReplaceStartIndex + SourceDefinition.Len();

			Replacements.Emplace(AttributeIndex, ReplaceStartIndex, ReplaceEndIndex);
		}

		for (int I = Replacements.Num() - 1; I >= 0; --I)
		{
			const int32 AttributeIndex = Replacements[I].Get<0>();
			const int32 ReplaceStartIndex = Replacements[I].Get<1>();
			const int32 ReplaceEndIndex = Replacements[I].Get<2>();

			InOutSource = InOutSource.Left(ReplaceStartIndex) + FString::FromInt(AttributeIndex) + InOutSource.RightChop(ReplaceEndIndex);
		}
	};

	// Implementation note: Attribute name replacement relies on precomputed indices into the source strings, therefore the attribute name replacement must take place
	// before any other modifications. Otherwise, the indices will be incorrect and the source will become gibberish.
	ReplaceAttributeNamesWithIds(OutShaderSource, SourceParsedAttributeFunctions);
	ReplaceAttributeNamesWithIds(OutShaderFunctions, FunctionsParsedAttributeFunctions);

#if PLATFORM_WINDOWS
	// Remove old-school stuff.
	OutShaderSource.ReplaceInline(TEXT("\r"), TEXT(""));
	OutShaderFunctions.ReplaceInline(TEXT("\r"), TEXT(""));
#endif

	auto ReplaceCopyElementFrom = [](FString& OutSource, const TArray<FPCGParsedCopyElementFunction>& ParsedFunctions)
	{
		// Replace function calls like Out_CopyElementFrom_In(...) with macro PCG_COPY_ALL_ATTRIBUTES_TO_OUTPUT(Out, In, ...).
		for (const FPCGParsedCopyElementFunction& ParsedFunction : ParsedFunctions)
		{
			OutSource.ReplaceInline(
				*FString::Format(TEXT("{1}_CopyElementFrom_{0}("), { ParsedFunction.SourcePin, ParsedFunction.TargetPin }),
				*FString::Format(TEXT("PCG_COPY_ALL_ATTRIBUTES_TO_OUTPUT({1}, {0}, "), { ParsedFunction.SourcePin, ParsedFunction.TargetPin })
			);
		}
	};

	ReplaceCopyElementFrom(OutShaderSource, SourceParsedCopyElementFunctions);
	ReplaceCopyElementFrom(OutShaderSource, FunctionsParsedCopyElementFunctions);

	// We inject data IDs directly into the source. They will get remapped to data indices using a label resolver data interface.
	if (const FPCGPinDataLabels* PinToDataLabels = InComputeGraph->GetStaticDataLabelsTable().Find(KernelIndex))
	{
		for (const TPair<FName, FPCGDataLabels>& Pair : PinToDataLabels->PinToDataLabels)
		{
			const FName PinLabel = Pair.Key;
			const TArray<FString>& DataLabels = Pair.Value.Labels;

			for (int DataId = 0; DataId < DataLabels.Num(); ++DataId)
			{
				const FString& DataLabel = DataLabels[DataId];
				const FString ReplacementStr = FString::Format(TEXT("{0}_GetDataIndexFromIdInternal(/*DataId=*/{1})"),
				{
					PCGComputeHelpers::GetDataLabelResolverName(PinLabel),
					FString::FromInt(DataId)
				});

				// Matches against {PinName}_AnyFunction('{DataLabel}'...
				// First capture group is the data label, so that we can find & replace it by index.
				const FString Pattern = FString::Format(TEXT("{0}_.*?[\\s]*?\\([\\s]*?('{1}')"), { *PinLabel.ToString(), DataLabel });

				auto ReplaceDataLabels = [&Pattern, &ReplacementStr](FString& InOutSource)
				{
					FRegexMatcher ModuleMatcher(FRegexPattern(Pattern), InOutSource);
					while (ModuleMatcher.FindNext())
					{
						const int32 DataLabelCharIndexStart = ModuleMatcher.GetCaptureGroupBeginning(1);
						const int32 DataLabelCharIndexEnd = ModuleMatcher.GetCaptureGroupEnding(1);

						InOutSource = InOutSource.Left(DataLabelCharIndexStart) + ReplacementStr + InOutSource.RightChop(DataLabelCharIndexEnd);
					}
				};

				ReplaceDataLabels(OutShaderSource);
				ReplaceDataLabels(OutShaderFunctions);
			}
		}
	}
}

bool UPCGCustomHLSLKernel::AreAllOutputPinsWritten(TArray<FPCGKernelLogEntry>& OutLogEntries) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGCustomHLSLKernel::AreAllOutputPinsWritten);

	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);
	const FString AllSource = CustomHLSLSettings->ShaderFunctions + CustomHLSLSettings->ShaderSource;

	// Non-custom kernels initialize the first output pin data automatically.
	if (CustomHLSLSettings->KernelType != EPCGKernelType::Custom && !CustomHLSLSettings->OutputPins.IsEmpty())
	{
		const FName AutomaticallyInitializedPin = CustomHLSLSettings->OutputPins[0].Label;

		for (const FPCGPinPropertiesGPU& Pin : CustomHLSLSettings->OutputPins)
		{
			if (Pin.Label == AutomaticallyInitializedPin || Pin.Label == NAME_None)
			{
				continue;
			}

			const TStaticArray<FString, 3> WriteStrings = {
				Pin.Label.ToString() + TEXT("_Set"),
				Pin.Label.ToString() + TEXT("_CopyElementFrom_"),
				Pin.Label.ToString() + TEXT("_Initialize"),
			};

			bool bFoundDataWrite = false;

			for (const FString& WriteString : WriteStrings)
			{
				if (AllSource.Contains(WriteString))
				{
					bFoundDataWrite = true;
					break;
				}
			}

			if (!bFoundDataWrite)
			{
#if PCG_KERNEL_LOGGING_ENABLED
				OutLogEntries.Emplace(FText::Format(
					LOCTEXT("PinMayNotBeWritten", "Data on pin '{0}' may be uninitialized. Add code to write to this data, or mute this error in the node settings."),
					{ FText::FromName(Pin.Label) }),
					EPCGKernelLogVerbosity::Error);
#endif
				return false;
			}
		}
	}

	return true;
}
#endif // WITH_EDITOR

bool UPCGCustomHLSLKernel::IsThreadCountMultiplierInUse() const
{
	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);
	return CustomHLSLSettings->KernelType == EPCGKernelType::Custom && CustomHLSLSettings->DispatchThreadCount != EPCGDispatchThreadCount::Fixed;
}

bool UPCGCustomHLSLKernel::AreAttributesValid(FPCGContext* InContext, FText* OutErrorText) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGCustomHLSLKernel::AreAttributesValid);

	// The context can either be a compute graph element context (if the compute graph was successfully created), otherwise
	// it will be the original CPU node context. We need the former to run the following validation.
	if (!InContext || !InContext->IsComputeContext())
	{
		return true;
	}

	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);
	const FPCGComputeGraphContext* Context = static_cast<FPCGComputeGraphContext*>(InContext);
	const UPCGDataBinding* DataBinding = Context->DataBinding.Get();

	if (DataBinding)
	{
		TMap<FName, const FPCGDataCollectionDesc*> InputPinDescs;
		TMap<FName, const FPCGDataCollectionDesc*> OutputPinDescs;

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(UPCGCustomHLSLKernel::AreAttributesValid::GetCachedPinDataDescs);

			for (const FPCGPinProperties& Pin : CustomHLSLSettings->InputPins)
			{
				const FPCGDataCollectionDesc* DataDesc = DataBinding->GetCachedKernelPinDataDesc(this, Pin.Label, /*bIsInputPin=*/true);

				if (ensure(DataDesc))
				{
					InputPinDescs.Add(Pin.Label, DataDesc);
				}
			}

			for (const FPCGPinProperties& Pin : CustomHLSLSettings->OutputPins)
			{
				const FPCGDataCollectionDesc* DataDesc = DataBinding->GetCachedKernelPinDataDesc(this, Pin.Label, /*bIsInputPin=*/false);

				if (ensure(DataDesc))
				{
					OutputPinDescs.Add(Pin.Label, DataDesc);
				}
			}
		}

		auto ValidateParsedAttributeFunctions = [&InputPinDescs, &OutputPinDescs, OutErrorText](const TArray<FPCGParsedAttributeFunction>& ParsedAttributeFunctions)
		{
			for (const auto& ParsedFunction : ParsedAttributeFunctions)
			{
				const UEnum* AttributeTypeEnum = StaticEnum<EPCGKernelAttributeType>();
				check(AttributeTypeEnum);

				const FString& PinLabelStr = ParsedFunction.PinLabel;
				const FString& FunctionName = ParsedFunction.FunctionName;
				const FString& AttributeName = ParsedFunction.AttributeName;
				const FString TypeStr = AttributeTypeEnum->GetNameStringByValue(ParsedFunction.AttributeType);

				const FName PinLabel = FName(*PinLabelStr);
				const FPCGDataCollectionDesc* PinDesc = nullptr;

				auto ConstructFunctionText = [&ParsedFunction, &TypeStr]()
				{
					return FText::FromString(ParsedFunction.PinLabel + TEXT("_") + ParsedFunction.FunctionName + TypeStr);
				};

				if (FunctionName == PCGCustomHLSLKernel::AttributeFunctionSet)
				{
					if (const FPCGDataCollectionDesc** PinDescPtr = OutputPinDescs.Find(PinLabel))
					{
						PinDesc = *PinDescPtr;
					}

					if (!PinDesc && InputPinDescs.Find(PinLabel))
					{
#if PCG_KERNEL_LOGGING_ENABLED
						if (OutErrorText)
						{
							*OutErrorText = FText::Format(
								LOCTEXT("InvalidSetAttributeUsage", "Tried to call attribute function '{0}' on read-only input pin '{1}'."),
								ConstructFunctionText(),
								FText::FromName(PinLabel));
						}
#endif

						return false;
					}
				}
				else if (ensure(FunctionName == PCGCustomHLSLKernel::AttributeFunctionGet))
				{
					if (const FPCGDataCollectionDesc** PinDescPtr = InputPinDescs.Find(PinLabel))
					{
						PinDesc = *PinDescPtr;
					}
				}

				if (!PinDesc)
				{
#if PCG_KERNEL_LOGGING_ENABLED
					if (OutErrorText)
					{
						*OutErrorText = FText::Format(
							LOCTEXT("InvalidAttributePinName", "Tried to call attribute function '{0}' on non-existent pin '{1}'."),
							ConstructFunctionText(),
							FText::FromName(PinLabel));
					}
#endif

					return false;
				}


				const int64 AttrType = AttributeTypeEnum->GetValueByName(FName(*TypeStr));

				if (AttrType == INDEX_NONE)
				{
#if PCG_KERNEL_LOGGING_ENABLED
					if (OutErrorText)
					{
						*OutErrorText = FText::Format(
							LOCTEXT("InvalidAttributePinType", "Tried to call attribute function '{0}' on non-existent type '{1}'."),
							ConstructFunctionText(),
							FText::FromString(TypeStr));
					}
#endif

					return false;
				}

				const FPCGKernelAttributeDesc* AttrDesc = nullptr;
				const FName AttrName = FName(*AttributeName);
				bool bFoundMatchingAttributeName = false;

				// Verify that the attribute exists on at least one data in pin data collection.
				for (const FPCGDataDesc& DataDesc : PinDesc->DataDescs)
				{
					AttrDesc = DataDesc.AttributeDescs.FindByPredicate([AttrName, AttrType, &bFoundMatchingAttributeName](const FPCGKernelAttributeDesc& Desc)
					{
						const bool bAttributeNameMatches = Desc.Name == AttrName;
						bFoundMatchingAttributeName |= bAttributeNameMatches;

						return bAttributeNameMatches && Desc.Type == static_cast<EPCGKernelAttributeType>(AttrType);
					});

					if (AttrDesc)
					{
						break;
					}
				}

				if (!AttrDesc)
				{
#if PCG_KERNEL_LOGGING_ENABLED
					if (OutErrorText)
					{
						if (bFoundMatchingAttributeName)
						{
							*OutErrorText = FText::Format(
								LOCTEXT("InvalidAttributeType", "Tried to call attribute function '{0}' on attribute '{1}' which is not of type '{2}'."),
								ConstructFunctionText(),
								FText::FromName(AttrName),
								FText::FromString(TypeStr));
						}
						else
						{
							*OutErrorText = FText::Format(
								LOCTEXT("InvalidAttributeDNE", "Tried to call attribute function '{0}' on attribute '{1}' which does not exist."),
								ConstructFunctionText(),
								FText::FromName(AttrName),
								FText::FromString(TypeStr));
						}
					}
#endif
					return false;
				}
			}

			return true;
		};

		if (!ValidateParsedAttributeFunctions(SourceParsedAttributeFunctions))
		{
			return false;
		}

		if (!ValidateParsedAttributeFunctions(FunctionsParsedAttributeFunctions))
		{
			return false;
		}
	}

	return true;
}

const FPCGPinProperties* UPCGCustomHLSLKernel::GetFirstPointInputPin() const
{
	// Point processing input pin is first pin of type Point.
	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);
	return CustomHLSLSettings->InputPins.FindByPredicate([](const FPCGPinProperties& InProps) { return InProps.AllowedTypes == EPCGDataType::Point; });
}

const FPCGPinPropertiesGPU* UPCGCustomHLSLKernel::GetFirstPointOutputPin() const
{
	// Point processing output pin is first pin of type Point.
	const UPCGCustomHLSLSettings* CustomHLSLSettings = CastChecked<UPCGCustomHLSLSettings>(Settings);
	return CustomHLSLSettings->OutputPins.FindByPredicate([](const FPCGPinPropertiesGPU& InProps) { return InProps.AllowedTypes == EPCGDataType::Point; });
}

int UPCGCustomHLSLKernel::GetElementCountForInputPin(const FPCGPinProperties& InInputPinProps, const UPCGDataBinding* InBinding) const
{
	check(InBinding);
	check(InBinding->Graph);

	const FPCGDataCollectionDesc* InputDesc = InBinding->GetCachedKernelPinDataDesc(this, InInputPinProps.Label, /*bIsInputPin=*/true);

	return ensure(InputDesc) ? InputDesc->ComputeDataElementCount(InInputPinProps.AllowedTypes) : 0;
}

#undef LOCTEXT_NAMESPACE
