// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PVMeshLODSettings.h"

#include "PCGContext.h"

#include "DataTypes/PVMeshBuilderSettingsData.h"

#define LOCTEXT_NAMESPACE "PVMeshLODSettings"

UPVMeshLODSettings::UPVMeshLODSettings()
{
	LODSettings.LODs.SetNum(1);
}

#if WITH_EDITOR
FText UPVMeshLODSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Mesh LOD Settings");
}
#endif

FPCGDataTypeIdentifier UPVMeshLODSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoMeshLOD::AsId() };
}

FPCGElementPtr UPVMeshLODSettings::CreateElement() const
{
	return MakeShared<FPVMeshLODSettingsElement>();
}

bool FPVMeshLODSettingsElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVMeshLODSettingsElement::Execute);

	check(InContext);

	const UPVMeshLODSettings* Settings = InContext->GetInputSettings<UPVMeshLODSettings>();
	check(Settings);

	UPVMeshLODData* OutData = FPCGContext::NewObject_AnyThread<UPVMeshLODData>(InContext);
	OutData->Params = Settings->LODSettings;

	InContext->OutputData.TaggedData.Emplace(OutData);

	return true;
}

#undef LOCTEXT_NAMESPACE
