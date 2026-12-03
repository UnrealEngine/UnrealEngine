// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "CoreTypes.h"
#include "RHIDefinitions.h"
#include "RHIShaderPlatform.h"
#include "RenderTracing.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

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

	/** Options controlling what is done before/after the material is updated. */
	struct EOptions
	{
		enum Type
		{
			/** Reregister all components while updating the material. */
			ReregisterComponents = 0x1,
			/**
			 * Sync with the rendering thread. This is necessary when modifying a
			 * material exposed to the rendering thread. You may omit this flag if
			 * you have already flushed rendering commands.
			 */
			SyncWithRenderingThread = 0x02,
			/* Recreates only the render state for all components (mutually exclusive with ReregisterComponents) */
			RecreateRenderStates = 0x04,
			/** Skip recache of material instance permutations. Only safe to use if you know that no shader code or static switches are changing. */
			SkipRecacheStaticPermutations = 0x08,
			/**
			 * Skip updating static draw lists.
			 * Has no meaning if ReregisterComponents or RecreateRenderStates is set as it is already skipped.
			 * Only safe to use this if you know that no static draw lists could be using the material.
			*/
			SkipUpdateStaticDrawLists = 0x10,
			/** Default options: Recreate render state, sync with rendering thread. */
			Default = RecreateRenderStates | SyncWithRenderingThread,
		};
	};

	/** Initialization constructor. */
	explicit ENGINE_API FMaterialUpdateContext(uint32 Options = EOptions::Default, EShaderPlatform InShaderPlatform = GMaxRHIShaderPlatform);

	/** Destructor. */
	ENGINE_API ~FMaterialUpdateContext();

	/** Add a material that has been updated to the context. */
	ENGINE_API void AddMaterial(UMaterial* Material);

	/** Adds a material instance that has been updated to the context. */
	ENGINE_API void AddMaterialInstance(UMaterialInstance* Instance);

	/** Adds a material interface that has been updated to the context. */
	ENGINE_API void AddMaterialInterface(UMaterialInterface* Instance);

	inline const TSet<UMaterialInterface*>& GetUpdatedMaterials() const { return UpdatedMaterialInterfaces; }

#if UE_RENDER_TRACING_ENABLED
	/**
	 * Returns the trace ID of the most recently created traced update context which is still alive, or 0 if there's none or the caller isn't on the
	 * game thread.
	 */
	static ENGINE_API uint64 GetActiveTraceUpdateID();
#endif
};
