// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"

// TODO: Remove these dependencies when removing the deprecated functions below
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"

struct FStaticMeshSection;
class FStaticMeshSectionArray;

enum class EMeshBuilderDDCKeyFlags : uint8
{
	None              = 0,
	Skeletal          = 1 << 0,	// Mesh is skeletal rather than static.
	// Inverted on purpose: omitting this flag appends the ray tracing BVH key suffix (always safe),
	// so a caller can never silently collide DDC keys. Only the static mesh key path, which knows
	// when no proxy will be built, sets it to drop the suffix and share DDC across meshes.
	NoRayTracingProxy = 1 << 1,
};
ENUM_CLASS_FLAGS(EMeshBuilderDDCKeyFlags);

class IMeshBuilderModule : public IModuleInterface
{
public:
	static inline IMeshBuilderModule& GetForPlatform(const ITargetPlatform* TargetPlatform)
	{
		check(TargetPlatform);
		return FModuleManager::LoadModuleChecked<IMeshBuilderModule>(TargetPlatform->GetMeshBuilderModuleName());
	}

	static inline IMeshBuilderModule& GetForRunningPlatform()
	{
		const ITargetPlatform* TargetPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
		return GetForPlatform(TargetPlatform);
	}

	virtual void AppendToDDCKey(FString& DDCKey, EMeshBuilderDDCKeyFlags Flags) { }

	UE_DEPRECATED(6.0, "Use the EMeshBuilderDDCKeyFlags overload of AppendToDDCKey instead.")
	virtual void AppendToDDCKey(FString& DDCKey, bool bSkeletal) final
	{
		AppendToDDCKey(DDCKey, bSkeletal ? EMeshBuilderDDCKeyFlags::Skeletal : EMeshBuilderDDCKeyFlags::None);
	}

	virtual bool BuildMesh(class FStaticMeshRenderData& OutRenderData, const struct FStaticMeshBuildParameters& BuildParameters) = 0;

	UE_DEPRECATED(5.5, "Use FStaticMeshBuildParameters instead.")
	virtual bool BuildMesh(class FStaticMeshRenderData& OutRenderData, class UObject* Mesh, const class FStaticMeshLODGroup& LODGroup, bool bAllowNanite) final
	{
		if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(Mesh))
		{
			return BuildMesh(OutRenderData, FStaticMeshBuildParameters(StaticMesh, nullptr, LODGroup));
		}
		return false;
	}

	virtual bool BuildMeshVertexPositions(class UObject* StaticMesh, TArray<uint32>& Indices, TArray<FVector3f>& Vertices, FStaticMeshSectionArray& Sections) = 0;

	UE_DEPRECATED(5.6, "Use the overload that takes an FSkeletalMeshRenderData instead.")
	virtual bool BuildSkeletalMesh(const struct FSkeletalMeshBuildParameters& SkeletalMeshBuildParameters) final
	{
		FSkeletalMeshRenderData* RenderData = SkeletalMeshBuildParameters.SkeletalMesh->GetResourceForRendering();
		check(RenderData != nullptr);
		return BuildSkeletalMesh(*RenderData, SkeletalMeshBuildParameters);
	}
	
	virtual bool BuildSkeletalMesh(class FSkeletalMeshRenderData& OutRenderData, const struct FSkeletalMeshBuildParameters& SkeletalMeshBuildParameters) = 0;

	virtual void PostBuildSkeletalMesh(class FSkeletalMeshRenderData* SkeletalMeshRenderData, class USkinnedAsset* SkinnedAsset) { }
};
