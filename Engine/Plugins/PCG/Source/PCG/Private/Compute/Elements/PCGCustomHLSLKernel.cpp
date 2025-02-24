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
void UPCGCustomHLSLKernel::Initialize(const UPCGCustomHLSLSettings* InSettings, bool bLogDescriptions)
{
	Super::Initialize(bLogDescriptions);

	check(InSettings);
	Settings = InSettings;

	InitEntryPoint();
}
#endif // WITH_EDITOR

const UPCGSettings* UPCGCustomHLSLKernel::GetSettings() const
{
	return Settings;
}

bool UPCGCustomHLSLKernel::IsKernelValid(FPCGContext* InContext, bool bQuiet) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGCustomHLSLKernel::IsKernelValid);

	if (!Super::IsKernelValid(InContext, bQuiet) || !ensure(Settings))
	{
		return false;
	}

	if (!ValidatePCGNode(InContext, bQuiet, Cast<UPCGSettings>(Settings)))
	{
		return false;
	}

	if (Settings->OutputPins.IsEmpty())
	{
		PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, LOCTEXT("NoOutputs", "Custom HLSL nodes must have at least one output."));
		return false;
	}

	auto CheckPinLabel = [Settings=Settings, InContext, bQuiet](FName PinLabel)
	{
		if (PinLabel == NAME_None)
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, LOCTEXT("InvalidPinLabelNone", "Pin label 'None' is not a valid pin label."));
			return false;
		}

		bool bFoundPinLabel = false;

		auto IsAlreadyFound = [Settings, InContext, bQuiet, PinLabel, &bFoundPinLabel](const FPCGPinProperties PinProps)
		{
			if (PinProps.Label == PinLabel)
			{
				if (bFoundPinLabel)
				{
					PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(LOCTEXT("DuplicatedPinLabels", "Duplicate pin label '{0}', all labels must be unique."), FText::FromName(PinLabel)));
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
	for (const FPCGPinProperties& Properties : Settings->InputPins)
	{
		if (!CheckPinLabel(Properties.Label))
		{
			return false;
		}

		if (bIsFirstInputPin && Settings->KernelType == EPCGKernelType::PointProcessor)
		{
			if (Properties.AllowedTypes != EPCGDataType::Point)
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(
					LOCTEXT("InvalidNonPointPrimaryInput", "'Point Processor' nodes require primary input pin to be of type 'Point', but found '{0}'."),
					FText::FromString(PCGCustomHLSLKernel::GetDataTypeString(Properties.AllowedTypes))));

				return false;
			}
		}

		if (!PCGComputeHelpers::IsTypeAllowedAsInput(Properties.AllowedTypes))
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(
				LOCTEXT("InvalidInputType", "Unsupported input type '{0}', found on pin '{1}'."),
				FText::FromString(PCGCustomHLSLKernel::GetDataTypeString(Properties.AllowedTypes)),
				FText::FromName(Properties.Label)));

			return false;
		}

		bIsFirstInputPin = false;
	}

	// Validate output pins
	bool bIsFirstOutputPin = true;
	for (const FPCGPinPropertiesGPU& Properties : Settings->OutputPins)
	{
		if (!CheckPinLabel(Properties.Label))
		{
			return false;
		}

		const bool bPinIsDefinedByKernel = bIsFirstOutputPin && (Settings->KernelType == EPCGKernelType::PointGenerator || Settings->KernelType == EPCGKernelType::PointProcessor);

		if (bPinIsDefinedByKernel)
		{
			if (Properties.AllowedTypes != EPCGDataType::Point)
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(
					LOCTEXT("InvalidNonPointPrimaryOutput", "'Point Processor' and 'Point Generator' nodes require primary output pin to be of type 'Point', but found '{0}'."),
					FText::FromString(PCGCustomHLSLKernel::GetDataTypeString(Properties.AllowedTypes))));

				return false;
			}
		}

		if (!PCGComputeHelpers::IsTypeAllowedAsOutput(Properties.AllowedTypes))
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(
				LOCTEXT("InvalidOutputType", "Unsupported output type '{0}', found on pin '{1}'."),
				FText::FromString(PCGCustomHLSLKernel::GetDataTypeString(Properties.AllowedTypes)),
				FText::FromName(Properties.Label)));

			return false;
		}

		if (!bPinIsDefinedByKernel)
		{
			const FPCGPinPropertiesGPUStruct& Props = Properties.PropertiesGPU;

			if (Props.InitializationMode == EPCGPinInitMode::FromInputPins)
			{
				if (Props.PinsToInititalizeFrom.IsEmpty())
				{
					PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(
						LOCTEXT("InitFromEmptyPins", "Output pin '{0}' tried to initialize from input pins, but no pins were specified."),
						FText::FromName(Properties.Label)));

					return false;
				}

				for (const FName InitPinName : Props.PinsToInititalizeFrom)
				{
					const FPCGPinProperties* InitPinProps = Settings->InputPins.FindByPredicate([InitPinName](const FPCGPinProperties& InPinProps)
					{
						return InPinProps.Label == InitPinName;
					});

					if (!InitPinProps)
					{
						PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(
							LOCTEXT("InitFromNonExistentPin", "Output pin '{0}' tried to initialize from non-existent input pin '{1}'."),
							FText::FromName(Properties.Label),
							FText::FromName(InitPinName)));

						return false;
					}

					if (!PCGComputeHelpers::IsTypeAllowedInDataCollection(InitPinProps->AllowedTypes))
					{
						PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(
							LOCTEXT("InitFromInvalidPinType", "Output pin '{0}' tried to initialize from input pin '{1}', but pin '{1}' has an invalid type."),
							FText::FromName(Properties.Label),
							FText::FromName(InitPinName)));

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
					PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(
						LOCTEXT("InvalidDataCount", "Invalid fixed data count {0} on output pin '{1}'. Must be greater than 0."),
						FText::AsNumber(Props.DataCount),
						FText::FromName(Properties.Label)));

					return false;
				}

			}

			const bool bUsingFixedElemCount = Props.InitializationMode == EPCGPinInitMode::Custom || Props.ElementCountMode == EPCGElementCountMode::Fixed;

			if (bUsingFixedElemCount)
			{
				if (Props.ElementCount < 1)
				{
					PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(
						LOCTEXT("InvalidElementCount", "Invalid fixed element count {0} on output pin '{1}'. Must be greater than 0."),
						FText::AsNumber(Props.ElementCount),
						FText::FromName(Properties.Label)));

					return false;
				}
			}

			if (Props.ElementCountMultiplier < 1)
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(
					LOCTEXT("InvalidElementCountMultiplier", "Invalid element count multiplier {0} on output pin '{1}'. Must be greater than 0."),
					FText::AsNumber(Props.ElementCountMultiplier),
					FText::FromName(Properties.Label)));

				return false;
			}
		}

		bIsFirstOutputPin = false;
	}

	if (Settings->KernelType == EPCGKernelType::Custom && Settings->DispatchThreadCount == EPCGDispatchThreadCount::FromProductOfInputPins)
	{
		if (Settings->ThreadCountInputPinLabels.IsEmpty())
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, LOCTEXT("MissingThreadCountPins", "Dispatch thread count is based on input pins but no labels have been set in Input Pins array."));
			return false;
		}

		for (const FName& Label : Settings->ThreadCountInputPinLabels)
		{
			if (!Settings->InputPins.FindByPredicate([Label](const FPCGPinProperties& InProps) { return InProps.Label == Label; }))
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(LOCTEXT("MissingThreadCountPin", "Invalid pin specified in Input Pins array: '{0}'."), FText::FromName(Label)));
				return false;
			}
		}
	}

	if (IsThreadCountMultiplierInUse())
	{
		if (Settings->ThreadCountMultiplier < 1)
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(LOCTEXT("InvalidThreadCountMultiplier", "Thread Count Multiplier has invalid value ({0}). Must be greater than 0."), Settings->ThreadCountMultiplier));
			return false;
		}
	}

	// Validate attributes
	for (const FPCGKernelAttributeKey& AttributeKey : Settings->KernelAttributeKeys)
	{
		if (AttributeKey.Type == EPCGKernelAttributeType::Invalid)
		{
			const UEnum* AttributeTypeEnum = StaticEnum<EPCGKernelAttributeType>();
			check(AttributeTypeEnum);

			PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, FText::Format(
				LOCTEXT("InvalidAttributeTypeNone", "Attribute '{0}' has invalid GPU attribute type '{1}', check the 'Attributes to Create' array on your pins."),
				FText::FromName(AttributeKey.Name),
				FText::FromString(AttributeTypeEnum->GetNameStringByValue(static_cast<int64>(AttributeKey.Type)))));
			return false;
		}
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
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, *ErrorTextPtr);
			}
			return false;
		}

		if (!ProcessShaderSource(/*InOutSource=*/nullptr, ErrorTextPtr))
		{
			if (ErrorTextPtr)
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, *ErrorTextPtr);
			}
			return false;
		}

		if (!Settings->bMuteUnwrittenPinDataErrors && !AreAllOutputPinsWritten(ErrorTextPtr))
		{
			if (ErrorTextPtr)
			{
				PCG_KERNEL_VALIDATION_ERR(InContext, Settings, bQuiet, *ErrorTextPtr);
			}
			return false;
		}
	}

	return true;
}

bool UPCGCustomHLSLKernel::ComputeOutputBindingDataDesc(const UPCGComputeGraph* InGraph, FName InOutputPinLabel, const UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const
{
	check(InGraph);
	check(InBinding);

	FPCGDataCollectionDesc OutputDataDesc;

	const FPCGPinPropertiesGPU* OutputPinProperties = Settings->OutputPins.FindByPredicate([InOutputPinLabel](const FPCGPinPropertiesGPU& InProps) {return InProps.Label == InOutputPinLabel; });
	if (!OutputPinProperties)
	{
		OutDataDesc = {};
		return true;
	}

	const FName FirstOutputPinLabel = Settings->OutputPins[0].Label;

	// The primary output pin follows any rules prescribed by kernel type.
	if (InOutputPinLabel == FirstOutputPinLabel && Settings->KernelType == EPCGKernelType::PointProcessor)
	{
		FPCGDataCollectionDesc InputDesc;

		if (const FPCGPinProperties* FirstInputPinProps = GetFirstPointInputPin())
		{
			if (!InBinding->GetKernelPinDataDesc_GameThread(this, FirstInputPinProps->Label, /*bIsInputPin=*/true, InputDesc))
			{
				ensure(false);
				return false;
			}
		}

		OutputDataDesc = MoveTemp(InputDesc);
	}
	else if (InOutputPinLabel == FirstOutputPinLabel && Settings->KernelType == EPCGKernelType::PointGenerator)
	{
		// Generators always produce a single point data with known point count.
		OutputDataDesc.DataDescs.Emplace(EPCGDataType::Point, Settings->PointCount);
	}
	else if (ensure(OutputPinProperties))
	{
		ComputeDataDescFromPinProperties(*OutputPinProperties, MakeArrayView(Settings->InputPins), InBinding, OutputDataDesc);
	}

	for (const FPCGKernelAttributeKey& AttributeKey : Settings->KernelAttributeKeys)
	{
		// Add attributes that will be created for this pin on the GPU.
		if (const TArray<TTuple<FPCGKernelAttributeKey, bool>>* Keys = Settings->PinToAttributeKeys.Find(InOutputPinLabel))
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
		for(const FPCGPinProperties& PinProps : Settings->InputPins)
		{
			FPCGDataCollectionDesc InputPinDesc;
			ensure(InBinding->GetKernelPinDataDesc_GameThread(this, PinProps.Label, /*bIsInputPin=*/true, InputPinDesc));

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

	const FIntVector GroupSize(PCGComputeConstants::THREAD_GROUP_SIZE, 1, 1);

	FString Source = Settings->ShaderSource;
	FString Functions = TEXT("\n\n// User kernel functions\n") + Settings->ShaderFunctions;

#if PLATFORM_WINDOWS
	// Remove old-school stuff.
	Source.ReplaceInline(TEXT("\r"), TEXT(""));
	Functions.ReplaceInline(TEXT("\r"), TEXT(""));
#endif

	ProcessShaderSource(&Source);
	ProcessShaderSource(&Functions);

	// We inject attribute IDs directly into the source. This is most efficient and saves us passing them into the kernel. However
	// the trade off is that a shader with a shared source will generate multiple variants if used in different compute graphs with
	// different attribute IDs.
	auto ReplaceAttributeNamesWithIds = [InComputeGraph](FString& InOutSource)
	{
		FRegexMatcher AttributeFunctionMatcher(FRegexPattern(PCGHLSLElement::AttributeFunctionPattern), InOutSource);
		TArray<TTuple<int32, int32, int32>> Replacements;

		const UEnum* AttributeTypeEnum = StaticEnum<EPCGKernelAttributeType>();
		check(AttributeTypeEnum);

		while (AttributeFunctionMatcher.FindNext())
		{
			const FString TypeStr = AttributeFunctionMatcher.GetCaptureGroup(PCGHLSLElement::AttributeTypeCaptureGroup);
			const FString NameStr = AttributeFunctionMatcher.GetCaptureGroup(PCGHLSLElement::AttributeNameCaptureGroup);

			const int64 AttrType = AttributeTypeEnum->GetValueByName(FName(*TypeStr));

			if (!ensure(AttrType != INDEX_NONE))
			{
				break;
			}

			const FPCGKernelAttributeKey AttributeKey(FName(*NameStr), static_cast<EPCGKernelAttributeType>(AttrType));
			const FString SourceDefinition = PCGCustomHLSLKernel::GetKernelAttributeKeyAsString(AttributeKey);

			const int32 AttributeIndex = InComputeGraph->GetStaticAttributeTable().GetAttributeId(AttributeKey);
			const int32 ReplaceStartIndex = InOutSource.Find(SourceDefinition, ESearchCase::CaseSensitive, ESearchDir::FromStart, AttributeFunctionMatcher.GetMatchBeginning());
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

	ReplaceAttributeNamesWithIds(Source);
	ReplaceAttributeNamesWithIds(Functions);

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

				ReplaceDataLabels(Source);
				ReplaceDataLabels(Functions);
			}
		}
	}

	FString ShaderPathName = GetPathName();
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

	const FString KernelFunc = FString::Printf(
		TEXT("[numthreads(%d, %d, %d)]\nvoid %s(uint3 GroupId : SV_GroupID, uint GroupIndex : SV_GroupIndex)"),
		GroupSize.X, GroupSize.Y, GroupSize.Z, *GetEntryPoint());

	const FString UnWrappedDispatchThreadId = FString::Printf(
		TEXT("GetUnWrappedDispatchThreadId(GroupId, GroupIndex, %d)"),
		GroupSize.X * GroupSize.Y * GroupSize.Z
	);

	// Used to signal that a kernel has executed. Set the most significant bit in NumData.
	FString SetAsExecuted = TEXT("    // Signal kernel executed by setting the most significant bit of NumData.\n");

	for (const FPCGPinPropertiesGPU& PinProps : Settings->OutputPins)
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

	if (Settings->KernelType == EPCGKernelType::PointProcessor)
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
	else if (Settings->KernelType == EPCGKernelType::PointGenerator)
	{
		KernelSpecificPreamble += FString::Format(TEXT("    const uint NumPoints = {0};\n"), { Settings->PointCount });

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
	int ThreadCount = 0;

	if (Settings->KernelType == EPCGKernelType::PointGenerator)
	{
		// Point generator has fixed thread count.
		ThreadCount = Settings->PointCount;
	}
	else if (Settings->KernelType == EPCGKernelType::PointProcessor)
	{
		// Processing volume depends on data arriving on primary pin.
		if (const FPCGPinProperties* InputPin = GetFirstPointInputPin())
		{
			ThreadCount = GetElementCountForInputPin(*InputPin, InBinding);
		}
	}
	else if (Settings->KernelType == EPCGKernelType::Custom)
	{
		if (Settings->DispatchThreadCount == EPCGDispatchThreadCount::FromFirstOutputPin)
		{
			if (const FPCGPinPropertiesGPU* OutputPin = Settings->OutputPins.IsEmpty() ? nullptr : &Settings->OutputPins[0])
			{
				FPCGDataCollectionDesc Desc;
				if (ensure(ComputeOutputBindingDataDesc(InBinding->Graph, OutputPin->Label, InBinding, Desc)))
				{
					ThreadCount = OutputPin->GetElementCountMultiplier() * Desc.ComputeDataElementCount(EPCGDataType::Any);
				}
			}
		}
		else if (Settings->DispatchThreadCount == EPCGDispatchThreadCount::FromProductOfInputPins)
		{
			for (const FName& PinLabel : Settings->ThreadCountInputPinLabels)
			{
				if (const FPCGPinProperties* InputPin = Settings->InputPins.FindByPredicate([PinLabel](const FPCGPinProperties& InProps) { return InProps.Label == PinLabel; }))
				{
					ThreadCount = FMath::Max(ThreadCount, 1) * GetElementCountForInputPin(*InputPin, InBinding);
				}
			}
		}
		else if (Settings->DispatchThreadCount == EPCGDispatchThreadCount::Fixed)
		{
			ThreadCount = Settings->FixedThreadCount;
		}
	}
	else
	{
		checkNoEntry();
	}

	if (IsThreadCountMultiplierInUse())
	{
		ThreadCount *= Settings->ThreadCountMultiplier;
	}

	return ThreadCount;
}

void UPCGCustomHLSLKernel::GetDataLabels(FName InPinLabel, TArray<FString>& OutDataLabels) const
{
	// Matches against {PinName}_AnyFunction('{DataLabel}'...
	const FString Pattern = FString::Format(TEXT("{0}_.*?[\\s]*?\\([\\s]*?'([a-zA-Z0-9_].*?)'"), { *InPinLabel.ToString() });
	const FString Source = Settings->ShaderFunctions + TEXT("\n") + Settings->ShaderSource;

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
	OutKeys.Append(Settings->KernelAttributeKeys);
}

uint32 UPCGCustomHLSLKernel::GetThreadCountMultiplier() const
{
	return Settings->ThreadCountMultiplier;
}

uint32 UPCGCustomHLSLKernel::GetElementCountMultiplier(FName InOutputPinLabel) const
{
	if (const FPCGPinPropertiesGPU* PinProps = Settings->OutputPins.FindByPredicate([InOutputPinLabel](const FPCGPinPropertiesGPU& InProps) { return InProps.Label == InOutputPinLabel; }))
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
	check(Settings);
	OutPins = Settings->InputPins;
}

void UPCGCustomHLSLKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	check(Settings);
	OutPins = Settings->OutputPins;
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
	// the user provided kernel name should greatly reduce the chance of things like that happening
	EntryPoint += TEXT("_") + GetName();

	const TCHAR InvalidCharacters[] = {
		TCHAR('\"'), TCHAR('\\'), TCHAR('\''), TCHAR('\"'), TCHAR(' '), TCHAR(','), TCHAR('.'), TCHAR('|'), TCHAR('&'), TCHAR('!'),
		TCHAR('~'), TCHAR('\n'), TCHAR('\r'), TCHAR('\t'), TCHAR('@'), TCHAR('#'), TCHAR('/'), TCHAR('('), TCHAR(')'), TCHAR('{'),
		TCHAR('}'), TCHAR('['), TCHAR(']'), TCHAR('='), TCHAR(';'), TCHAR(':'), TCHAR('^'), TCHAR('%'), TCHAR('$'), TCHAR('`') };

	for (TCHAR Char : InvalidCharacters)
	{
		EntryPoint.ReplaceCharInline(Char, TCHAR('_'));
	}
}
#endif // WITH_EDITOR

bool UPCGCustomHLSLKernel::IsThreadCountMultiplierInUse() const
{
	return Settings->KernelType == EPCGKernelType::Custom && Settings->DispatchThreadCount != EPCGDispatchThreadCount::Fixed;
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

	const FPCGComputeGraphContext* Context = static_cast<FPCGComputeGraphContext*>(InContext);
	const UPCGDataBinding* DataBinding = Context->DataBinding.Get();

	if (DataBinding)
	{
		TMap<FName, FPCGDataCollectionDesc> InputPinDescs;

		for (const FPCGPinProperties& Pin : Settings->InputPins)
		{
			FPCGDataCollectionDesc DataDesc;
			ensure(DataBinding->GetKernelPinDataDesc_GameThread(this, Pin.Label, /*bIsInputPin=*/true, DataDesc));
			InputPinDescs.Add(Pin.Label, MoveTemp(DataDesc));
		}

		TMap<FName, FPCGDataCollectionDesc> OutputPinDescs;

		for (const FPCGPinProperties& Pin : Settings->OutputPins)
		{
			FPCGDataCollectionDesc DataDesc;
			ensure(DataBinding->GetKernelPinDataDesc_GameThread(this, Pin.Label, /*bIsInputPin=*/false, DataDesc));
			OutputPinDescs.Add(Pin.Label, MoveTemp(DataDesc));
		}

		const FString Source = Settings->ShaderFunctions + Settings->ShaderSource;
		FRegexMatcher ModuleMatcher(FRegexPattern(PCGHLSLElement::AttributeFunctionPattern), Source);

		while (ModuleMatcher.FindNext())
		{
			const FString PinStr = ModuleMatcher.GetCaptureGroup(PCGHLSLElement::AttributePinCaptureGroup);
			const FString FuncStr = ModuleMatcher.GetCaptureGroup(PCGHLSLElement::AttributeFunctionCaptureGroup);
			const FString TypeStr = ModuleMatcher.GetCaptureGroup(PCGHLSLElement::AttributeTypeCaptureGroup);
			const FString NameStr = ModuleMatcher.GetCaptureGroup(PCGHLSLElement::AttributeNameCaptureGroup);

			const FName PinName = FName(*PinStr);
			const FPCGDataCollectionDesc* PinDesc = nullptr;

			auto ConstructFunctionText = [&PinStr, &FuncStr, &TypeStr]()
				{
					return FText::FromString(PinStr + TEXT("_") + FuncStr + TypeStr);
				};

			if (FuncStr == PCGCustomHLSLKernel::AttributeFunctionSet)
			{
				PinDesc = OutputPinDescs.Find(FName(*PinStr));

				if (!PinDesc && InputPinDescs.Find(PinName))
				{
#if PCG_KERNEL_LOGGING_ENABLED
					if (OutErrorText)
					{
						*OutErrorText = FText::Format(
							LOCTEXT("InvalidSetAttributeUsage", "Tried to call attribute function '{0}' on read-only input pin '{1}'."),
							ConstructFunctionText(),
							FText::FromName(PinName));
					}
#endif

					return false;
				}
			}
			else if (ensure(FuncStr == PCGCustomHLSLKernel::AttributeFunctionGet))
			{
				PinDesc = InputPinDescs.Find(FName(*PinStr));
			}

			if (!PinDesc)
			{
#if PCG_KERNEL_LOGGING_ENABLED
				if (OutErrorText)
				{
					*OutErrorText = FText::Format(
						LOCTEXT("InvalidAttributePinName", "Tried to call attribute function '{0}' on non-existent pin '{1}'."),
						ConstructFunctionText(),
						FText::FromName(PinName));
				}
#endif

				return false;
			}

			const UEnum* AttributeTypeEnum = StaticEnum<EPCGKernelAttributeType>();
			check(AttributeTypeEnum);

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
			const FName AttrName = FName(*NameStr);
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
	}

	return true;
}

bool UPCGCustomHLSLKernel::AreAllOutputPinsWritten(FText* OutWarningText) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGCustomHLSLKernel::AreAllOutputPinsWritten);

	const FString AllSource = Settings->ShaderFunctions + Settings->ShaderSource;

	// Non-custom kernels initialize the first output pin data automatically.
	if (Settings->KernelType != EPCGKernelType::Custom && !Settings->OutputPins.IsEmpty())
	{
		const FName AutomaticallyInitializedPin = Settings->OutputPins[0].Label;

		for (const FPCGPinPropertiesGPU& Pin : Settings->OutputPins)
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
				if (OutWarningText)
				{
					*OutWarningText = FText::Format(
						LOCTEXT("PinMayNotBeWritten", "Data on pin '{0}' may be uninitialized. Add code to write to this data, or mute this error in the node settings."),
						{ FText::FromName(Pin.Label) });
				}

				return false;
			}
		}
	}

	return true;
}

bool UPCGCustomHLSLKernel::ProcessShaderSource(FString* InOutSource, FText* OutErrorText) const
{
	TSet<TPair<FString, FString>> PinsRequiringElementCopy;

	const FString Source = Settings->ShaderFunctions + TEXT("\n") + Settings->ShaderSource;

	/** Regex for parsing usages of CopyElementFrom function. */
	constexpr TCHAR CopyElementPattern[] = { TEXT(/*TargetPin*/"([a-zA-Z0-9]+)" "_CopyElementFrom_" /*SourcePin*/"([a-zA-Z0-9]+)\\s*\\(") };
	constexpr int CopyElementTargetPinCaptureGroup = 1;
	constexpr int CopyElementSourcePinCaptureGroup = 2;

	FRegexMatcher ModuleMatcher(FRegexPattern(CopyElementPattern), Source);

	while (ModuleMatcher.FindNext())
	{
		const FString SourcePinStr = ModuleMatcher.GetCaptureGroup(CopyElementSourcePinCaptureGroup);
		const FPCGPinProperties* SourcePinProps = Settings->InputPins.FindByPredicate([Label=FName(*SourcePinStr)](const FPCGPinProperties& InProps) { return InProps.Label == Label; });
		if (!SourcePinProps)
		{
#if PCG_KERNEL_LOGGING_ENABLED
			if (OutErrorText)
			{
				*OutErrorText = FText::Format(LOCTEXT("InvalidCopySourcePin", "Invalid input pin '{0}' used in copy element expression."), FText::FromString(SourcePinStr));
			}
#endif
			return false;
		}

		const FString TargetPinStr = ModuleMatcher.GetCaptureGroup(CopyElementTargetPinCaptureGroup);
		const FPCGPinPropertiesGPU* TargetPinProps = Settings->OutputPins.FindByPredicate([Label=FName(*TargetPinStr)](const FPCGPinPropertiesGPU& InProps) { return InProps.Label == Label; });
		if (!TargetPinProps)
		{
#if PCG_KERNEL_LOGGING_ENABLED
			if (OutErrorText)
			{
				*OutErrorText = FText::Format(LOCTEXT("InvalidCopyTargetPin", "Invalid output pin '{0}' used in copy element expression."), FText::FromString(TargetPinStr));
			}
#endif
			return false;
		}

		if (SourcePinProps->AllowedTypes != TargetPinProps->AllowedTypes)
		{
#if PCG_KERNEL_LOGGING_ENABLED
			if (OutErrorText)
			{
				*OutErrorText = LOCTEXT("InvalidCopyPinTypes", "CopyFromElement only allowed across pins of matching type.");
			}
#endif
			return false;
		}

		PinsRequiringElementCopy.Emplace({ SourcePinStr, TargetPinStr });
	}

	if (!InOutSource)
	{
		return true;
	}

	// Replace function calls like Out_CopyElementFrom_In(...) with macro PCG_COPY_ALL_ATTRIBUTES_TO_OUTPUT(Out, In, ...).
	for (const TPair<FString, FString>& SourcePinTargetPin : PinsRequiringElementCopy)
	{
		InOutSource->ReplaceInline(
			*FString::Format(TEXT("{1}_CopyElementFrom_{0}("), { SourcePinTargetPin.Key, SourcePinTargetPin.Value }),
			*FString::Format(TEXT("PCG_COPY_ALL_ATTRIBUTES_TO_OUTPUT({1}, {0}, "), { SourcePinTargetPin.Key, SourcePinTargetPin.Value })
		);
	}

	return true;
}

const FPCGPinProperties* UPCGCustomHLSLKernel::GetFirstPointInputPin() const
{
	// Point processing input pin is first pin of type Point.
	return Settings->InputPins.FindByPredicate([](const FPCGPinProperties& InProps) { return InProps.AllowedTypes == EPCGDataType::Point; });
}

const FPCGPinPropertiesGPU* UPCGCustomHLSLKernel::GetFirstPointOutputPin() const
{
	// Point processing output pin is first pin of type Point.
	return Settings->OutputPins.FindByPredicate([](const FPCGPinPropertiesGPU& InProps) { return InProps.AllowedTypes == EPCGDataType::Point; });
}

int UPCGCustomHLSLKernel::GetElementCountForInputPin(const FPCGPinProperties& InInputPinProps, const UPCGDataBinding* InBinding) const
{
	check(InBinding);
	check(InBinding->Graph);

	FPCGDataCollectionDesc InputDesc;
	if (!InBinding->GetKernelPinDataDesc_GameThread(this, InInputPinProps.Label, /*bIsInputPin=*/true, InputDesc))
	{
		ensure(false);
		return false;
	}

	return InputDesc.ComputeDataElementCount(InInputPinProps.AllowedTypes);
}

#undef LOCTEXT_NAMESPACE
