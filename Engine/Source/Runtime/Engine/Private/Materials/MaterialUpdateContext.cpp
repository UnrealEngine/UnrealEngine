// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialUpdateContext.h"

#include "ComponentRecreateRenderStateContext.h"
#include "ComponentReregisterContext.h"
#include "Cooker/CookDependency.h"
#include "EngineModule.h"
#include "MaterialShared.h"
#include "MaterialTracing.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/PackageAccessTracking.h"
#include "RendererInterface.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "UObject/UObjectIterator.h"

FMaterialUpdateContext::FMaterialUpdateContext(uint32 Options, EShaderPlatform InShaderPlatform)
#if UE_RENDER_TRACING_ENABLED
	: TraceScope(Options)
#endif
{
	bool bReregisterComponents = (Options & EOptions::ReregisterComponents) != 0;
	bool bRecreateRenderStates = ((Options & EOptions::RecreateRenderStates) != 0) && FApp::CanEverRender();

	bSyncWithRenderingThread = (Options & EOptions::SyncWithRenderingThread) != 0;
	bSkipRecacheStaticPermutations = (Options & EOptions::SkipRecacheStaticPermutations) != 0;
	bSkipUpdateStaticDrawLists = (Options & EOptions::SkipUpdateStaticDrawLists) != 0;

	if (bReregisterComponents)
	{
		ComponentReregisterContext = MakeUnique<FGlobalComponentReregisterContext>();
	}
	else if (bRecreateRenderStates)
	{
		ComponentRecreateRenderStateContext = MakeUnique<FGlobalComponentRecreateRenderStateContext>();
	}

#if UE_RENDER_TRACING_ENABLED
	// Set here rather than in the destructor because the component contexts recreate the render state even if the destructor returns early.
	if (ComponentReregisterContext)
	{
		TraceScope.RefreshMode = static_cast<uint8>(RenderTracing::EMaterialUpdateRefreshMode::ReregisterComponents);
	}
	else if (ComponentRecreateRenderStateContext)
	{
		TraceScope.RefreshMode = static_cast<uint8>(RenderTracing::EMaterialUpdateRefreshMode::RecreateRenderStates);
	}
#endif

	if (bSyncWithRenderingThread)
	{
		FlushRenderingCommands();
	}
	ShaderPlatform = InShaderPlatform;
}

void FMaterialUpdateContext::AddMaterial(UMaterial* Material)
{
	UpdatedMaterials.Add(Material);
	UpdatedMaterialInterfaces.Add(Material);
}

void FMaterialUpdateContext::AddMaterialInstance(UMaterialInstance* Instance)
{
	UpdatedMaterials.Add(Instance->GetMaterial());
	UpdatedMaterialInterfaces.Add(Instance);
}

void FMaterialUpdateContext::AddMaterialInterface(UMaterialInterface* Interface)
{
	UpdatedMaterials.Add(Interface->GetMaterial());
	UpdatedMaterialInterfaces.Add(Interface);
}

FMaterialUpdateContext::~FMaterialUpdateContext()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialUpdateContext::~FMaterialUpdateContext);

	double StartTime = FPlatformTime::Seconds();
	bool bProcess = false;

	// if the shader platform that was processed is not the currently rendering shader platform,
	// there's no reason to update all of the runtime components
	UMaterialInterface::IterateOverActiveFeatureLevels([&](ERHIFeatureLevel::Type InFeatureLevel)
	{
		if (ShaderPlatform == GShaderPlatformForFeatureLevel[InFeatureLevel])
		{
			bProcess = true;
		}
	});

	if (!bProcess)
	{
		return;
	}

	IF_RENDER_TRACING_ENABLED(TraceScope.bProcessed = true);

	UE::RenderCommandPipe::FSyncScope SyncScope;

	// Flush rendering commands even though we already did so in the constructor.
	// Anything may have happened since the constructor has run. The flush is
	// done once here to avoid calling it once per static permutation we update.
	if (bSyncWithRenderingThread)
	{
		FlushRenderingCommands();
	}

	TArray<const FMaterial*> MaterialResourcesToUpdate;
	TArray<UMaterialInstance*> InstancesToUpdate;

	const bool bUpdateStaticDrawLists = !bSkipUpdateStaticDrawLists && !ComponentReregisterContext && !ComponentRecreateRenderStateContext && FApp::CanEverRender();

	// If static draw lists must be updated, gather material resources from all updated materials.
	if (bUpdateStaticDrawLists)
	{
		for (TSet<UMaterial*>::TConstIterator It(UpdatedMaterials); It; ++It)
		{
			UMaterial* Material = *It;
			MaterialResourcesToUpdate.Append(Material->MaterialResources);
		}

		IF_RENDER_TRACING_ENABLED(TraceScope.RefreshMode = static_cast<uint8>(RenderTracing::EMaterialUpdateRefreshMode::StaticDrawLists));
	}

	// Which instances are resident depends on load history; each declares its inputs in UMaterialInstance::OnCookEvent.
	UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();

#if UE_RENDER_TRACING_ENABLED
	// The materials updated by the context. In StaticDrawLists mode they also select the primitives whose cached draw commands are rebuilt. The
	// static permutation resources added by UpdateInstance() below aren't traced because they never widen that selection: the dependencies of an
	// instance always include its base material.
	if (TraceScope.UpdateID != 0)
	{
		for (const UMaterial* Material : UpdatedMaterials)
		{
			for (const FMaterialResource* MaterialResource : Material->MaterialResources)
			{
				if (MaterialResource)
				{
					RenderTracing::MaterialUpdateMaterial(TraceScope.UpdateID, *MaterialResource);
				}
			}
		}
	}
#endif

	// Go through all loaded material instances and recompile their static permutation resources if needed
	// This is necessary since the parent UMaterial stores information about how it should be rendered, (eg bUsesDistortion)
	// but the child can have its own shader map which may not contain all the shaders that the parent's settings indicate that it should.
	for (TObjectIterator<UMaterialInstance> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
	{
		UMaterialInstance* CurrentMaterialInstance = *It;
		UMaterial* BaseMaterial = CurrentMaterialInstance->GetMaterial();

		if (UpdatedMaterials.Contains(BaseMaterial))
		{
			// Check to see if this instance is dependent on any of the material interfaces we directly updated.
			for (auto InterfaceIt = UpdatedMaterialInterfaces.CreateConstIterator(); InterfaceIt; ++InterfaceIt)
			{
				if (CurrentMaterialInstance->IsDependent(*InterfaceIt))
				{
					InstancesToUpdate.Add(CurrentMaterialInstance);
					break;
				}
			}
		}
	}

	// Material instances that use this base material must have their uniform expressions recached
	// However, some material instances that use this base material may also depend on another MI with static parameters
	// So we must traverse upwards and ensure all parent instances that need updating are recached first.
	int32 NumInstancesWithStaticPermutations = 0;

	TFunction<void(UMaterialInstance* MI)> UpdateInstance = [&](UMaterialInstance* MI)
	{
		if (MI->Parent && InstancesToUpdate.Contains(MI->Parent))
		{
			if (UMaterialInstance* ParentInst = Cast<UMaterialInstance>(MI->Parent))
			{
				UpdateInstance(ParentInst);
			}
		}

#if WITH_EDITOR
		MI->UpdateCachedData();
#endif
		MI->RecacheUniformExpressions(true);
		if (!bSkipRecacheStaticPermutations)
		{
			MI->InitStaticPermutation(EMaterialShaderPrecompileMode::None);//bHasStaticPermutation can change.
		}
		if (MI->bHasStaticPermutationResource)
		{
			NumInstancesWithStaticPermutations++;
			// Collect FMaterial's that have been recompiled
			if (bUpdateStaticDrawLists)
			{
				MaterialResourcesToUpdate.Append(MI->StaticPermutationMaterialResources);
			}
		}

		IF_RENDER_TRACING_ENABLED(RenderTracing::MaterialUpdateInstanceRecached(TraceScope.UpdateID, *MI));

		InstancesToUpdate.Remove(MI);
	};

	while (InstancesToUpdate.Num() > 0)
	{
		UpdateInstance(InstancesToUpdate.Last());
	}

	for (FSceneInterface* Scene : GetRendererModule().GetAllocatedScenes())
	{
		ENQUEUE_RENDER_COMMAND(ReloadNaniteFixedFunctionBins)(
		[Scene](FRHICommandListImmediate& RHICmdList) mutable
		{
			Scene->ReloadNaniteFixedFunctionBins();
		});
	}

	if (bUpdateStaticDrawLists)
	{
		// Update static draw lists affected by any FMaterials that were recompiled
		// This is only needed if we aren't reregistering components which is not always
		// safe, e.g. while a component is being registered.
		GetRendererModule().UpdateStaticDrawListsForMaterials(MaterialResourcesToUpdate);
	}
	else if (ComponentReregisterContext)
	{
		ComponentReregisterContext.Reset();
	}
	else if (ComponentRecreateRenderStateContext)
	{
		ComponentRecreateRenderStateContext.Reset();
	}

	double EndTime = FPlatformTime::Seconds();

	if (UpdatedMaterials.Num() > 0)
	{
		UE_LOGF(LogMaterial, Verbose,
			"%.2f seconds spent updating %d materials, %d interfaces, %d instances, %d with static permutations.",
			(float)(EndTime - StartTime),
			UpdatedMaterials.Num(),
			UpdatedMaterialInterfaces.Num(),
			InstancesToUpdate.Num(),
			NumInstancesWithStaticPermutations
		);
	}
}
