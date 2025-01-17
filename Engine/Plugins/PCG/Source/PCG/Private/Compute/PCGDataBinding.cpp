// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PCGDataBinding.h"

#include "PCGNode.h"
#include "PCGParamData.h"
#include "PCGSettings.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGComputeKernel.h"
#include "Compute/Data/PCGProxyForGPUData.h"
#include "Data/PCGPointData.h"
#include "Metadata/PCGMetadata.h"

void UPCGDataBinding::Initialize(
	const UPCGComputeGraph* InComputeGraph,
	TWeakObjectPtr<UPCGComponent> InSourceComponent,
	const FPCGDataCollection& InComputeGraphElementInputData)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGDataBinding::Initialize);
	check(InComputeGraph);

	Graph = InComputeGraph;
	SourceComponent = InSourceComponent;

	AttributeTable = InComputeGraph->GetStaticAttributeTable();

	// String table always contains empty string in index 0 (and string key attributes are 0-initialized), and then any strings known statically at compilation time.
	StringTable = { FString() };
	StringTable.Append(Graph->GetStaticStringTable());

	InitializeInputData(InComputeGraphElementInputData);

#if PCG_KERNEL_LOGGING_ENABLED
	if (Graph->bLogDataDescriptions)
	{
		DebugLogDataDescriptions();
	}
#endif
}

bool UPCGDataBinding::GetKernelPinDataDesc_GameThread(const UPCGComputeKernel* InKernel, FName InPinLabel, bool bIsInput, FPCGDataCollectionDesc& OutDescription) const
{
	return ensure(Graph && InKernel) && GetKernelPinDataDesc_GameThread(Graph->GetBindingIndex(InKernel->GetKernelIndex(), InPinLabel, bIsInput), OutDescription);
}

bool UPCGDataBinding::GetKernelPinDataDesc_GameThread(int32 InGraphBindingIndex, FPCGDataCollectionDesc& OutDescription) const
{
	ensure(IsInGameThread());

	if (InGraphBindingIndex == INDEX_NONE)
	{
		ensure(false);
		return false;
	}

	if (const FPCGDataCollectionDesc* FoundDescription = OutputPinDataDescriptionCache.Find(InGraphBindingIndex))
	{
		OutDescription = *FoundDescription;
		return true;
	}

	if (Graph->ComputeKernelBindingDataDesc(InGraphBindingIndex, this, OutDescription))
	{
		OutputPinDataDescriptionCache.Add(InGraphBindingIndex, OutDescription);
		return true;
	}
	else
	{
		return false;
	}
}

void UPCGDataBinding::ReceiveDataFromGPU_GameThread(
	UPCGProxyForGPUData* InData,
	const UPCGSettings* InProducerSettings,
	EPCGExportMode InExportMode,
	FName InPinLabel,
	FName InPinLabelAlias)
{
	check(IsInGameThread());

	if (!!(InExportMode & EPCGExportMode::ComputeGraphOutput))
	{
		FPCGTaggedData& TaggedData = OutputDataCollection.TaggedData.Emplace_GetRef();
		TaggedData.Pin = InPinLabelAlias;
		TaggedData.Data = InData;
	}

	if (!!(InExportMode & EPCGExportMode::DebugVisualization))
	{
		TStrongObjectPtr<UPCGProxyForGPUData> Proxy;
		Proxy.Reset(InData);
		DataToDebug.Add(FPCGDataToDebug{ .Proxy = Proxy, .ProducerSettings = InProducerSettings, .PinLabel = InPinLabel, .PinLabelAlias = InPinLabelAlias });
	}

	if (!!(InExportMode & EPCGExportMode::Inspection))
	{
		TStrongObjectPtr<UPCGProxyForGPUData> Proxy;
		Proxy.Reset(InData);
		DataToInspect.Add(FPCGDataToDebug{ .Proxy = Proxy, .ProducerSettings = InProducerSettings, .PinLabel = InPinLabel, .PinLabelAlias = InPinLabelAlias });
	}
}

void UPCGDataBinding::ReceiveElementCountsFromGPU_GameThread(FName InPinLabel, const TArray<uint32>& InCounters)
{
	PinToElementCounts.FindOrAdd(InPinLabel) = InCounters;
}

void UPCGDataBinding::ApplyElementCounts_GameThread()
{
	for (FPCGTaggedData& Output : OutputDataCollection.TaggedData)
	{
		if (const TArray<uint32>* FoundElementCounts = PinToElementCounts.Find(Output.Pin))
		{
			if (UPCGProxyForGPUData* Data = const_cast<UPCGProxyForGPUData*>(Cast<UPCGProxyForGPUData>(Output.Data)))
			{
				Data->UpdateElementCountsFromReadback(*FoundElementCounts);
			}
		}
	}

	auto UpdateCountsOnDebugData = [This=this](TArray<FPCGDataToDebug>& DebugData)
	{
		for (FPCGDataToDebug& Data : DebugData)
		{
			const TArray<uint32>* FoundElementCounts = This->PinToElementCounts.Find(Data.PinLabelAlias);
			if (FoundElementCounts && Data.Proxy)
			{
				Data.Proxy->UpdateElementCountsFromReadback(*FoundElementCounts);
			}
		}
	};

	UpdateCountsOnDebugData(DataToInspect);
	UpdateCountsOnDebugData(DataToDebug);
}

void UPCGDataBinding::InitializeInputData(const FPCGDataCollection& InComputeGraphElementInputData)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGDataBinding::InitializeInputData);

	// Add compatible data objects from input collection.
	InputDataCollection.TaggedData.Reserve(InComputeGraphElementInputData.TaggedData.Num());
	for (const FPCGTaggedData& InputData : InComputeGraphElementInputData.TaggedData)
	{
		if (InputData.Data && PCGComputeHelpers::IsTypeAllowedAsInput(InputData.Data->GetDataType()))
		{
			InputDataCollection.TaggedData.Add(InputData);
		}
		else if (InputData.Data)
		{
			UE_LOG(LogPCG, Warning, TEXT("Stripped input data that is not currently supported by GPU execution: %s"), *InputData.Data->GetName());
		}
	}

	// Augment static tables with data incoming from CPU.
	AddInputDataAttributesToTable();
	AddInputDataStringsToTable();
	AddInputDataTagsToTable();
}

void UPCGDataBinding::AddInputDataAttributesToTable()
{
	for (const FPCGTaggedData& Data : InputDataCollection.TaggedData)
	{
		if (const UPCGProxyForGPUData* Proxy = Cast<UPCGProxyForGPUData>(Data.Data))
		{
			FPCGDataDesc SourceDesc;
			if (Proxy->GetDescription(SourceDesc))
			{
				for (FPCGKernelAttributeDesc& SourceAttrDesc : SourceDesc.AttributeDescs)
				{
					// Convert from absolute ID to index into metadata attributes.
					const int32 SourceAttributeTableIndex = PCGComputeHelpers::GetMetadataAttributeIndexFromAttributeId(SourceAttrDesc.Index);

					// Negative index means the attribute is a property rather than metadata.
					if (SourceAttributeTableIndex < 0)
					{
						continue;
					}

					const int32 ExistingAttributeId = AttributeTable.AddAttribute(SourceAttrDesc.Name, SourceAttrDesc.Type);

					if (ExistingAttributeId != SourceAttributeTableIndex)
					{
						AttributeIdRemap.Add(FSourceBufferAndAttributeIndex(Proxy->GetGPUInfo(), SourceAttributeTableIndex), ExistingAttributeId);
					}
				}
			}

		}
		else if (const UPCGMetadata* Metadata = Data.Data ? Data.Data->ConstMetadata() : nullptr)
		{
			TArray<FName> AttributeNames;
			TArray<EPCGMetadataTypes> AttributeTypes;
			Metadata->GetAttributes(AttributeNames, AttributeTypes);

			for (int Index = 0; Index < AttributeNames.Num(); ++Index)
			{
				const FName AttributeName = AttributeNames[Index];
				const EPCGKernelAttributeType AttributeType = PCGDataForGPUHelpers::GetAttributeTypeFromMetadataType(AttributeTypes[Index]);

				AttributeTable.AddAttribute(AttributeName, AttributeType);
			}
		}
	}
}

void UPCGDataBinding::AddInputDataStringsToTable()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGDataBinding::AddInputDataStringsToTable);
	check(Graph);

	for (const FPCGTaggedData& Data : InputDataCollection.TaggedData)
	{
		if (const UPCGProxyForGPUData* Proxy = Cast<UPCGProxyForGPUData>(Data.Data))
		{
			if (TSharedPtr<const FPCGProxyForGPUDataCollection> GPUInfo = Proxy->GetGPUInfo())
			{
				for (const FString& String : GPUInfo->GetStringTable())
				{
					StringTable.AddUnique(String);
				}

				continue;
			}
		}

		const UPCGMetadata* Metadata = Data.Data ? Data.Data->ConstMetadata() : nullptr;
		if (!Metadata)
		{
			continue;
		}

		TArray<FName> AttributeNames;
		TArray<EPCGMetadataTypes> AttributeTypes;
		Metadata->GetAttributes(AttributeNames, AttributeTypes);

		for (int AttributeIndex = 0; AttributeIndex < AttributeNames.Num(); ++AttributeIndex)
		{
			const FName AttributeName = AttributeNames[AttributeIndex];
			const EPCGKernelAttributeType AttributeType = PCGDataForGPUHelpers::GetAttributeTypeFromMetadataType(AttributeTypes[AttributeIndex]);

			if (AttributeType == EPCGKernelAttributeType::StringKey || AttributeType == EPCGKernelAttributeType::Name)
			{
				const FPCGMetadataAttributeBase* AttributeBase = Metadata->GetConstAttribute(AttributeName);
				if (!AttributeBase)
				{
					UE_LOG(LogPCG, Warning, TEXT("Attribute '%s' not found."), *AttributeName.ToString());
					continue;
				}

				auto AddEntryToStringTable = [AttributeBase, &StringTable=StringTable](int64 InValueKey)
				{
					if (AttributeBase->GetTypeId() == PCG::Private::MetadataTypes<FSoftObjectPath>::Id)
					{
						StringTable.AddUnique(static_cast<const FPCGMetadataAttribute<FSoftObjectPath>*>(AttributeBase)->GetValue(InValueKey).ToString());
					}
					else if (AttributeBase->GetTypeId() == PCG::Private::MetadataTypes<FString>::Id)
					{
						StringTable.AddUnique(static_cast<const FPCGMetadataAttribute<FString>*>(AttributeBase)->GetValue(InValueKey));
					}
					else if (AttributeBase->GetTypeId() == PCG::Private::MetadataTypes<FSoftClassPath>::Id)
					{
						StringTable.AddUnique(static_cast<const FPCGMetadataAttribute<FSoftClassPath>*>(AttributeBase)->GetValue(InValueKey).ToString());
					}
					else if (AttributeBase->GetTypeId() == PCG::Private::MetadataTypes<FName>::Id)
					{
						StringTable.AddUnique(static_cast<const FPCGMetadataAttribute<FName>*>(AttributeBase)->GetValue(InValueKey).ToString());
					}
					else
					{
						checkNoEntry();
					}
				};

				if (const UPCGPointData* PointData = Cast<UPCGPointData>(Data.Data))
				{
					for (const FPCGPoint& Point : PointData->GetPoints())
					{
						AddEntryToStringTable(AttributeBase->GetValueKey(Point.MetadataEntry));
					}
				}
				else if (const UPCGParamData* ParamData = Cast<UPCGParamData>(Data.Data))
				{
					const int32 NumElements = Metadata->GetItemCountForChild();

					for (int64 MetadataKey = 0; MetadataKey < NumElements; ++MetadataKey)
					{
						AddEntryToStringTable(AttributeBase->GetValueKey(MetadataKey));
					}
				}
				else { /** TODO: More attribute types! */ }
			}
		}
	}
}

void UPCGDataBinding::AddInputDataTagsToTable()
{
	for (const FPCGTaggedData& Data : InputDataCollection.TaggedData)
	{
		for (const FString& Tag : Data.Tags)
		{
			StringTable.AddUnique(Tag);
		}
	}
}

void UPCGDataBinding::DebugLogDataDescriptions()
{
#if PCG_KERNEL_LOGGING_ENABLED
	const UEnum* PCGDataTypeEnum = StaticEnum<EPCGDataType>();
	const UEnum* PCGKernelAttributeTypeEnum = StaticEnum<EPCGKernelAttributeType>();
	check(PCGDataTypeEnum && PCGKernelAttributeTypeEnum);

	UE_LOG(LogPCG, Display, TEXT("\n### METADATA ATTRIBUTE TABLE ###"));
	AttributeTable.DebugLog();

	UE_LOG(LogPCG, Display, TEXT("\n### STRING TABLE ###"));
	for (int32 i = 0; i < StringTable.Num(); ++i)
	{
		UE_LOG(LogPCG, Display, TEXT("\t%d: %s"), i, *StringTable[i]);
	}

	auto LogDataDescription = [this, PCGDataTypeEnum, PCGKernelAttributeTypeEnum](const FPCGDataCollectionDesc& InDataDesc)
	{
		for (int32 DataIndex = 0; DataIndex < InDataDesc.DataDescs.Num(); ++DataIndex)
		{
			const FPCGDataDesc& DataDesc = InDataDesc.DataDescs[DataIndex];

			UE_LOG(LogPCG, Display, TEXT("\t\tData Index %d"), DataIndex);
			UE_LOG(LogPCG, Display, TEXT("\t\t\tType: %s"), *PCGDataTypeEnum->GetDisplayNameTextByValue(static_cast<int64>(DataDesc.Type)).ToString());
			UE_LOG(LogPCG, Display, TEXT("\t\t\tElementCount: %d"), DataDesc.ElementCount);

			{
				FString TagStringKeys;
				for (int32 TagStringKey : DataDesc.TagStringKeys)
				{
					TagStringKeys += TEXT(", ");
					TagStringKeys += FString::Format(TEXT("{0}"), { TagStringKey });
				}

				UE_LOG(LogPCG, Display, TEXT("\t\t\tTag String Keys%s"), *TagStringKeys);
			}

			UE_LOG(LogPCG, Display, TEXT("\t\t\tAttributes (%d)"), DataDesc.AttributeDescs.Num());

			for (int32 AttributeIndex = 0; AttributeIndex < DataDesc.AttributeDescs.Num(); ++AttributeIndex)
			{
				const FPCGKernelAttributeDesc& AttributeDesc = DataDesc.AttributeDescs[AttributeIndex];

				FString UniqueStringKeys;
				for (int32 StringKey : AttributeDesc.GetUniqueStringKeys())
				{
					UniqueStringKeys += TEXT(", ");
					UniqueStringKeys += FString::Format(TEXT("{0}"), { StringKey });
				}

				UE_LOG(LogPCG, Display, TEXT("\t\t\t\tID: %d\t\tName: %s\t\tType: %s\t\tUniqueStringKeys%s"),
					AttributeDesc.Index,
					*AttributeDesc.Name.ToString(),
					*PCGKernelAttributeTypeEnum->GetDisplayNameTextByValue(static_cast<int64>(AttributeDesc.Type)).ToString(),
					UniqueStringKeys.IsEmpty() ? TEXT(": ") : *UniqueStringKeys);
			}
		}
	};

	// TODO - we don't have explicit pin lists for kernels because we don't need them. Decide how to bring this back or pivot the feature.
	//UE_LOG(LogPCG, Display, TEXT("\n### INPUT PIN DATA DESCRIPTIONS ###"));
	//for (const TSoftObjectPtr<const UPCGNode>& Node : Graph->KernelToNode)
	//{
	//	const UPCGSettings* Settings = Node.IsValid() ? Node->GetSettings() : nullptr;
	//	if (Settings && Settings->bDumpDataDescriptions)
	//	{
	//		UE_LOG(LogPCG, Display, TEXT("Node: %s"), *Node->GetNodeTitle(EPCGNodeTitleType::ListView).ToString());

	//		for (const UPCGPin* Pin : Node->GetInputPins())
	//		{
	//			const FPCGDataCollectionDesc DataDesc = PCGDataForGPUHelpers::ComputeInputPinDataDesc(Pin, this);
	//			UE_LOG(LogPCG, Display, TEXT("\tInput Pin: %s (%d data)"), *Pin->Properties.Label.ToString(), DataDesc.DataDescs.Num());
	//			LogDataDescription(DataDesc);
	//		}

	//		for (const UPCGPin* Pin : Node->GetOutputPins())
	//		{
	//			FPCGDataCollectionDesc DataDesc;
	//			if (ensure(GetOutputPinDataDesc_GameThread(Pin, Settings, DataDesc)))
	//			{
	//				UE_LOG(LogPCG, Display, TEXT("\tOutput Pin: %s (%d data)"), *Pin->Properties.Label.ToString(), DataDesc.DataDescs.Num());
	//				LogDataDescription(DataDesc);
	//			}
	//			else
	//			{
	//				UE_LOG(LogPCG, Display, TEXT("\tOutput Pin: %s MISSING!"), *Pin->Properties.Label.ToString());
	//			}
	//		}
	//	}
	//}
#endif
}
