// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGMeshSpawnerSettingsBase.h"

#include "PCGNode.h"
#include "Compute/PCGKernelHelpers.h"
#include "Compute/BuiltInKernels/PCGMeshSpawnerAnalysisKernel.h"
#include "Elements/PCGMeshSpawnerElementBase.h"
#include "Elements/PCGMeshSpawnerKernel.h"
#include "Graph/PCGGPUGraphCompilationContext.h"
#include "Helpers/PCGHelpers.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorByAttributeStruct.h"
#include "MeshSelectors/PCGMeshSelectorPrimitiveDataStruct.h"
#include "MeshSelectors/PCGMeshSelectorSimpleStruct.h"

#include "AssetRegistry/AssetData.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/SharedPointer.h"
#include "UObject/Package.h"

#if WITH_EDITOR
#include "Graph/PCGGraphCompiler.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSpawnerSettingsBase)

namespace PCGMeshSpawnerSettingsBase
{
	static TAutoConsoleVariable<bool> CVarUseRawDataForAnalysis(
		TEXT("pcg.RuntimeGeneration.ISM.UseRawDataForGPUAnalysis"),
		true,
		TEXT("Read back raw data in GPU primitive instancing path rather than constructing an attribute set, to save CPU time. Read-only, must be set from ini."),
		ECVF_ReadOnly // Structural change, could flush graph compilation cache, but trickier to flush compute graph instance pool in UPCGGraph currently.
	);

	/** Culling cells are addressed with a shift, and the renderer's spatial hash levels are powers of two. */
	static int32 SanitizeCullGridSize(int32 In)
	{
		return FMath::RoundUpToPowerOfTwo(FMath::Max(In, 64));
	}
}

FPCGElementPtr UPCGMeshSpawnerSettingsBase::CreateElement() const
{
	return MakeShared<FPCGMeshSpawnerElementBase>();
}

void UPCGMeshSpawnerSettingsBase::PostInitProperties()
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this, /*bCheckHierarchy=*/true))
	{
		SetMeshSelector<FPCGMeshSelectorSimpleStruct>();
	}

	Super::PostInitProperties();
}

int32 UPCGMeshSpawnerSettingsBase::GetCullingCellSize() const
{
	return bSetupCullingCells ? PCGMeshSpawnerSettingsBase::SanitizeCullGridSize(CullingCellSize) : 0;
}

TArray<FPCGPinProperties> UPCGMeshSpawnerSettingsBase::InputPinProperties() const
{
	// Note: If executing on the GPU, we need to prevent multiple connections on inputs, since it is not supported at this time.
	// Also note: Since the ShouldExecuteOnGPU() is already tied to structural changes, we don't need to implement any logic for this in GetChangeTypeForProperty()
	const bool bAllowMultipleConnections = !ShouldExecuteOnGPU();

	TArray<FPCGPinProperties> Properties;
	FPCGPinProperties& InputPinProperty = Properties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point, bAllowMultipleConnections);
	InputPinProperty.SetRequiredPin();

	if (const FPCGMeshSelectorStructBase* Selector = GetMeshSelector())
	{
		Selector->AddInputPins(Properties);
	}

	return Properties;
}

const FPCGMeshSelectorStructBase* UPCGMeshSpawnerSettingsBase::GetMeshSelector() const
{
	return MeshSelector.GetPtr<FPCGMeshSelectorStructBase>();
}

#if WITH_EDITOR
const FPCGMeshDescriptorWrapperBase* UPCGMeshSpawnerSettingsBase::GetDefaultMeshDescriptorWrapper() const
{
	const UScriptStruct* WrapperStruct = GetMeshDescriptorWrapperStruct();
	if (!WrapperStruct)
	{
		return nullptr;
	}

	if (DefaultMeshDescriptorWrapper.GetScriptStruct() != WrapperStruct)
	{
		DefaultMeshDescriptorWrapper.InitializeAsScriptStruct(WrapperStruct);
	}

	return DefaultMeshDescriptorWrapper.GetPtr<FPCGMeshDescriptorWrapperBase>();
}

TArray<UClass*> UPCGMeshSpawnerSettingsBase::GetAllowedMeshClasses() const
{
	const FPCGMeshDescriptorWrapperBase* Wrapper = GetDefaultMeshDescriptorWrapper();
	UClass* MeshClass = Wrapper ? Wrapper->GetMeshAssetClass() : nullptr;
	if (!MeshClass)
	{
		return {};
	}

	return { MeshClass };
}

bool UPCGMeshSpawnerSettingsBase::ShouldFilterMeshAsset(const FAssetData& InAssetData) const
{
	const FPCGMeshDescriptorWrapperBase* Wrapper = GetDefaultMeshDescriptorWrapper();
	return Wrapper && !Wrapper->IsMeshAssetSupported(InAssetData);
}
#endif // WITH_EDITOR

#if WITH_EDITOR
bool UPCGMeshSpawnerSettingsBase::ShouldProduceOutputPoints(FPCGGPUCompilationContext& InCompilationContext, const UPCGNode* InNode) const
{
	if (!InCompilationContext.GetGraphCompiler().IsCooking())
	{
		return true;
	}

	return !InNode || InNode->IsOutputPinConnected(PCGPinConstants::DefaultOutputLabel) || bIsInspecting || bDebug;
}
#endif // WITH_EDITOR

void UPCGMeshSpawnerSettingsBase::PostLoadMeshSelector()
{
	if (FPCGMeshSelectorStructBase* Selector = MeshSelector.GetMutablePtr<FPCGMeshSelectorStructBase>())
	{
		Selector->PostLoadFixup(this);
	}

	RefreshMeshSelectorState();
}

void UPCGMeshSpawnerSettingsBase::RefreshMeshSelectorState()
{
	if (FPCGMeshSelectorStructBase* Selector = MeshSelector.GetMutablePtr<FPCGMeshSelectorStructBase>())
	{
		// Descriptors have no type picker of their own, so newly added entries arrive unset and only get a type here.
		Selector->SetDescriptorTypes(GetMeshDescriptorWrapperStruct());

#if WITH_EDITOR
		Selector->RefreshDisplayNames();
#endif // WITH_EDITOR
	}
}

#if WITH_EDITOR
void UPCGMeshSpawnerSettingsBase::CreateKernels(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, const UPCGNode* InNode, TArray<UPCGComputeKernel*>& OutKernels, TArray<FPCGKernelEdge>& OutEdges) const
{
	const FPCGMeshSelectorPrimitiveDataStruct* SelectorPrimitiveData = MeshSelector.GetPtr<FPCGMeshSelectorPrimitiveDataStruct>();
	const FPCGMeshSelectorByAttributeStruct* SelectorByAttribute = MeshSelector.GetPtr<FPCGMeshSelectorByAttributeStruct>();

	// Only the by-primitive-data selector supports the raw buffer optimization, for which the analysis data contains table indices.
	// For by-attribute spawning the analysis data contains upstream string keys which we can't currently remap to the downstream graph string keys.
	const bool bUseRawBuffer = SelectorPrimitiveData && PCGMeshSpawnerSettingsBase::CVarUseRawDataForAnalysis.GetValueOnAnyThread();

	UPCGMeshSpawnerKernel* SpawnerKernel = nullptr;

	// Create spawner kernel.
	{
		PCGKernelHelpers::FCreateKernelParams CreateParams(InObjectOuter, this, InNode);

		// If spawning by-primitive-data, wire up the primitive data.
		if (SelectorPrimitiveData)
		{
			CreateParams.NodeInputPinsToWire.Add(PCGMeshSpawner::PrimitiveTablePinLabel);
		}

		const bool bProduceOutputPoints = ShouldProduceOutputPoints(InOutContext, InNode);

		if (!bProduceOutputPoints)
		{
			CreateParams.NodeOutputPinsToWire.Empty();
		}

		SpawnerKernel = PCGKernelHelpers::CreateKernel<UPCGMeshSpawnerKernel>(InOutContext, CreateParams, OutKernels, OutEdges);
		SpawnerKernel->SetUseRawInstanceCountsBuffer(bUseRawBuffer);
		SpawnerKernel->SetProduceOutputPoints(bProduceOutputPoints);
		SpawnerKernel->SetTargetCullingGridSize(GetCullingCellSize());
		SpawnerKernel->SetHasCellHashTable(SelectorPrimitiveData || SelectorByAttribute);
	}

	// If doing by-attribute selection, add analysis kernel that will count how many instances of each mesh are present.
	if (SelectorByAttribute || SelectorPrimitiveData)
	{
		PCGKernelHelpers::FCreateKernelParams CreateParams(InObjectOuter, this, InNode);

		// Don't wire count kernel to node output pin, wire manually to the spawner kernel below.
		CreateParams.NodeOutputPinsToWire.Empty();

		UPCGMeshSpawnerAnalysisKernel* CountKernel = PCGKernelHelpers::CreateKernel<UPCGMeshSpawnerAnalysisKernel>(InOutContext, CreateParams, OutKernels, OutEdges);
		CountKernel->SetAttributeName(SelectorByAttribute ? SelectorByAttribute->MeshAttribute.GetAttributeName() : SelectorPrimitiveData->PrimitiveIndexAttribute);
		// We operate across all input data rather than spawning for each input data separately.
		CountKernel->SetEmitPerDataCounts(false);
		CountKernel->SetOutputRawBuffer(bUseRawBuffer);
		CountKernel->SetCullingCellExtent(GetCullingCellSize());

		if (SelectorPrimitiveData)
		{
			// The max number of unique primitives indices is the num elements in the input primitive data table.
			CountKernel->SetMaxNumUniqueValuesSource(EPCGMaxNumUniqueValuesSource::UniqueValueTable);
			CountKernel->SetMeshAttributeName(SelectorPrimitiveData->MeshAttribute);
			OutEdges.Emplace(FPCGPinReference(PCGMeshSpawner::PrimitiveTablePinLabel), FPCGPinReference(CountKernel, PCGAttributeAnalysisKernelConstants::UniqueValueTablePinLabel));
		}
		else
		{
			CountKernel->SetMaxNumUniqueValuesSource(EPCGMaxNumUniqueValuesSource::StringKeyValues);
		}

		OutEdges.Emplace(FPCGPinReference(CountKernel, PCGPinConstants::DefaultOutputLabel), FPCGPinReference(SpawnerKernel, PCGMeshSpawnerKernelConstants::InstanceCountsPinLabel));
		OutEdges.Emplace(FPCGPinReference(CountKernel, PCGMeshSpawnerAnalysisConstants::CullingCellMinMaxPositionsPinLabel), FPCGPinReference(SpawnerKernel, PCGMeshSpawnerKernelConstants::CullingCellMinMaxPositionsPinLabel));
		OutEdges.Emplace(FPCGPinReference(CountKernel, PCGMeshSpawnerAnalysisConstants::CellHashTablePinLabel), FPCGPinReference(SpawnerKernel, PCGMeshSpawnerKernelConstants::CellHashTablePinLabel));
	}
}

void UPCGMeshSpawnerSettingsBase::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	CullingCellSize = PCGMeshSpawnerSettingsBase::SanitizeCullGridSize(CullingCellSize);

	if (PropertyChangedEvent.Property)
	{
		if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGMeshSpawnerSettingsBase, InstancePackerType))
		{
			RefreshInstancePacker();
		}
		else if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGMeshSpawnerSettingsBase, MeshSelector))
		{
			RefreshMeshSelectorState();
		}
	}

	Super::PostEditChangeProperty(PropertyChangedEvent);
}

bool UPCGMeshSpawnerSettingsBase::CanEditChange(const FProperty* InProperty) const
{
	// Only the By Attribute selector partitions instances on component property overrides.
	if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UPCGMeshSpawnerSettingsBase, ComponentPropertyOverrides)
		&& !MeshSelector.GetPtr<FPCGMeshSelectorByAttributeStruct>())
	{
		return false;
	}

	return Super::CanEditChange(InProperty);
}

EPCGChangeType UPCGMeshSpawnerSettingsBase::GetChangeTypeForProperty(FPropertyChangedEvent& InPropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(InPropertyChangedEvent);

	// Mesh selectors can drive node pins.
	if (InPropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGMeshSpawnerSettingsBase, MeshSelector))
	{
		ChangeType |= EPCGChangeType::Structural | EPCGChangeType::Cosmetic;
	}

	return ChangeType;
}
#endif // WITH_EDITOR

void UPCGMeshSpawnerSettingsBase::SetInstancePackerType(TSubclassOf<UPCGInstanceDataPackerBase> InInstancePackerType)
{
	if (!InstancePackerParameters || InInstancePackerType != InstancePackerType)
	{
		if (InInstancePackerType != InstancePackerType)
		{
			InstancePackerType = InInstancePackerType;
		}

		RefreshInstancePacker();
	}
}

void UPCGMeshSpawnerSettingsBase::RefreshInstancePacker()
{
	if (InstancePackerType)
	{
		ensure(IsInGameThread());

		if (InstancePackerParameters)
		{
#if WITH_EDITOR
			InstancePackerParameters->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
#endif
			InstancePackerParameters->MarkAsGarbage();
			InstancePackerParameters = nullptr;
		}

		const EObjectFlags Flags = GetMaskedFlags(RF_PropagateToSubObjects);
		InstancePackerParameters = NewObject<UPCGInstanceDataPackerBase>(this, InstancePackerType, NAME_None, Flags);
	}
	else
	{
		InstancePackerParameters = nullptr;
	}
}
