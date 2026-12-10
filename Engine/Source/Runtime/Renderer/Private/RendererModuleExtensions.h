// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "ExtensionRegistry.h"
#include "RHIShaderPlatform.h"
#include "SceneData.h"
#include "Templates/UniquePtr.h"

class FRDGBuilder;
class FScene;
class FRendererModuleExtensions;

struct FRendererModulePhaseContext
{
	FRDGBuilder& GraphBuilder;
	/** The platform of the scope that opened the phase; global state has none of its own. */
	EShaderPlatform ShaderPlatform;
};

/**
 * Renderer-global counterpart of ISceneExtension: one instance per renderer. Created after RHI initialization and the
 * PostDefault module phase, before the first scene; destroyed at engine exit, possibly before scenes owned by rooted
 * objects are released. Must live in a module loaded by PostDefault. Every hook runs on the render thread.
 */
class IRendererModuleExtension
{
public:
	static bool ShouldCreateExtension()
	{
		return true;
	}

	explicit IRendererModuleExtension(SceneData::FLifetimeDomain& InLifetimeDomain)
		: LifetimeDomain(InLifetimeDomain)
	{
	}
	virtual ~IRendererModuleExtension() = default;

	/** Called once every extension exists, before the lifetime domain is finalized; the place to look up other renderer module extensions and register SceneData resources. */
	virtual void InitExtension(FRendererModuleExtensions& Extensions) {}

	/**
	 * Called at the opening of every outermost FRendererSceneDataScope. Must be cheap when there is nothing to do. Record
	 * GPU work on the builder; do not initialize render target resources that queue FDeferredUpdateResource updates,
	 * since a scene render has already flushed those when its scope opens.
	 */
	virtual void RunPhase(FRendererModulePhaseContext& Context) {}

	// FScene::Update hooks, in call order. The Post hooks run after the scene extension updater hook of the same step.

	/** Before lights and primitives are updated (the scene extensions' PreSceneUpdate runs after lights). */
	virtual void PreSceneUpdate(FScene& Scene, FRDGBuilder& GraphBuilder) {}

	/** Once the scene's lights are added and removed, after the scene extensions' PostLightsUpdate and before GPU-Scene's light setup reads the light proxies. */
	virtual void PostSceneLightsUpdate(FScene& Scene, FRDGBuilder& GraphBuilder) {}

	/** Once primitives are added and removed, right after the scene extensions' PostSceneUpdate; some update payloads, such as custom primitive data, are applied later. */
	virtual void PostSceneUpdate(FScene& Scene, FRDGBuilder& GraphBuilder) {}

	/** Right after the scene extensions' PostStaticMeshUpdate; the static mesh additions and cached mesh draw commands may still be in flight on tasks. */
	virtual void PostStaticMeshUpdate(FScene& Scene, FRDGBuilder& GraphBuilder) {}

	/** Once the GPU-Scene upload is recorded. */
	virtual void PostGPUSceneUpdate(FScene& Scene, FRDGBuilder& GraphBuilder) {}

	/** Called before destruction, outside any sync scope, in reverse registration order. */
	virtual void Shutdown() {}

protected:
	SceneData::FLifetimeDomain& LifetimeDomain;
};

using IRendererModuleExtensionFactory = TExtensionFactory<IRendererModuleExtension, SceneData::FLifetimeDomain&>;

class FRendererModuleExtensionRegistry : public TExtensionRegistry<IRendererModuleExtension, SceneData::FLifetimeDomain&>
{
public:
	RENDERER_API static FRendererModuleExtensionRegistry& Get();

	/** Registration happens at module load; a factory registered after CloseRegistration is never instanced. */
	RENDERER_API void Register(IRendererModuleExtensionFactory& Factory);

	/** Game thread, when the extensions are about to be created. */
	void CloseRegistration()
	{
		bRegistrationClosed = true;
	}

	bool IsRegistrationClosed() const
	{
		return bRegistrationClosed;
	}

private:
	bool bRegistrationClosed = false;
};

template<typename TDerivedExtension>
class TRendererModuleExtensionRegistration : public IRendererModuleExtensionFactory
{
public:
	TRendererModuleExtensionRegistration()
	{
		FRendererModuleExtensionRegistry::Get().Register(*this);
	}

	virtual IRendererModuleExtension* CreateInstance(SceneData::FLifetimeDomain& LifetimeDomain) override
	{
		if (!TDerivedExtension::ShouldCreateExtension())
		{
			return nullptr;
		}
		return new TDerivedExtension(LifetimeDomain);
	}
};

#define DECLARE_RENDERER_MODULE_EXTENSION(ModuleExport, ClassName) \
	DECLARE_EXTENSION_REGISTRATION(ModuleExport, ClassName, TRendererModuleExtensionRegistration)

#define IMPLEMENT_RENDERER_MODULE_EXTENSION(ClassName) \
	IMPLEMENT_EXTENSION_REGISTRATION(ClassName, TRendererModuleExtensionRegistration)

/** The live renderer module extensions and the lifetime domain their SceneData resources register in. */
class FRendererModuleExtensions : public TExtensionSet<IRendererModuleExtension>
{
public:
	static FRendererModuleExtensions& Get()
	{
		check(Instance != nullptr);
		return *Instance;
	}

	/** Null before creation and after destruction, and in processes that never create the extensions. */
	static FRendererModuleExtensions* GetPtr()
	{
		return Instance;
	}

	static void Create();
	static void Destroy();

	void RunResourcePhase(FRDGBuilder& GraphBuilder, EShaderPlatform ShaderPlatform);
	void PreSceneUpdate(FScene& Scene, FRDGBuilder& GraphBuilder);
	void PostSceneLightsUpdate(FScene& Scene, FRDGBuilder& GraphBuilder);
	void PostSceneUpdate(FScene& Scene, FRDGBuilder& GraphBuilder);
	void PostStaticMeshUpdate(FScene& Scene, FRDGBuilder& GraphBuilder);
	void PostGPUSceneUpdate(FScene& Scene, FRDGBuilder& GraphBuilder);

private:
	FRendererModuleExtensions();
	~FRendererModuleExtensions();

	TUniquePtr<SceneData::FLifetimeDomain> LifetimeDomain;

	static FRendererModuleExtensions* Instance;
};

/**
 * Global SceneData sync scope for renderer work. The outermost one runs the resource phase on the given builder, before
 * anything else records SceneData work in the scope. Declare it after the builder, like a bare FSyncScope.
 */
class FRendererSceneDataScope
{
public:
	FRendererSceneDataScope(FRDGBuilder& GraphBuilder, EShaderPlatform ShaderPlatform);
	UE_NONCOPYABLE(FRendererSceneDataScope);

private:
	bool bOutermost;
	SceneData::FSyncScope SyncScope;
};
