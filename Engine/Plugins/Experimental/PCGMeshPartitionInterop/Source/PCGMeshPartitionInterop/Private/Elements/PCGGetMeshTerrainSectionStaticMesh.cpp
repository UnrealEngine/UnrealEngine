// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGGetMeshTerrainSectionStaticMesh.h"

#include "PCGMeshPartitionInteropModule.h"
#include "Data/PCGMeshTerrainSectionData.h"

#include "PCGParamData.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttribute.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Utils/PCGLogErrors.h"

#include "Algo/AnyOf.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"

#include "MeshPartitionCompiledSection.h"

#if WITH_EDITOR
#include "MeshPartitionPreviewSection.h"
#endif

#define LOCTEXT_NAMESPACE "PCGGetMeshTerrainSectionStaticMeshElement"

namespace UE::MeshPartition
{

#if WITH_EDITOR
FText UPCGGetMeshTerrainSectionStaticMeshSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Get Mesh Terrain Section Static Mesh");
}

FText UPCGGetMeshTerrainSectionStaticMeshSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Emits an attribute set with the soft object paths to the static meshes of the given mesh terrain section");
}
#endif // WITH_EDITOR

TArray<FPCGPinProperties> UPCGGetMeshTerrainSectionStaticMeshSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	FPCGPinProperties& InputPin = PinProperties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, FPCGDataTypeInfoMeshTerrainSection::AsId(), /*bInAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	InputPin.SetRequiredPin();
	return PinProperties;
}

TArray<FPCGPinProperties> UPCGGetMeshTerrainSectionStaticMeshSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	FPCGPinProperties& Pin = PinProperties.Emplace_GetRef(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Param);
	Pin.bAllowMultipleData = false;
	return PinProperties;
}

FPCGElementPtr UPCGGetMeshTerrainSectionStaticMeshSettings::CreateElement() const
{
	return MakeShared<FPCGGetMeshTerrainSectionStaticMeshElement>();
}

bool FPCGGetMeshTerrainSectionStaticMeshElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGGetMeshTerrainSectionStaticMeshElement::ExecuteInternal);
	check(InContext);

	const UPCGGetMeshTerrainSectionStaticMeshSettings* Settings = InContext->GetInputSettings<UPCGGetMeshTerrainSectionStaticMeshSettings>();
	check(Settings);

	const TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	if (Inputs.IsEmpty())
	{
		return true;
	}

	if (Inputs.Num() > 1)
	{
		PCGLog::InputOutput::LogFirstInputOnlyWarning(PCGPinConstants::DefaultInputLabel, InContext);
	}

	const UPCGMeshTerrainSectionData* SectionData = Cast<UPCGMeshTerrainSectionData>(Inputs[0].Data.Get());
	if (!SectionData)
	{
		return true;
	}

	AActor* Actor = SectionData->GetSectionActor();
	if (!Actor)
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("InvalidActor", "Input section actor is no longer valid."), InContext);
		return true;
	}

	TArray<TObjectPtr<UStaticMesh>> Meshes;
	if (ACompiledSection* Compiled = Cast<ACompiledSection>(Actor))
	{
		Meshes = Compiled->GetStaticMeshes();
	}
#if WITH_EDITOR
	else if (APreviewSection* Preview = Cast<APreviewSection>(Actor))
	{
		Meshes = Preview->GetMeshes();
	}
#endif

	const bool bHasAnyMesh = Algo::AnyOf(Meshes, [](const TObjectPtr<UStaticMesh>& Mesh) { return Mesh != nullptr; });
	if (!bHasAnyMesh)
	{
		UE_LOGF(LogPCGMegaMeshInterop, Verbose, "Section '%ls' has no static meshes.", *Actor->GetName());
		return true;
	}

	UPCGParamData* OutParamData = FPCGContext::NewObject_AnyThread<UPCGParamData>(InContext);
	FPCGMetadataAttribute<FSoftObjectPath>* Attribute = OutParamData->Metadata->CreateAttribute<FSoftObjectPath>(Settings->OutputAttributeName, FSoftObjectPath(), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false);

	if (!Attribute)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("AttributeCreateFailed", "Failed to create attribute '{0}' on output parameter data."), FText::FromName(Settings->OutputAttributeName)), InContext);
		return true;
	}

	for (const TObjectPtr<UStaticMesh>& Mesh : Meshes)
	{
		if (!Mesh)
		{
			continue;
		}

		const PCGMetadataEntryKey EntryKey = OutParamData->Metadata->AddEntry();
		Attribute->SetValue(EntryKey, FSoftObjectPath(Mesh));
	}

	FPCGTaggedData& Output = InContext->OutputData.TaggedData.Emplace_GetRef();
	Output.Data = OutParamData;
	Output.Pin = PCGPinConstants::DefaultOutputLabel;

	return true;
}

} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE
