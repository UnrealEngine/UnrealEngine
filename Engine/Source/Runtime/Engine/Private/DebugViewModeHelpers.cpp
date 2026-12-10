// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	DebugViewModeHelpers.cpp: debug view shader helpers.
=============================================================================*/

#include "DebugViewModeHelpers.h"

#include "ActorEditorUtils.h"
#include "Components/PrimitiveComponent.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DebugViewModeInterface.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "MaterialDomain.h"
#include "Materials/MaterialInterface.h"
#include "MeshMaterialShader.h"
#include "Misc/ScopedSlowTask.h"
#include "Misc/FeedbackContext.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "RenderUtils.h"

#define LOCTEXT_NAMESPACE "LogDebugViewMode"

#if WITH_DEBUG_VIEW_MODES

bool AllowDebugViewShaderMode(EDebugViewShaderMode ShaderMode, EShaderPlatform Platform, ERHIFeatureLevel::Type FeatureLevel)
{
	// Only allow debug modes which are supported.
	if (!SupportDebugViewShaderMode(ShaderMode, Platform))
	{
		return false;
	}

	if (ForceEnableDebugViewSupport(Platform))
	{
		return true;
	}

#if WITH_EDITORONLY_DATA
	bool bRequireODSCShaders = IsDebugViewShaderModeODSCOnly();
#else
	bool bRequireODSCShaders = true;
#endif

	// Don't allow debug modes if we require ODSC but can't compile ODSC shaders.
	if (bRequireODSCShaders && !ShouldCompileODSCOnlyShaders())
	{
		return false;
	}

	return true;
}

#endif // WITH_DEBUG_VIEW_MODES


int32 GetNumActorsInWorld(UWorld* InWorld)
{
	int32 ActorCount = 0;
	for (int32 LevelIndex = 0; LevelIndex < InWorld->GetNumLevels(); LevelIndex++)
	{
		ULevel* Level = InWorld->GetLevel(LevelIndex);
		if (!Level)
		{
			continue;
		}

		ActorCount += Level->Actors.Num();
	}
	return ActorCount;
}

bool WaitForShaderCompilation(const FText& Message, FSlowTask* ProgressTask)
{
	FlushRenderingCommands();

	const int32 NumShadersToBeCompiled = GShaderCompilingManager->GetNumRemainingJobs();
	int32 RemainingShaders = NumShadersToBeCompiled;
	if (NumShadersToBeCompiled > 0)
	{
		FScopedSlowTask SlowTask(1.f, Message);

		while (RemainingShaders > 0)
		{
			FPlatformProcess::Sleep(0.01f);
			GShaderCompilingManager->ProcessAsyncResults(false, true);

			const int32 RemainingShadersThisFrame = GShaderCompilingManager->GetNumRemainingJobs();
			if (RemainingShadersThisFrame > 0)
			{
				const int32 NumberOfShadersCompiledThisFrame = RemainingShaders - RemainingShadersThisFrame;

				const float FrameProgress = (float)NumberOfShadersCompiledThisFrame / (float)NumShadersToBeCompiled;
				if (ProgressTask)
				{
					ProgressTask->EnterProgressFrame(FrameProgress);
					SlowTask.EnterProgressFrame(FrameProgress);
					if (GWarn->ReceivedUserCancel())
					{
						return false;
					}
				}
			}
			RemainingShaders = RemainingShadersThisFrame;
		}
	}
	else if (ProgressTask)
	{
		ProgressTask->EnterProgressFrame();
		if (GWarn->ReceivedUserCancel())
		{
			return false;
		}
	}

	// Extra safety to make sure every shader map is updated
	GShaderCompilingManager->FinishAllCompilation();
	FlushRenderingCommands();

	return true;
}

/** Get the list of all material used in a world 
 *
 * @return true if the operation is a success, false if it was canceled.
 */
bool GetUsedMaterialsInWorld(UWorld* InWorld, OUT TSet<UMaterialInterface*>& OutMaterials, FSlowTask* ProgressTask)
{
#if WITH_EDITORONLY_DATA
	if (!InWorld)
	{
		return false;
	}

	const int32 NumActorsInWorld = GetNumActorsInWorld(InWorld);
	if (!NumActorsInWorld)
	{
		if (ProgressTask)
		{
			ProgressTask->EnterProgressFrame();
		}
		return true;
	}

	const float OneOverNumActorsInWorld = 1.f / (float)NumActorsInWorld;

	FScopedSlowTask SlowTask(1.f, (LOCTEXT("TextureStreamingBuild_GetTextureStreamingBuildMaterials", "Getting materials to rebuild")));

	for (int32 LevelIndex = 0; LevelIndex < InWorld->GetNumLevels(); LevelIndex++)
	{
		ULevel* Level = InWorld->GetLevel(LevelIndex);
		if (!Level)
		{
			continue;
		}

		for (AActor* Actor : Level->Actors)
		{
			if (ProgressTask)
			{
				ProgressTask->EnterProgressFrame(OneOverNumActorsInWorld);
				SlowTask.EnterProgressFrame(OneOverNumActorsInWorld);
				if (GWarn->ReceivedUserCancel())
				{
					return false;
				}
			}

			// Check the actor after incrementing the progress.
			if (!Actor || FActorEditorUtils::IsABuilderBrush(Actor))
			{
				continue;
			}

			TInlineComponentArray<UPrimitiveComponent*> Primitives;
			Actor->GetComponents(Primitives);

			for (UPrimitiveComponent* Primitive : Primitives)
			{
				if (!Primitive)
				{
					continue;
				}

				TArray<UMaterialInterface*> Materials;
				Primitive->GetUsedMaterials(Materials);

				for (UMaterialInterface* Material : Materials)
				{
					if (Material)
					{
						OutMaterials.Add(Material);
					}
				}
			}
		}
	}
	return OutMaterials.Num() != 0;
#else
	return false;
#endif
}

/**
 * Build Shaders to compute scales per texture.
 *
 * @param QualityLevel		The quality level for the shaders.
 * @param FeatureLevel		The feature level for the shaders.
 * @param Materials			The materials to update, the one that failed compilation will be removed (IN OUT).
 * @return true if the operation is a success, false if it was canceled.
 */
bool CompileDebugViewModeShaders(EDebugViewShaderMode ShaderMode, EMaterialQualityLevel::Type QualityLevel, ERHIFeatureLevel::Type FeatureLevel, TSet<UMaterialInterface*>& Materials, FSlowTask* ProgressTask)
{
#if WITH_EDITORONLY_DATA
	if (!GShaderCompilingManager || !Materials.Num())
	{
		return false;
	}

	const FDebugViewModeInterface* DebugViewModeInterface = FDebugViewModeInterface::GetInterface(ShaderMode);
	if (!DebugViewModeInterface)
	{
		return false;
	}

	const FVertexFactoryType* LocalVertexFactory = FindVertexFactoryType(TEXT("FLocalVertexFactory"));
	if (!LocalVertexFactory)
	{
		return false;
	}
	
	EShaderPlatform Platform = GetFeatureLevelShaderPlatform(FeatureLevel);

	FMaterialShaderTypes ShaderTypes;
	DebugViewModeInterface->AddShaderTypes(FeatureLevel, LocalVertexFactory, ShaderTypes);

	// Finish the selected materials before queuing debug shaders: recovering one can replace another's resources.
	for (UMaterialInterface* MaterialInterface : Materials)
	{
		check(MaterialInterface); // checked for null in GetTextureStreamingBuildMaterials
		MaterialInterface->FinishPendingShaderMaps();

		// The finish blocks without polling, so a cancel requested meanwhile is only noticed here.
		ProgressTask->TickProgress();
		if (GWarn->ReceivedUserCancel())
		{
			return false;
		}
	}

	struct FPendingMaterial
	{
		UMaterialInterface* Interface;
		UPTRINT QueuedResourceAddress;
		uint64 QueuedShaderMapIdHash;
		bool bRetried = false;
	};

	TArray<FPendingMaterial> PendingMaterials;
	PendingMaterials.Reserve(Materials.Num());
	TArray<UMaterialInterface*> MaterialsToValidate;
	MaterialsToValidate.Reserve(Materials.Num());

	for (TSet<UMaterialInterface*>::TIterator It(Materials); It; ++It)
	{
		UMaterialInterface* MaterialInterface = *It;
		FMaterial* Material = MaterialInterface->GetMaterialResource(Platform, QualityLevel);
		if (!Material)
		{
			continue;
		}

		// Remove materials incompatible with debug view modes (e.g. landscape materials can only be compiled with the landscape VF)
		if (Material->GetMaterialDomain() != MD_Surface || Material->IsUsedWithLandscape())
		{
			It.RemoveCurrent();
			continue;
		}
		
		// Keep the existing eligibility rules, but validate eligible materials even when they already have the shaders.
		if (Material->GetGameThreadShaderMap() && Material->ShouldCacheShaders(ShaderTypes, LocalVertexFactory))
		{
			MaterialsToValidate.Add(MaterialInterface);
			if (!Material->HasShaders(ShaderTypes, LocalVertexFactory))
			{
				FMaterialShaderMapId ShaderMapId;
				Material->BuildShaderMapId(ShaderMapId, nullptr);
				PendingMaterials.Add({ MaterialInterface, reinterpret_cast<UPTRINT>(Material), ShaderMapId.GetMaterialHash() });
				Material->CacheShaders(EMaterialShaderPrecompileMode::Default);
			}
		}
	}

	// Queuing can block too, and with nothing pending the loop below would never check for a cancel.
	ProgressTask->TickProgress();
	if (GWarn->ReceivedUserCancel())
	{
		return false;
	}

	bool bAllMaterialsCompiledSuccessfully = true;
	while (PendingMaterials.Num() > 0)
	{
		FPendingMaterial& Pending = PendingMaterials.Last();
		// The stored address is only an identity check, never dereferenced: materials are not kept alive by their debug refcount.
		FMaterial* Material = Pending.Interface->GetMaterialResource(Platform, QualityLevel);
		if (!Material)
		{
			bAllMaterialsCompiledSuccessfully = false;
			PendingMaterials.Pop();
			continue;
		}

		// Check if material has completed compiling the shaders.
		if (Material->IsCompilationFinished())
		{
			const bool bHasShaders = Material->HasShaders(ShaderTypes, LocalVertexFactory);
			if (!bHasShaders && !Pending.bRetried
				&& Material->GetMaterialDomain() == MD_Surface && !Material->IsUsedWithLandscape()
				&& Material->GetGameThreadShaderMap() && Material->ShouldCacheShaders(ShaderTypes, LocalVertexFactory))
			{
				FMaterialShaderMapId ShaderMapId;
				Material->BuildShaderMapId(ShaderMapId, nullptr);
				const uint64 ShaderMapIdHash = ShaderMapId.GetMaterialHash();
				if (reinterpret_cast<UPTRINT>(Material) != Pending.QueuedResourceAddress || ShaderMapIdHash != Pending.QueuedShaderMapIdHash)
				{
					// ProcessAsyncResults can replace resources too. Retry that replacement once, not a failed compile of the same resource/key.
					Pending.QueuedResourceAddress = reinterpret_cast<UPTRINT>(Material);
					Pending.QueuedShaderMapIdHash = ShaderMapIdHash;
					Pending.bRetried = true;
					Material->CacheShaders(EMaterialShaderPrecompileMode::Default);
					continue;
				}
			}
			bAllMaterialsCompiledSuccessfully &= bHasShaders;
			PendingMaterials.Pop();
			continue;
		}

		// Are we asked to cancel the operation?
		ProgressTask->TickProgress();
		if (GWarn->ReceivedUserCancel())
		{
			bAllMaterialsCompiledSuccessfully = false;
			break;
		}

		// Wait a little then try again.
		FPlatformProcess::Sleep(0.1f);
		GShaderCompilingManager->ProcessAsyncResults(false, false);
	}

	if (bAllMaterialsCompiledSuccessfully)
	{
		// Processing results can replace resources already checked, including ones that needed no compilation initially.
		for (UMaterialInterface* MaterialInterface : MaterialsToValidate)
		{
			const FMaterial* Material = MaterialInterface->GetMaterialResource(Platform, QualityLevel);
			if (!Material || (Material->GetMaterialDomain() == MD_Surface && !Material->IsUsedWithLandscape()
				&& Material->ShouldCacheShaders(ShaderTypes, LocalVertexFactory)
				&& !Material->HasShaders(ShaderTypes, LocalVertexFactory)))
			{
				return false;
			}
		}
	}

	return bAllMaterialsCompiledSuccessfully;

#else
	return false;
#endif

}

#undef LOCTEXT_NAMESPACE
