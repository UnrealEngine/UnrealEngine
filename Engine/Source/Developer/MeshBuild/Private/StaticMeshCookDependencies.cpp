// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The settings that the cooked render data of a static mesh depends on, recorded for incremental cooks.

#include "StaticMeshDerivedData.h"

#if WITH_EDITOR

#include "Cooker/CookDependency.h"
#include "Cooker/CookDependencyContext.h"
#include "Cooker/CookEvents.h"
#include "Engine/StaticMeshBuildEditorEvents.h"
#include "Engine/StaticMeshConsoleVariables.h"
#include "Engine/StaticMeshMinLODSettings.h"
#include "IndexBufferOptimization.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "MeshLODCookDecisions.h"
#include "PlatformInfo.h"
#include "RenderUtils.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/MemoryWriter.h"
#include "StaticMeshBuildDDCKey.h"
#include "StaticMeshBuildGlobals.h"
#include "StaticMeshEditorData.h"
#include "StaticMeshLODGroup.h"
#include "StaticMeshLODResources.h"
#include "StaticMeshRenderData.h"

namespace UE::StaticMesh::Private
{

// What a mesh uses. A setting that doesn't matter for a mesh with these properties isn't hashed, so a change of it doesn't recook the mesh.
struct FStaticMeshSettingsForCookArgs
{
	FString PlatformName;
	FName LODGroup;
	EStaticMeshLODStreaming LODStreaming = EStaticMeshLODStreaming::Default;
	bool bNaniteEnabled = false;
	bool bSupportRayTracing = false;
	bool bRayTracingProxyEnabled = false;
	bool bHasMinLOD = false;

	explicit FStaticMeshSettingsForCookArgs(const UStaticMesh& Mesh, const ITargetPlatform& TargetPlatform)
		: PlatformName(TargetPlatform.PlatformName())
		, LODGroup(Mesh.GetLODGroup())
		, LODStreaming(Mesh.GetPartial<FStaticMeshEditorData>().GetLODStreaming())
		, bNaniteEnabled(Mesh.GetNaniteSettings().bEnabled)
		, bSupportRayTracing(Mesh.bSupportRayTracing)
		, bRayTracingProxyEnabled(Mesh.GetRayTracingProxySettings().bEnabled)
		, bHasMinLOD(Mesh.GetMinLOD().Default != 0 || !Mesh.GetMinLOD().PerPlatform.IsEmpty()
			|| Mesh.GetQualityLevelMinLOD().Default != 0 || !Mesh.GetQualityLevelMinLOD().PerQuality.IsEmpty())
	{
	}

	// Reads what Write wrote, after the version
	explicit FStaticMeshSettingsForCookArgs(FCbFieldViewIterator& Args)
		: PlatformName((Args++).AsString())
		, LODGroup(FString((Args++).AsString()))
		, LODStreaming(static_cast<EStaticMeshLODStreaming>((Args++).AsInt32()))
		, bNaniteEnabled((Args++).AsBool())
		, bSupportRayTracing((Args++).AsBool())
		, bRayTracingProxyEnabled((Args++).AsBool())
		, bHasMinLOD((Args++).AsBool())
	{
	}

	void Write(FCbWriter& Writer) const
	{
		Writer << PlatformName;
		Writer << LODGroup.ToString();
		Writer << static_cast<int32>(LODStreaming);
		Writer << bNaniteEnabled;
		Writer << bSupportRayTracing;
		Writer << bRayTracingProxyEnabled;
		Writer << bHasMinLOD;
	}
};

// May run on a worker thread, so nothing here can load a module.
void HashStaticMeshSettingsForCook(FCbFieldViewIterator ArgField, UE::Cook::FCookDependencyContext& Context)
{
	const int32 Version = (ArgField++).AsInt32();
	if (Version != StaticMeshSettingsForCookVersion)
	{
		Context.LogError(FString::Printf(TEXT("Unsupported version %d."), Version));
		return;
	}
	const FStaticMeshSettingsForCookArgs Mesh(ArgField);
	ITargetPlatformManagerModule& PlatformManager = GetTargetPlatformManagerRef();
	const ITargetPlatform* TargetPlatform = PlatformManager.FindTargetPlatform(Mesh.PlatformName);
	if (!TargetPlatform)
	{
		Context.LogError(FString::Printf(TEXT("Target platform %s is not available."), *Mesh.PlatformName));
		return;
	}

	TArray<uint8, TInlineAllocator<256>> Bytes;
	const auto Add = [&Bytes](int32 Value) { Bytes.Append(reinterpret_cast<const uint8*>(&Value), sizeof(Value)); };

	// Nanite and ray tracing
	const bool bNanite = Mesh.bNaniteEnabled || GetDefault<UStaticMesh>()->IsNaniteForceEnabled();
	const bool bUsesRayTracing = UStaticMesh::DoesTargetPlatformUseRayTracing(TargetPlatform);
	// Only the Nanite build makes a proxy with LODs of its own
	const bool bHasRayTracingProxy = bNanite && Mesh.bSupportRayTracing && bUsesRayTracing && CVarStaticMeshRayTracingProxies.GetValueOnAnyThread()
		&& (Mesh.bRayTracingProxyEnabled || ShouldGenerateRayTracingProxiesByDefault());
	Add(bNanite);
	Add(bNanite && DoesTargetPlatformSupportNanite(TargetPlatform));
	Add(bUsesRayTracing);
	Add(bHasRayTracingProxy);
	Add(bHasRayTracingProxy ? CVarStaticMeshRayTracingProxiesLOD1MaxNumOfTriangles.GetValueOnAnyThread() : 0); // Every value is a valid limit

	// Data that the save strips. Engine's HashStaticMeshEngineSettingsForCook has the settings of its build.
	Add(FStaticMeshRenderData::KeepsCardRepresentationData(TargetPlatform));
	Add(FStaticMeshRenderData::KeepsDistanceFieldData(TargetPlatform));

	// Index buffers
	Add(UE::MeshBuild::GetTriangleOrderOptimization());
	Add(FStaticMeshLODResources::AreDepthOnlyIndexBuffersEnabled());
	Add(FStaticMeshLODResources::AreReversedIndexBuffersEnabled());

	// Minimum LOD. Meshes without one still cook the mobile minimum LOD when the project keeps it.
	const bool bStripBelowMinLOD = CVarStripMinLodDataDuringCooking.GetValueOnAnyThread() != 0;
	Add(UE::MeshBuild::ShouldCookMobileMinLOD(TargetPlatform->GetPlatformInfo().PlatformGroupName, bStripBelowMinLOD,
		CVarStaticMeshKeepMobileMinLODSettingOnDesktop.GetValueOnAnyThread() != 0));
	Add(Mesh.bHasMinLOD && bStripBelowMinLOD);
	Add(Mesh.bHasMinLOD && FStaticMeshMinLODSettings::UsePerQualityLevel());

	// LOD group
	const FStaticMeshLODGroup& LODGroup = TargetPlatform->GetStaticMeshLODSettings().GetLODGroup(Mesh.LODGroup);
	const bool bStreamsLODs = FStaticMeshEditorData::IsLODStreamingEnabled(TargetPlatform, Mesh.LODStreaming, Mesh.LODGroup);
	Add(bStreamsLODs ? LODGroup.GetDefaultMaxNumStreamedLODs() : INDEX_NONE);
	Add(bStreamsLODs ? LODGroup.GetDefaultMaxNumOptionalLODs() : INDEX_NONE);

	TArray<uint8> GroupBytes;
	FMemoryWriter GroupWriter(GroupBytes, /*bIsPersistent=*/ true);
	LODGroup.SerializeSettingsTweaksForCook(GroupWriter);

	// The group of the running platform decides whether an LOD counts as reduced, for every platform (FStaticMeshEditorData::IsReductionActive)
	const ITargetPlatform* RunningPlatform = PlatformManager.GetRunningTargetPlatform();
	// The platforms of one operating system share their groups
	if (RunningPlatform && &RunningPlatform->GetStaticMeshLODSettings() != &TargetPlatform->GetStaticMeshLODSettings())
	{
		RunningPlatform->GetStaticMeshLODSettings().GetLODGroup(Mesh.LODGroup).SerializeSettingsTweaksForCook(GroupWriter);
	}

	// Loading a mesh sets its LODs from the same group when the project asks for it (FStaticMeshEditorData::SetLODGroup)
	if (GUpdateMeshLODGroupSettingsAtLoad && Mesh.LODGroup != NAME_None && RunningPlatform)
	{
		const FStaticMeshLODGroup& RunningGroup = RunningPlatform->GetStaticMeshLODSettings().GetLODGroup(Mesh.LODGroup);
		Add(RunningGroup.GetDefaultLightMapResolution());
		for (int32 LODIndex = 0; LODIndex < RunningGroup.GetDefaultNumLODs(); ++LODIndex)
		{
			FMeshReductionSettings Settings = RunningGroup.GetDefaultSettings(LODIndex);
			UE::MeshBuild::SerializeReductionSettingsForDDC(GroupWriter, Settings);
		}
	}

	Context.Update(Bytes.GetData(), Bytes.Num());
	Context.Update(GroupBytes.GetData(), GroupBytes.Num());
}

UE_COOK_DEPENDENCY_FUNCTION(HashStaticMeshSettingsForCook, HashStaticMeshSettingsForCook);

} // namespace UE::StaticMesh::Private

void FStaticMeshDerivedData::OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext)
{
	using namespace UE::StaticMesh::Private;

	if (CookEvent == UE::Cook::ECookEvent::PlatformCookDependencies && CookContext.IsCooking())
	{
		// The cooker doesn't track console variables, nor config values that the process keeps after it read them once
		FCbWriter Writer;
		Writer << StaticMeshSettingsForCookVersion;
		FStaticMeshSettingsForCookArgs(GetOwner(), *CookContext.GetTargetPlatform()).Write(Writer);
		CookContext.AddLoadBuildDependency(UE::Cook::FCookDependency::Function(
			UE_COOK_DEPENDENCY_FUNCTION_CALL(HashStaticMeshSettingsForCook), Writer.Save()));
	}
}

#endif // WITH_EDITOR
