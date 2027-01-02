// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StaticMeshBuild/StaticMeshBuildEvents.h"

#if WITH_EDITOR

#include "Cooker/CookDependency.h"
#include "Cooker/CookDependencyContext.h"
#include "Cooker/CookEvents.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshBuildEditorEvents.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "Rendering/NaniteResources.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "StaticMeshEngineData.h"
#include "StaticMeshRenderData.h"

namespace UE::StaticMesh::Private
{

// The settings that only Engine can read: the build of distance fields and cards, optional Nanite pages, and collision. MeshBuild's
// HashStaticMeshSettingsForCook has the others. May run on a worker thread, so nothing here can load a module.
void HashStaticMeshEngineSettingsForCook(FCbFieldViewIterator ArgField, UE::Cook::FCookDependencyContext& Context)
{
	const int32 Version = (ArgField++).AsInt32();
	if (Version != StaticMeshSettingsForCookVersion)
	{
		Context.LogError(FString::Printf(TEXT("Unsupported version %d."), Version));
		return;
	}
	const FString PlatformName((ArgField++).AsString());
	const bool bMeshGeneratesDistanceField = (ArgField++).AsBool();
	const int32 BodyTraceFlag = (ArgField++).AsInt32();
	const ITargetPlatform* TargetPlatform = GetTargetPlatformManagerRef().FindTargetPlatform(PlatformName);
	if (!TargetPlatform)
	{
		Context.LogError(FString::Printf(TEXT("Target platform %s is not available."), *PlatformName));
		return;
	}

	const TConsoleVariableData<int32>* CVarDistanceFields = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.GenerateMeshDistanceFields"));
	const TConsoleVariableData<int32>* CVarCards = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.MeshCardRepresentation"));

	const bool bCooksCards = FStaticMeshRenderData::KeepsCardRepresentationData(TargetPlatform) && CVarCards->GetValueOnAnyThread() != 0;
	const bool bKeepsDistanceField = FStaticMeshRenderData::KeepsDistanceFieldData(TargetPlatform);
	const UPhysicsSettings& Physics = *UPhysicsSettings::Get();
	const int32 TraceFlag = BodyTraceFlag == CTF_UseDefault ? static_cast<int32>(Physics.DefaultShapeComplexity) : BodyTraceFlag;
	const int32 Settings[] =
	{
		// The cards are built from the distance field when there is one
		(bCooksCards || bKeepsDistanceField) && (bMeshGeneratesDistanceField || CVarDistanceFields->GetValueOnAnyThread(true) != 0),
		bCooksCards,
		// Meshes without Nanite data have the flags of its bulk data as well
		Nanite::ShouldCookStreamablePagesAsOptional(TargetPlatform),
		TraceFlag,
		// Only the triangles of the collision have UVs
		BodyTraceFlag != INDEX_NONE && TraceFlag != CTF_UseSimpleAsComplex && Physics.bSupportUVFromHitResults,
	};
	Context.Update(Settings, sizeof(Settings));
}

UE_COOK_DEPENDENCY_FUNCTION(HashStaticMeshEngineSettingsForCook, HashStaticMeshEngineSettingsForCook);

} // namespace UE::StaticMesh::Private

void FStaticMeshBuildEvents::RecordPlatformCookDependencies(UE::Cook::FCookEventContext& CookContext)
{
	using namespace UE::StaticMesh::Private;

	const UBodySetup* BodySetup = GetOwner().GetPartial<FStaticMeshEngineData>().GetBodySetup();
	FCbWriter Writer;
	Writer << StaticMeshSettingsForCookVersion;
	Writer << CookContext.GetTargetPlatform()->PlatformName();
	Writer << bool(GetOwner().bGenerateMeshDistanceField);
	Writer << (BodySetup ? static_cast<int32>(BodySetup->CollisionTraceFlag) : INDEX_NONE);
	CookContext.AddLoadBuildDependency(UE::Cook::FCookDependency::Function(
		UE_COOK_DEPENDENCY_FUNCTION_CALL(HashStaticMeshEngineSettingsForCook), Writer.Save()));
}

#endif // WITH_EDITOR
