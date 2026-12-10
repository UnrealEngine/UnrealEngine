// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IShaderRuntimeModule.h"
#include "ShaderRuntimeRegistry.h"
#include "Modules/ModuleManager.h"

#if WITH_SHADER_RUNTIME_D3D
#include "D3D/ShaderRuntimeD3D.h"
#include "GPUReshape/LibCommon/ArenaAllocator.h"
#endif // WITH_SHADER_RUNTIME_D3D

class FShaderRuntimeModule : public IShaderRuntimeModule
{
public:
	FShaderRuntimeModule()
	{
	}

	virtual void StartupModule() override
	{
#if WITH_SHADER_RUNTIME_D3D
		FTransientPagePool::Startup();
		RuntimeD3D = MakeUnique<FShaderRuntimeD3D>();

		FShaderRuntimeRegistry& Registry = FShaderRuntimeRegistry::Get();
		Registry.Register(SP_PCD3D_SM6, RuntimeD3D.Get());
#endif // WITH_SHADER_RUNTIME_D3D
	}

	virtual void ShutdownModule() override
	{
#if WITH_SHADER_RUNTIME_D3D
		FShaderRuntimeRegistry& Registry = FShaderRuntimeRegistry::Get();
		Registry.Deregister(SP_PCD3D_SM6);
		FTransientPagePool::Shutdown();
#endif // WITH_SHADER_RUNTIME_D3D
	}

private:
#if WITH_SHADER_RUNTIME_D3D
	/** D3D runtime registered for SM6 */
	TUniquePtr<FShaderRuntimeD3D> RuntimeD3D;
#endif // WITH_SHADER_RUNTIME_D3D
};

IMPLEMENT_MODULE(FShaderRuntimeModule, ShaderRuntime);
