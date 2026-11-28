// Copyright Epic Games, Inc. All Rights Reserved.

#include "Interfaces/IPluginManager.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintTargetBackend.h"
#include "MeshPaintTextureGpuBackend.h"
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

		UE::MeshPaintingCore::RegisterBackendFactory(EMeshPaintStrokeTarget::MeshPaintTexture,
			[](const int32 InLODIndex, UE::MeshPaintingCore::FMeshPaintSession* InSession) -> TUniquePtr<IMeshPaintTargetBackend>
			{
				if (!UE::MeshPaintingGpu::CanRunGpuBackend())
				{
					return nullptr;
				}
				return MakeUnique<UE::MeshPaintingGpu::FTextureGpuBackend>(InSession);
			},
			[]() -> bool
			{
				return UE::MeshPaintingGpu::CanRunGpuBackend();
			});
	}

	virtual void ShutdownModule() override
	{
		UE::MeshPaintingCore::UnregisterBackendFactory(EMeshPaintStrokeTarget::MeshPaintTexture);
	}
};

IMPLEMENT_MODULE(FMeshPaintingGpuModule, MeshPaintingGpu)
