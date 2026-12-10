// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "CoreTypes.h"
#include "Materials/MaterialUpdateOptions.h"
#include "RHIDefinitions.h"
#include "RHIShaderPlatform.h"
#include "RenderTracing.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

#define UE_API ENGINE_API

class FGlobalComponentRecreateRenderStateContext;
class FGlobalComponentReregisterContext;
class UMaterial;
class UMaterialInstance;
class UMaterialInterface;

/**
 * This class takes care of all of the details you need to worry about when modifying a UMaterial
 * on the main thread. This class should *always* be used when doing so!
 */
class FMaterialUpdateContext
{
#if UE_RENDER_TRACING_ENABLED
	/**
	 * Traces the update and attributes the uniform buffer recreations requested while it's active. Must be declared before the component contexts,
	 * so that it's destroyed after them and the render state recreation they do on destruction is traced as part of the update.
	 */
	class FTraceScope
	{
	public:
		explicit FTraceScope(uint32 Options);
		~FTraceScope();
		UE_NONCOPYABLE(FTraceScope);

		uint64 UpdateID = 0;
		/** RenderTracing::EMaterialUpdateRefreshMode. */
		uint8 RefreshMode = 0;
		bool bProcessed = false;
	};

	FTraceScope TraceScope;
#endif

	/** UMaterial parents of any UMaterialInterfaces updated within this context. */
	TSet<UMaterial*> UpdatedMaterials;
	/** Materials updated within this context. */
	TSet<UMaterialInterface*> UpdatedMaterialInterfaces;
	/** Active global component reregister context, if any. */
	TUniquePtr<FGlobalComponentReregisterContext> ComponentReregisterContext;
	/** Active global component render state recreation context, if any. */
	TUniquePtr<FGlobalComponentRecreateRenderStateContext> ComponentRecreateRenderStateContext;
	/** The shader platform that was being processed - can control if we need to update components */
	EShaderPlatform ShaderPlatform;
	/** True if the SyncWithRenderingThread option was specified. */
	bool bSyncWithRenderingThread;
	/** True if the SkipRecacheStaticPermutations option was specified. */
	bool bSkipRecacheStaticPermutations;
	/** True if the SkipUpdateStaticDrawLists option was specified. */
	bool bSkipUpdateStaticDrawLists;

public:

	using EOptions = EMaterialUpdateOptions;

	/** Initialization constructor. */
	explicit UE_API FMaterialUpdateContext(uint32 Options = EOptions::Default, EShaderPlatform InShaderPlatform = GMaxRHIShaderPlatform);

	/** Destructor. */
	UE_API ~FMaterialUpdateContext();

	/** Add a material that has been updated to the context. */
	UE_API void AddMaterial(UMaterial* Material);

	/** Adds a material instance that has been updated to the context. */
	UE_API void AddMaterialInstance(UMaterialInstance* Instance);

	/** Adds a material interface that has been updated to the context. */
	UE_API void AddMaterialInterface(UMaterialInterface* Instance);

	inline const TSet<UMaterialInterface*>& GetUpdatedMaterials() const { return UpdatedMaterialInterfaces; }

#if UE_RENDER_TRACING_ENABLED
	/**
	 * Returns the trace ID of the most recently created traced update context which is still alive, or 0 if there's none or the caller isn't on the
	 * game thread.
	 */
	static UE_API uint64 GetActiveTraceUpdateID();
#endif
};

#undef UE_API
