// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "StateStream/VolumetricCloudStateStream.h"

class FMaterialRenderProxy;

/** The renderer's volumetric cloud, built from its entity's components. Its settings are the parameters component's members. */
class FVolumetricCloudSceneProxy : public UE::StateStream::VolumetricCloud::FParametersComponent
{
public:
	FVolumetricCloudSceneProxy(const UE::StateStream::VolumetricCloud::FParametersComponent& InParameters, FMaterialRenderProxy* InMaterialProxy)
		: FParametersComponent(InParameters)
		, CloudVolumeMaterialRenderProxy(InMaterialProxy)
	{
	}

	void SetParameters(const UE::StateStream::VolumetricCloud::FParametersComponent& InParameters)
	{
		static_cast<FParametersComponent&>(*this) = InParameters;
	}

	void SetMaterial(FMaterialRenderProxy* InMaterialProxy)
	{
		CloudVolumeMaterialRenderProxy = InMaterialProxy;
	}

	FMaterialRenderProxy* GetCloudVolumeMaterialRenderProxy() const { return CloudVolumeMaterialRenderProxy; }

private:
	/** Null when the component has no material. UVolumetricCloudComponent::SceneProxyMaterial keeps its material alive. */
	FMaterialRenderProxy* CloudVolumeMaterialRenderProxy = nullptr;
};
