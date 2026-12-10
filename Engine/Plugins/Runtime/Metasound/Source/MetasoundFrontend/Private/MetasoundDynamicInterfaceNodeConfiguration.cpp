// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundDynamicInterfaceNodeConfiguration.h"

#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundVertex.h"
#include "Misc/Optional.h"

namespace Metasound::Frontend::DynamicInterfaceNodeConfigurationPrivate
{
	// The configuration shapes a class only if its interface declares sub-interfaces or variants.
	static bool FindConfigurableClassInterface(const FMetasoundFrontendClass& InClass, FClassInterface& OutClassInterface)
	{
		const FNodeClassRegistryKey NodeClassKey(InClass.Metadata);
		return INodeClassRegistry::GetChecked().FindClassInterface(NodeClassKey, OutClassInterface)
			&& (OutClassInterface.ContainsSubInterfaces() || OutClassInterface.ContainsVariants());
	}

	static TInstancedStruct<FMetasoundFrontendClassInterface> CreateConfiguredClassInterface(const FClassInterface& InClassInterface,
		const TMap<FName, uint32>& InSubInterfaceCounts, const TMap<FName, FName>& InVariantSelections)
	{
		const FVertexInterface VertexInterface = InClassInterface.CreateVertexInterface(InSubInterfaceCounts, InVariantSelections);
		return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(FMetasoundFrontendClassInterface::GenerateClassInterface(VertexInterface));
	}

	static bool ContainsVertex(const FVertexInterface& InInterface, FName InVertexName, EVertexDirection InDirection)
	{
		return (InDirection == EVertexDirection::Input)
			? InInterface.ContainsInputVertex(InVertexName)
			: InInterface.ContainsOutputVertex(InVertexName);
	}

	struct FVariantContext
	{
		FClassInterface ClassInterface;

		// Built without selections, so it has the vertices and access types every selection produces.
		FVertexInterface ConfiguredInterface;

		// Points into ClassInterface.
		const FVariantDescription* Variant = nullptr;
	};

	// Unset unless the vertex is in the interface InSubInterfaceCounts produce and has a variant with data types. Only such a vertex
	// can be set, because a set keeps the configured instance counts.
	static TOptional<FVariantContext> FindVariantContext(const FMetasoundFrontendClass& InClass, const TMap<FName, uint32>& InSubInterfaceCounts,
		FName InVertexName, EVertexDirection InDirection)
	{
		TOptional<FVariantContext> Context(InPlace);
		if (!FindConfigurableClassInterface(InClass, Context->ClassInterface))
		{
			return {};
		}

		Context->ConfiguredInterface = Context->ClassInterface.CreateVertexInterface(InSubInterfaceCounts, TMap<FName, FName>());
		if (!ContainsVertex(Context->ConfiguredInterface, InVertexName, InDirection))
		{
			return {};
		}

		Context->Variant = Context->ClassInterface.FindVariantDescription(InVertexName, InDirection);
		if (!Context->Variant || Context->Variant->DataTypes.IsEmpty())
		{
			return {};
		}
		return Context;
	}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	static FMetaSoundFrontendSettableDataTypes MakeVariantSupport(const FVariantDescription& InVariant)
	{
		return FMetaSoundFrontendSettableDataTypes::MakeListed(InVariant.DataTypes, true);
	}

	static void AddVariantVertexChanges(const FClassInterface& InClassInterface, const FVertexInterface& InConfiguredInterface, FName InVariantName,
		FName InDataType, TArray<FMetaSoundFrontendVertexDataTypeChange>& OutChanges)
	{
		auto AddIfInVariant = [&InClassInterface, &InConfiguredInterface, InVariantName, InDataType, &OutChanges](FName InVertexName,
			EVertexDirection InDirection, EVertexAccessType InAccessType)
		{
			const FVariantDescription* Variant = InClassInterface.FindVariantDescription(InVertexName, InDirection);
			if (Variant && Variant->VariantName == InVariantName)
			{
				// Every instance copies its declared vertex, so the vertex carries the class interface's access type.
				FMetaSoundFrontendVertexDataTypeChange& Change = OutChanges.AddDefaulted_GetRef();
				Change.VertexName = InVertexName;
				Change.Direction = InDirection;
				Change.DataType = InDataType;
				Change.AccessType = CoreVertexAccessTypeToFrontendVertexAccessType(InAccessType);
				Change.Kind = EMetaSoundFrontendVertexChangeKind::Retyped;
			}
		};

		for (const FInputDataVertex& Input : InConfiguredInterface.GetInputInterface())
		{
			AddIfInVariant(Input.VertexName, EVertexDirection::Input, Input.AccessType);
		}

		for (const FOutputDataVertex& Output : InConfiguredInterface.GetOutputInterface())
		{
			AddIfInVariant(Output.VertexName, EVertexDirection::Output, Output.AccessType);
		}
	}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

	static const FSubInterfaceDescription* FindSubInterfaceDescription(const FClassInterface& InClassInterface, FName InSubInterfaceName)
	{
		return InClassInterface.GetSubInterfaceDescriptions().FindByPredicate([InSubInterfaceName](const FSubInterfaceDescription& InDescription)
		{
			return InDescription.SubInterfaceName == InSubInterfaceName;
		});
	}
} // namespace Metasound::Frontend::DynamicInterfaceNodeConfigurationPrivate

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
		return DynamicInterfaceNodeConfigurationPrivate::CreateConfiguredClassInterface(ClassInterface, SubInterfaceCounts, VariantSelections);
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

	// Variants are left unselected. A new node starts with unset vertices, and its first connection or an explicit edit
	// chooses each data type.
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

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
FMetaSoundFrontendSettableDataTypes FMetaSoundDynamicInterfaceNodeConfiguration::GetSettableVertexDataTypes(
	const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection) const
{
	using namespace Metasound;
	using namespace Metasound::Frontend::DynamicInterfaceNodeConfigurationPrivate;

	FClassInterface ClassInterface;
	if (!FindConfigurableClassInterface(InClass, ClassInterface))
	{
		return FMetaSoundFrontendSettableDataTypes::MakeFixed();
	}

	// The answer is the same for every node of the class, so an instance resolves without this configuration's instance counts.
	const FVariantDescription* Variant = ClassInterface.FindVariantDescription(InVertexName, InDirection);
	return (Variant && !Variant->DataTypes.IsEmpty()) ? MakeVariantSupport(*Variant) : FMetaSoundFrontendSettableDataTypes::MakeFixed();
}

bool FMetaSoundDynamicInterfaceNodeConfiguration::ResolveVertexDataType(const FMetasoundFrontendClass& InClass,
	const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection, FName InDataType,
	FMetaSoundFrontendVertexDataTypeResolution& OutResolution) const
{
	using namespace Metasound::Frontend::DynamicInterfaceNodeConfigurationPrivate;

	const TOptional<FVariantContext> Context = FindVariantContext(InClass, SubInterfaceCounts, InVertexName, InDirection);
	if (!Context || !MakeVariantSupport(*Context->Variant).Resolve(InDataType, InDirection, OutResolution.DataType))
	{
		return false;
	}

	AddVariantVertexChanges(Context->ClassInterface, Context->ConfiguredInterface, Context->Variant->VariantName, OutResolution.DataType,
		OutResolution.Changes);
	return true;
}

bool FMetaSoundDynamicInterfaceNodeConfiguration::ApplyVertexDataType(const FMetasoundFrontendClass& InClass,
	const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection,
	const FMetaSoundFrontendVertexDataTypeResolution& InResolution)
{
	using namespace Metasound::Frontend::DynamicInterfaceNodeConfigurationPrivate;

	const TOptional<FVariantContext> Context = FindVariantContext(InClass, SubInterfaceCounts, InVertexName, InDirection);
	if (!Context)
	{
		return false;
	}

	if (InResolution.DataType.IsNone())
	{
		VariantSelections.Remove(Context->Variant->VariantName);
	}
	else
	{
		VariantSelections.Add(Context->Variant->VariantName, InResolution.DataType);
	}
	return true;
}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
uint32 FMetaSoundDynamicInterfaceNodeConfiguration::GetSubInterfaceCount(const FMetasoundFrontendClass& InClass, FName InSubInterfaceName) const
{
	using namespace Metasound;
	using namespace Metasound::Frontend::DynamicInterfaceNodeConfigurationPrivate;

	FClassInterface ClassInterface;
	if (!FindConfigurableClassInterface(InClass, ClassInterface) || !FindSubInterfaceDescription(ClassInterface, InSubInterfaceName))
	{
		return 0;
	}

	// The vertex interface applies the default and the clamp, so the count matches the pins the node has.
	const FVertexInterface VertexInterface = ClassInterface.CreateVertexInterface(SubInterfaceCounts, VariantSelections);
	return static_cast<uint32>(VertexInterface.GetNumSubInterfaceInstances(InSubInterfaceName));
}

bool FMetaSoundDynamicInterfaceNodeConfiguration::CanSetSubInterfaceCount(const FMetasoundFrontendClass& InClass, FName InSubInterfaceName, uint32 InCount) const
{
	using namespace Metasound;
	using namespace Metasound::Frontend::DynamicInterfaceNodeConfigurationPrivate;

	FClassInterface ClassInterface;
	if (!FindConfigurableClassInterface(InClass, ClassInterface))
	{
		return false;
	}

	const FSubInterfaceDescription* Description = FindSubInterfaceDescription(ClassInterface, InSubInterfaceName);
	return Description && InCount >= Description->Min && InCount <= Description->Max;
}

bool FMetaSoundDynamicInterfaceNodeConfiguration::TrySetSubInterfaceCount(const FMetasoundFrontendClass& InClass, FName InSubInterfaceName, uint32 InCount)
{
	const bool bCanSet = CanSetSubInterfaceCount(InClass, InSubInterfaceName, InCount) && GetSubInterfaceCount(InClass, InSubInterfaceName) != InCount;
	if (!bCanSet)
	{
		return false;
	}

	SubInterfaceCounts.FindOrAdd(InSubInterfaceName) = InCount;
	return true;
}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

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
