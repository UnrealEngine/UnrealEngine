// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StaticMeshNaniteData.h"

#include "Engine/StaticMesh.h"
#include "RenderUtils.h"
#include "UObject/Package.h"

FStaticMeshNaniteData::FStaticMeshNaniteData() = default;
FStaticMeshNaniteData::~FStaticMeshNaniteData() = default;

void FStaticMeshNaniteData::Serialize(FArchive& Ar, UStaticMesh* Owner, bool bCooked)
{
	Resources.Serialize(Ar, Owner, bCooked);
}

void FStaticMeshNaniteData::InitResources(const UStaticMesh* Owner)
{
	Resources.InitResources(Owner);
}

bool FStaticMeshNaniteData::ReleaseResources()
{
	return Resources.ReleaseResources();
}

bool FStaticMeshNaniteData::HasValidNaniteData() const
{
	return Resources.PageStreamingStates.Num() > 0;
}

bool FStaticMeshNaniteData::HasNaniteFallbackMesh(EShaderPlatform ShaderPlatform) const
{
	checkf(HasValidNaniteData(), TEXT("Should only call HasNaniteFallbackMesh(...) if HasValidNaniteData() returns true."));

#if WITH_EDITORONLY_DATA
	// fallback meshes are always available in editor
	// so here we emulate the value for the requested platform
	if (AreNaniteFallbackMeshesEnabledForPlatform(ShaderPlatform))
	{
		return true;
	}

	return bForceGenerateNaniteFallbackMesh;
#else
	return bHasNaniteFallbackMesh;
#endif
}

void FStaticMeshNaniteData::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) const
{
	GetNaniteResourcesSizeEx(Resources, CumulativeResourceSize);
}
