// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialOnDemandShaders.h"

#include "MaterialShaderType.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"
#include "Shader.h"

#include <atomic>

namespace UE::MaterialOnDemandShaders
{
	namespace Private
	{
		static std::atomic<IMaterialOnDemandShaderProvider* (*)()> GProviderGetter{ nullptr };
	}

	IMaterialOnDemandShaderProvider* GetProvider()
	{
		IMaterialOnDemandShaderProvider* (*Getter)() = Private::GProviderGetter.load(std::memory_order_acquire);
		return Getter ? Getter() : nullptr;
	}

	void SetProviderGetter(IMaterialOnDemandShaderProvider* (*InGetter)())
	{
		Private::GProviderGetter.store(InGetter, std::memory_order_release);
	}

#if WITH_EDITOR
	void RequestRecompileOfCookedShaders(const FMaterial& Material, const FVertexFactoryType* VertexFactoryType, const FMaterialShaders& Shaders)
	{
		if (const TOptional<FMaterialRecompileRequest> Request = MakeRecompileRequestForCookedShaders(Material, VertexFactoryType, Shaders))
		{
			if (IMaterialOnDemandShaderProvider* Provider = GetProvider())
			{
				Provider->RequestRecompile(Material, VertexFactoryType, Request->ShaderTypes);
			}
		}
	}

	TOptional<FMaterialRecompileRequest> MakeRecompileRequestForCookedShaders(const FMaterial& Material, const FVertexFactoryType* VertexFactoryType,
		const FMaterialShaders& Shaders)
	{
		if (!Shaders.ShaderMap)
		{
			return {};
		}
		const FMaterialShaderMap& ShaderMap = static_cast<const FMaterialShaderMap&>(*Shaders.ShaderMap);
		const bool bCookedShaderMap = ShaderMap.GetShaderMapId().IsCookedId();
		const FShaderMapResource* Resource = ShaderMap.GetResource();

		// Imported code is only ever cooked shaders': removing an imported shader removes all shaders with its code, and the code
		// (FMaterial::RemoveImportedShaders), so a compiled shader never shares it.
		FMaterialRecompileRequest Request{ FWeakObjectPtr(Material.GetMaterialInterface()), &Material, Material.GetShaderPlatform(), VertexFactoryType };
		bool bHasCookedShader = false;
		for (const FShader* Shader : Shaders.Shaders)
		{
			if (Shader)
			{
				// The shaders are compiled together, as their stages are.
				Request.ShaderTypes.Add(Shader->GetType(ShaderMap.GetPointerTable()));
				bHasCookedShader |= bCookedShaderMap || (Resource && Resource->IsImportedShader(Shader->GetResourceIndex()));
			}
		}
		if (!bHasCookedShader)
		{
			return {};
		}
		return Request;
	}
#endif
}
