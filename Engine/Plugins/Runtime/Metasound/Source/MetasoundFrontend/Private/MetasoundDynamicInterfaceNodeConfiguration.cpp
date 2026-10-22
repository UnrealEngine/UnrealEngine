// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundDynamicInterfaceNodeConfiguration.h"

#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundVertex.h"


TInstancedStruct<FMetasoundFrontendClassInterface> FMetaSoundDynamicInterfaceNodeConfiguration::OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const
{
	using namespace Metasound;
	using namespace Metasound::Frontend;

	const FNodeClassRegistryKey NodeClassKey(InNodeClass.Metadata);

	// Primary path: look up FClassInterface from the registry
	FClassInterface ClassInterface;
	bool bFound = INodeClassRegistry::GetChecked().FindClassInterface(NodeClassKey, ClassInterface);

	if (!bFound)
	{
		UE_LOGF(LogMetaSound, Error, "Failed to find interface for node class %ls while attempting to configure interface.", *NodeClassKey.ToString());
		return {};
	}

	if (ClassInterface.ContainsSubInterfaces() || ClassInterface.ContainsVariants())
	{
		FVertexInterface VertexInterface = ClassInterface.CreateVertexInterface(SubInterfaceCounts, VariantSelections);
		return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(FMetasoundFrontendClassInterface::GenerateClassInterface(VertexInterface));
	}

	// If we get here, a FMetaSoundDynamicInterfaceNodeConfiguration is attached to a node
	// whose FClassInterface has no sub-interfaces or variants. This is a
	// configuration mismatch.
	UE_LOGF(LogMetaSound, Warning, "FMetaSoundDynamicInterfaceNodeConfiguration attached to node class %ls which has no sub-interfaces or variants. Configuration will have no effect.", *NodeClassKey.ToString());
	return {};
}

void FMetaSoundDynamicInterfaceNodeConfiguration::InitializeDefaults(const FMetasoundFrontendClass& InNodeClass)
{
	Super::InitializeDefaults(InNodeClass);

	using namespace Metasound;
	using namespace Metasound::Frontend;

	const FNodeClassRegistryKey NodeClassKey(InNodeClass.Metadata);

	// Primary path: look up FClassInterface from the registry
	FClassInterface ClassInterface;
	bool bFound = INodeClassRegistry::GetChecked().FindClassInterface(NodeClassKey, ClassInterface);

	if (!bFound)
	{
		UE_LOGF(LogMetaSound, Error, "Failed to find interface for node class %ls while attempting to configure interface.", *NodeClassKey.ToString());
		return;
	}

	for (const FVariantDescription& Variant : ClassInterface.GetVariantDescriptions())
	{
		// Select the first variant if there is currently no variant type chosen
		if (!Variant.DataTypes.IsEmpty() && !VariantSelections.Contains(Variant.VariantName))
		{
			for (const FName& DataTypeName : Variant.DataTypes)
			{
				FDataTypeRegistryInfo DataTypeInfo;
				if (IDataTypeRegistry::Get().GetDataTypeInfo(DataTypeName, DataTypeInfo) && !DataTypeInfo.bIsAbstract)
				{
					VariantSelections.Add(Variant.VariantName, DataTypeName);
					break;
				}
			}	
		}
	}

	for (const FSubInterfaceDescription& SubInterface : ClassInterface.GetSubInterfaceDescriptions())
	{
		// Use the class default instance count if there is currently no count set
		if (!SubInterfaceCounts.Contains(SubInterface.SubInterfaceName))
		{
			SubInterfaceCounts.Add(SubInterface.SubInterfaceName, FMath::Clamp(SubInterface.NumDefault, SubInterface.Min, SubInterface.Max));
		}
	}
}

TSharedPtr<const Metasound::IOperatorData> FMetaSoundDynamicInterfaceNodeConfiguration::GetOperatorData() const
{
	// No additional operator data needed. Sub-interface layouts are carried
	// on the FVertexInterface produced by FGraphBuilder via FClassInterface.
	return nullptr;
}

#if WITH_DEV_AUTOMATION_TESTS
TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> FMetaSoundDynamicInterfaceNodeConfiguration::CreateTestConfigurations(const FMetasoundFrontendClass& InNodeClass) const
{
	using namespace Metasound;
	using namespace Metasound::Frontend;

	// Bounded so a wide sub-interface (e.g. 1..1000 instances) can't explode the matrix.
	constexpr int32 MaxConfigurations = 24;
	constexpr uint32 MaxSubInterfaceInstances = 3;

	const FNodeClassRegistryKey NodeClassKey(InNodeClass.Metadata);

	FClassInterface ClassInterface;
	if (!INodeClassRegistry::GetChecked().FindClassInterface(NodeClassKey, ClassInterface))
	{
		UE_LOGF(LogMetaSound, Error, "Failed to find interface for node class %ls while attempting to enumerate test configurations.", *NodeClassKey.ToString());
		return {};
	}

	if (!ClassInterface.ContainsSubInterfaces() && !ClassInterface.ContainsVariants())
	{
		// Configuration mismatch, already reported by OverrideDefaultInterface.
		return {};
	}

	// Per-dimension choices: each variant's supported data types; each sub-interface's instance
	// counts at its boundaries (Min / NumDefault / a capped Max), not the whole range.
	TArray<TPair<FName, TArray<FName>>> VariantChoices;
	for (const FVariantDescription& Variant : ClassInterface.GetVariantDescriptions())
	{
		if (!Variant.DataTypes.IsEmpty())
		{
			VariantChoices.Emplace(Variant.VariantName, Variant.DataTypes);
		}
	}

	TArray<TPair<FName, TArray<uint32>>> CountChoices;
	for (const FSubInterfaceDescription& SubInterface : ClassInterface.GetSubInterfaceDescriptions())
	{
		TArray<uint32> Counts;
		Counts.AddUnique(FMath::Max(SubInterface.Min, 1u));
		Counts.AddUnique(FMath::Clamp(SubInterface.NumDefault, 1u, MaxSubInterfaceInstances));
		Counts.AddUnique(FMath::Clamp(SubInterface.Max, 1u, MaxSubInterfaceInstances));
		CountChoices.Emplace(SubInterface.SubInterfaceName, MoveTemp(Counts));
	}

	TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> Configurations;
	auto AddConfiguration = [&Configurations](TMap<FName, uint32>&& InSubInterfaceCounts, TMap<FName, FName>&& InVariantSelections)
	{
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make<FMetaSoundDynamicInterfaceNodeConfiguration>();
		FMetaSoundDynamicInterfaceNodeConfiguration& Value = Configuration.GetMutable<FMetaSoundDynamicInterfaceNodeConfiguration>();
		Value.SubInterfaceCounts = MoveTemp(InSubInterfaceCounts);
		Value.VariantSelections = MoveTemp(InVariantSelections);
		Configurations.Add(MoveTemp(Configuration));
	};

	const int32 NumDimensions = VariantChoices.Num() + CountChoices.Num();
	if (NumDimensions == 0)
	{
		// Nothing to enumerate (e.g. a variant declaring no data types). The class defaults are
		// still a valid configuration and beat testing the node unconfigured.
		AddConfiguration({}, {});
		return Configurations;
	}

	// Odometer over all choice dimensions to build the bounded cartesian product.
	TArray<int32> Indices;
	Indices.Init(0, NumDimensions);
	for (bool bHasMore = true; bHasMore && Configurations.Num() < MaxConfigurations; )
	{
		TMap<FName, FName> SelectedVariants;
		for (int32 DimIndex = 0; DimIndex < VariantChoices.Num(); ++DimIndex)
		{
			SelectedVariants.Add(VariantChoices[DimIndex].Key, VariantChoices[DimIndex].Value[Indices[DimIndex]]);
		}

		TMap<FName, uint32> SelectedCounts;
		for (int32 DimIndex = 0; DimIndex < CountChoices.Num(); ++DimIndex)
		{
			SelectedCounts.Add(CountChoices[DimIndex].Key, CountChoices[DimIndex].Value[Indices[VariantChoices.Num() + DimIndex]]);
		}

		AddConfiguration(MoveTemp(SelectedCounts), MoveTemp(SelectedVariants));

		// Advance the odometer (rightmost dimension fastest).
		bHasMore = false;
		for (int32 DimIndex = NumDimensions - 1; DimIndex >= 0; --DimIndex)
		{
			const int32 DimensionSize = (DimIndex < VariantChoices.Num())
				? VariantChoices[DimIndex].Value.Num()
				: CountChoices[DimIndex - VariantChoices.Num()].Value.Num();
			if (++Indices[DimIndex] < DimensionSize)
			{
				bHasMore = true;
				break;
			}
			Indices[DimIndex] = 0;
		}
	}

	return Configurations;
}
#endif // WITH_DEV_AUTOMATION_TESTS
