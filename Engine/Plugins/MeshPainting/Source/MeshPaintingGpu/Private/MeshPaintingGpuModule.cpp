// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Interfaces/IPluginManager.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintTargetBackend.h"
#include "MeshPaintTextureGpuBackend.h"
#include "MeshPaintWorldChannelPreview.h"
#include "Misc/Paths.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"

class FMeshPaintingGpuModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		const FString PluginShaderDir = FPaths::Combine(IPluginManager::Get().FindPlugin(TEXT("MeshPainting"))->GetBaseDir(), TEXT("Shaders"));
		AddShaderSourceDirectoryMapping(TEXT("/Plugin/MeshPainting"), PluginShaderDir);

		const UE::MeshPaintingCore::FMeshPaintBackendFactory Factory = [](const EMeshPaintStrokeTarget InTarget, UE::MeshPaintingCore::FMeshPaintBackendParams const& InParams) -> TUniquePtr<IMeshPaintTargetBackend>
		{
			if (!UE::MeshPaintingGpu::CanRunGpuBackend())
			{
				return nullptr;
			}
			return MakeUnique<UE::MeshPaintingGpu::FTextureGpuBackend>(InTarget, InParams);
		};
		const TFunction<bool()> IsAvailable = []() -> bool
		{
			return UE::MeshPaintingGpu::CanRunGpuBackend();
		};
		UE::MeshPaintingCore::RegisterBackendFactory(EMeshPaintStrokeTarget::MeshPaintTexture, Factory, IsAvailable);
		UE::MeshPaintingCore::RegisterBackendFactory(EMeshPaintStrokeTarget::TextureAsset, Factory, IsAvailable);
		UE::MeshPaintingGpu::RegisterWorldChannelPreview();
	}

	virtual void ShutdownModule() override
	{
		UE::MeshPaintingCore::UnregisterBackendFactory(EMeshPaintStrokeTarget::MeshPaintTexture);
		UE::MeshPaintingCore::UnregisterBackendFactory(EMeshPaintStrokeTarget::TextureAsset);
		UE::MeshPaintingGpu::UnregisterWorldChannelPreview();
	}
};

IMPLEMENT_MODULE(FMeshPaintingGpuModule, MeshPaintingGpu)
