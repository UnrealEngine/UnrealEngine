// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionModule.h"
#include "Serialization/CustomVersion.h"

#if UE_ENABLE_DEBUG_DRAWING
#include "Debug/MeshPartitionUVProbe.h"
#include "Misc/App.h"
#endif

#define LOCTEXT_NAMESPACE "FMeshPartitionModule"

DEFINE_LOG_CATEGORY(LogMegaMesh);

namespace UE::MeshPartition
{

FMeshPartitionModule::FMeshPartitionModule() = default;
FMeshPartitionModule::~FMeshPartitionModule() = default;

void FMeshPartitionModule::StartupModule()
{
#if UE_ENABLE_DEBUG_DRAWING
	if (!IsRunningCommandlet() && FApp::CanEverRender())
	{
		UVProbe = MakeUnique<FMeshPartitionUVProbe>();
	}
#endif
}

void FMeshPartitionModule::ShutdownModule()
{
#if UE_ENABLE_DEBUG_DRAWING
	UVProbe.Reset();
#endif
}

const FGuid MeshPartition::FCustomVersion::GUID(0xAD5A87A3, 0xC33E459C, 0x98FA61D1, 0x4C0D39E4);
FCustomVersionRegistration GRegisterMegaMeshCustomVersion(MeshPartition::FCustomVersion::GUID, MeshPartition::FCustomVersion::LatestVersion, TEXT("MegaMeshVer"));

IMPLEMENT_MODULE(FMeshPartitionModule, MeshPartition)

} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE
