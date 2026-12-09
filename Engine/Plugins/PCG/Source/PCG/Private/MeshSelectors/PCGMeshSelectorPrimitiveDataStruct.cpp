// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshSelectors/PCGMeshSelectorPrimitiveDataStruct.h"

#include "PCGElement.h"
#include "PCGParamData.h"
#include "PCGPin.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "Elements/Metadata/PCGMetadataElementCommon.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"
#include "MeshSelectors/PCGMeshDescriptorOverrides.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Utils/PCGLogErrors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSelectorPrimitiveDataStruct)

#define LOCTEXT_NAMESPACE "PCGMeshSelectorPrimitiveDataStruct"

void FPCGMeshSelectorPrimitiveDataStruct::PostLoadFixup(UObject* Owner)
{
	if (FPCGMeshDescriptorWrapperBase* Wrapper = TemplateDescriptor.GetMutablePtr<FPCGMeshDescriptorWrapperBase>())
	{
		Wrapper->PostLoadFixup(Owner);
	}
}

void FPCGMeshSelectorPrimitiveDataStruct::SetDescriptorTypes(const UScriptStruct* InWrapperStruct)
{
	if (InWrapperStruct && TemplateDescriptor.GetScriptStruct() != InWrapperStruct)
	{
		TemplateDescriptor.InitializeAsScriptStruct(InWrapperStruct);
	}
}

void FPCGMeshSelectorPrimitiveDataStruct::AddInputPins(TArray<FPCGPinProperties>& InOutPinProperties) const
{
	FPCGPinProperties& PinProperties = InOutPinProperties.Emplace_GetRef(PCGMeshSpawner::PrimitiveTablePinLabel, EPCGDataType::Param, /*bAllowMultipleConnections=*/false);
	PinProperties.SetRequiredPin();
#if WITH_EDITOR
	PinProperties.Tooltip = LOCTEXT("PrimitiveDataPinTooltip", "Table of attributes that drive primitive properties. The primitive index attribute on the input points index into rows of this table. This data is only used on the CPU; GPU data will be read back to CPU.");
#endif // WITH_EDITOR
}

bool FPCGMeshSelectorPrimitiveDataStruct::SelectMeshInstances(
	FPCGMeshSpawnerContextBase& Context,
	const UPCGMeshSpawnerSettingsBase* Settings,
	const UPCGBasePointData* InPointData,
	TArray<FPCGMeshInstanceList>& OutMeshInstances,
	UPCGBasePointData* OutPointData) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMeshSelectorPrimitiveDataStruct::SelectMeshInstances);

	if (!Settings)
	{
		return true;
	}

	if (!InPointData || !InPointData->ConstMetadata())
	{
		PCGLog::InputOutput::LogInvalidInputDataError(&Context);
		return true;
	}

	if (!InPointData->Metadata->HasAttribute(PrimitiveIndexAttribute))
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, FText::Format(LOCTEXT("AttributeNotInMetadata", "Attribute '{0}' is not in the metadata"), FText::FromName(PrimitiveIndexAttribute)));
		return true;
	}

	if (!TemplateDescriptor.GetScriptStruct())
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, LOCTEXT("NoTemplateDescriptor", "The mesh selector has no template descriptor set."));
		return true;
	}

	// Read the data table and create MeshInstanceList out of it
	const TArray<FPCGTaggedData> PrimitiveTableInput = Context.InputData.GetInputsByPin(PCGMeshSpawner::PrimitiveTablePinLabel);
	if (PrimitiveTableInput.IsEmpty())
	{
		PCGE_LOG_C(Error, GraphAndLog, &Context, FText::Format(LOCTEXT("MissingPrimitiveTable", "No data on the '{0}' pin, so there are no primitives to spawn."), FText::FromName(PCGMeshSpawner::PrimitiveTablePinLabel)));
		return true;
	}

	if (PrimitiveTableInput.Num() > 1)
	{
		PCGLog::InputOutput::LogFirstInputOnlyWarning(PCGMeshSpawner::PrimitiveTablePinLabel, &Context);
	}

	const UPCGParamData* PrimitiveTableData = Cast<const UPCGParamData>(PrimitiveTableInput[0].Data);
	if (!PrimitiveTableData || !PrimitiveTableData->ConstMetadata())
	{
		PCGLog::InputOutput::LogInvalidInputDataError(&Context);
		return true;
	}

	const bool bUseAttributeMaterialOverrides = !MaterialOverrideAttributes.IsEmpty();

	const FPCGAttributePropertyInputSelector MeshSelector = FPCGAttributePropertyInputSelector::CreateAttributeSelector<FPCGAttributePropertyInputSelector>(MeshAttribute);
	TArray<FSoftObjectPath> Meshes;

	if (!PCGAttributeAccessorHelpers::ExtractAllValues<FSoftObjectPath>(PrimitiveTableData, MeshSelector, Meshes, &Context, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible))
	{
		return true;
	}

	if (Meshes.IsEmpty())
	{
		return true;
	}

	const FPCGMeshDescriptorWrapperBase& TemplateWrapper = TemplateDescriptor.Get<FPCGMeshDescriptorWrapperBase>();

	// One descriptor per table row, seeded from the template then given that row's mesh and materials.
	TArray<TInstancedStruct<FPCGMeshDescriptorWrapperBase>> Descriptors;
	Descriptors.Reserve(Meshes.Num());

	for (int32 RowIndex = 0; RowIndex < Meshes.Num(); ++RowIndex)
	{
		TInstancedStruct<FPCGMeshDescriptorWrapperBase>& Holder = Descriptors.Add_GetRef(TemplateDescriptor);
		FPCGMeshDescriptorWrapperBase& Descriptor = Holder.GetMutable<FPCGMeshDescriptorWrapperBase>();

		Descriptor.SetMeshPath(Meshes[RowIndex]);

		FPCGMeshMaterialOverrideHelper MaterialOverrideHelper;
		MaterialOverrideHelper.Initialize(Context, bUseAttributeMaterialOverrides, Descriptor.GetOverrideMaterials(), MaterialOverrideAttributes, PrimitiveTableData->ConstMetadata());
		if (MaterialOverrideHelper.IsValid())
		{
			// Param data keys are between 0 and Num() - 1;
			Descriptor.SetOverrideMaterials(MaterialOverrideHelper.GetMaterialOverrides(PCGMetadataEntryKey{RowIndex}));
		}

		Context.MeshToOutPoints.FindOrAdd(TSoftObjectPtr<UObject>(Meshes[RowIndex])).FindOrAdd(OutPointData);
	}

	// Applied last so the table's property overrides win over the mesh and material attributes above.
	FPCGMeshDescriptorOverrides Overrides;
	Overrides.Initialize(TemplateWrapper, PrimitiveOverrideAttributes, PrimitiveTableData, &Context);

	// Each descriptor reads the table row it was built from.
	for (int32 RowIndex = 0; RowIndex < Descriptors.Num(); ++RowIndex)
	{
		Overrides.Apply(Descriptors[RowIndex].GetMutable<FPCGMeshDescriptorWrapperBase>(), RowIndex);
	}

	FPCGPackedCustomData CustomData;
	PackCustomPrimitiveData(PrimitiveTableData, Meshes.Num(), CustomData, &Context);

	// @todo_pcg: Time Slice, maybe partition is better?
	const FPCGAttributePropertyInputSelector PrimitiveIndexSelector = FPCGAttributePropertyInputSelector::CreateAttributeSelector<FPCGAttributePropertyInputSelector>(PrimitiveIndexAttribute);
	const TUniquePtr<const IPCGAttributeAccessor> PrimitiveIndexAccessor = PCGAttributeAccessorHelpers::CreateConstAccessor(InPointData, PrimitiveIndexSelector);
	const TUniquePtr<const IPCGAttributeAccessorKeys> PrimitiveIndexKeys = PCGAttributeAccessorHelpers::CreateConstKeys(InPointData, PrimitiveIndexSelector);

	if (!PrimitiveIndexAccessor || !PrimitiveIndexKeys)
	{
		PCGLog::Metadata::LogFailToCreateAccessorError(PrimitiveIndexSelector, &Context);
		return true;
	}

	const TConstPCGValueRange<FTransform> InTransformRange = InPointData->GetConstTransformValueRange();

	TArray<TPair</*MeshInstanceIndex*/int32, /*ReverseMeshInstanceIndex*/int32>> PrimitiveToMeshInstanceMapping;
	PrimitiveToMeshInstanceMapping.Init({INDEX_NONE, INDEX_NONE}, Descriptors.Num());

	bool bHasInvalidRotations = false;

	// Only worth telling mirrored instances apart when the family can put them on a component of their own.
	const bool bSplitMirroredInstances = TemplateWrapper.NeedsSeparateComponentForMirroredInstances();

	PCGMetadataElementCommon::ApplyOnAccessor<int32>(*PrimitiveIndexKeys, *PrimitiveIndexAccessor, [&InTransformRange, &OutMeshInstances, &Descriptors, &PrimitiveToMeshInstanceMapping, &Context, InPointData, OutPointData, &CustomData, &bHasInvalidRotations, bSplitMirroredInstances](int32 PrimitiveIndex, int32 PointIndex)
	{
		if (!Descriptors.IsValidIndex(PrimitiveIndex))
		{
			return;
		}

		const TInstancedStruct<FPCGMeshDescriptorWrapperBase>& RowTemplate = Descriptors[PrimitiveIndex];
		const FPCGMeshDescriptorWrapperBase& Descriptor = RowTemplate.Get<FPCGMeshDescriptorWrapperBase>();
		const FTransform& InTransform = InTransformRange[PointIndex];

		if (!InTransform.IsRotationNormalized())
		{
			bHasInvalidRotations = true;
			return;
		}

		// Families that do not split mirrored instances keep every instance on the forward list.
		const bool bReverseInstance = bSplitMirroredInstances && InTransform.GetDeterminant() < 0;
		int32& MeshInstanceIndex = bReverseInstance ? PrimitiveToMeshInstanceMapping[PrimitiveIndex].Value : PrimitiveToMeshInstanceMapping[PrimitiveIndex].Key;
		if (MeshInstanceIndex == INDEX_NONE)
		{
			FMeshInstanceVariation Variation;
			Variation.MaterialOverrides = Descriptor.GetOverrideMaterials();
			Variation.CustomPrimitiveData = CustomData.GetViewForIndex(PrimitiveIndex);
			Variation.DescriptorIndex = PrimitiveIndex;
			Variation.bReverseCulling = bReverseInstance;

			FPCGMeshInstanceList& NewInstanceList = GetOrCreateInstanceList(OutMeshInstances, RowTemplate, Variation, InPointData);

			MeshInstanceIndex = static_cast<int32>(&NewInstanceList - OutMeshInstances.GetData());
		}

		check(MeshInstanceIndex != INDEX_NONE);
		FPCGMeshInstanceList& InstanceList = OutMeshInstances[MeshInstanceIndex];
		Context.MeshToOutPoints[TSoftObjectPtr<UObject>(Descriptor.GetMeshPath())][OutPointData].Add(PointIndex);
		InstanceList.Instances.Emplace(InTransform);
		InstanceList.InstancesIndices.Emplace(PointIndex);

	}, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible);

	if (bHasInvalidRotations)
	{
		PCGLog::Validation::LogInvalidRotationsSkipped();
	}

	return true;
}

void FPCGMeshSelectorPrimitiveDataStruct::PackCustomPrimitiveData(const UPCGData* InputData, int32 NumInstances, FPCGPackedCustomData& OutCustomPrimitiveData, FPCGContext* OptionalContext) const
{
	if (!CustomPrimitiveDataAttributes.IsEmpty())
	{
		PCGInstanceDataPackerBase::FPackedDataParams Params =
		{
			.CommonParams =
			{
				.NumInstances = NumInstances,
				.OutPackedCustomData = &OutCustomPrimitiveData,
				.OptionalContext = OptionalContext
			},
			.InData = InputData,
			.Selectors = CustomPrimitiveDataAttributes
		};

		PCGInstanceDataPackerBase::PackCustomData(Params);
	}
}

#undef LOCTEXT_NAMESPACE
