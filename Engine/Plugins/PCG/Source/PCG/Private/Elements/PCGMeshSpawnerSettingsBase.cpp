// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGMeshSpawnerSettingsBase.h"

#include "Helpers/PCGHelpers.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorSimpleStruct.h"

#include "StructUtils/InstancedStruct.h"
#include "UObject/Package.h"

#if WITH_EDITOR
#include "PCGNode.h"
#include "Graph/PCGGPUGraphCompilationContext.h"
#include "Graph/PCGGraphCompiler.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSpawnerSettingsBase)

void UPCGMeshSpawnerSettingsBase::PostInitProperties()
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this, /*bCheckHierarchy=*/true))
	{
		SetMeshSelector<FPCGMeshSelectorSimpleStruct>();
	}

	Super::PostInitProperties();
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
TArray<UClass*> UPCGMeshSpawnerSettingsBase::GetAllowedMeshClasses() const
{
	const UScriptStruct* WrapperStruct = GetMeshDescriptorWrapperStruct();
	if (!WrapperStruct)
	{
		return {};
	}

	// The mesh class is a property of the descriptor, so it takes a descriptor to ask for it.
	const TInstancedStruct<FPCGMeshDescriptorWrapperBase> Wrapper(WrapperStruct);
	UClass* MeshClass = Wrapper.Get<FPCGMeshDescriptorWrapperBase>().GetMeshAssetClass();

	if (!MeshClass)
	{
		return {};
	}

	return { MeshClass };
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
void UPCGMeshSpawnerSettingsBase::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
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
