// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PVMeshBuilderMeshDetailSettings.h"

#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "ProceduralVegetationModule.h"
#include "PVCustomVersion.h"

#include "DataTypes/PVMeshBuilderSettingsData.h"

#define LOCTEXT_NAMESPACE "PVMeshBuilderMeshDetailSettings"

UPVMeshBuilderMeshDetailSettings::UPVMeshBuilderMeshDetailSettings()
{
#if WITH_EDITOR
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		bExposeToLibrary = false;
	}
#endif
}

#if WITH_EDITOR
FText UPVMeshBuilderMeshDetailSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "[DEPRECATED] Mesh Builder Mesh Detail Settings");
}

FText UPVMeshBuilderMeshDetailSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"DEPRECATED: Drives the Mesh Builder with a single level of detail. "
		"Use Mesh LOD Settings instead, which carries the same parameters once per LOD.");
}

void UPVMeshBuilderMeshDetailSettings::PostLoad()
{
	Super::PostLoad();

	if (Params.SkeletonResolution_DEPRECATED != PV::Mesher::DefaultSkeletonResolution)
	{
		UE_LOGF(LogProceduralVegetation, Warning,
			"Mesh Detail node '%ls' carries a Skeletal Resolution of %i, which is now a shared Mesh Builder setting because "
			"subdivision runs once for the whole LOD chain. It drives the connected Mesh Builder until this graph is saved "
			"again, after which it is lost: set Skeletal Resolution to %i on the Mesh Builder.",
			*GetPathName(), Params.SkeletonResolution_DEPRECATED, Params.SkeletonResolution_DEPRECATED);
	}
}

void UPVMeshBuilderMeshDetailSettings::ApplyDeprecationBeforeUpdatePins(UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InInputPins,
	TArray<TObjectPtr<UPCGPin>>& InOutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InInputPins, InOutputPins);

	if (UserDataVersion >= FPVCustomVersion::MesherLODArray)
	{
		return;
	}

	bHadOutputEdgesBeforeRetarget = InOutputPins.ContainsByPredicate(
		[](const TObjectPtr<UPCGPin>& InPin) { return InPin && InPin->IsConnected(); });
}

void UPVMeshBuilderMeshDetailSettings::ApplyDeprecation(UPCGNode* InOutNode)
{
	const bool bHadEdges = bHadOutputEdgesBeforeRetarget;
	bHadOutputEdgesBeforeRetarget = false;

	if (bHadEdges && UserDataVersion < FPVCustomVersion::MesherLODArray
		&& InOutNode->GetFirstConnectedOutputPin() == nullptr)
	{
		UE_LOGF(LogProceduralVegetation, Error,
			"Mesh Detail node '%ls' lost its Mesh Builder connection while migrating to per-LOD parameters. Its parameters are unchanged; "
			"reconnect it to the Mesh Builder's LODs pin, or replace it with a Mesh LOD Settings node.",
			*InOutNode->GetPathName());
	}

	Super::ApplyDeprecation(InOutNode);
}
#endif

FPCGDataTypeIdentifier UPVMeshBuilderMeshDetailSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoMeshLOD::AsId() };
}

FPCGElementPtr UPVMeshBuilderMeshDetailSettings::CreateElement() const
{
	return MakeShared<FPVMeshBuilderMeshDetailSettingsElement>();
}

bool FPVMeshBuilderMeshDetailSettingsElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVMeshBuilderMeshDetailSettingsElement::Execute);

	check(InContext);

	const UPVMeshBuilderMeshDetailSettings* Settings = InContext->GetInputSettings<UPVMeshBuilderMeshDetailSettings>();
	check(Settings);

	UPVMeshLODData* OutData = FPCGContext::NewObject_AnyThread<UPVMeshLODData>(InContext);
	OutData->Params.SkeletonResolution = Settings->Params.SkeletonResolution_DEPRECATED;
	OutData->Params.LODs.Emplace_GetRef().MeshDetails = Settings->Params;

	InContext->OutputData.TaggedData.Emplace(OutData);

	return true;
}

#undef LOCTEXT_NAMESPACE
