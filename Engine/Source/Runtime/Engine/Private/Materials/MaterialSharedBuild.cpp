// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	MaterialSharedBuild.cpp: Editor material compilation, translation, and
	debug/inspection utilities.
=============================================================================*/

#include "MaterialShared.h"
#include "MaterialSharedPrivate.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialRenderProxy.h"
#include "Materials/MaterialShaderMapLayout.h"
#include "Materials/HLSLMaterialTranslator.h"
#include "Materials/Translation/MaterialTranslator.h"
#include "Materials/Translation/MaterialTranslatorDDC.h"
#include "MaterialCachedData.h"
#include "MaterialDomain.h"
#include "MaterialShaderQualitySettings.h"
#include "MeshMaterialShader.h"
#include "MeshMaterialShaderType.h"
#include "Algo/Sort.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Engine/Engine.h"
#include "Engine/RendererSettings.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/AsciiSet.h"
#include "ProfilingDebugging/CookStats.h"
#include "ProfilingDebugging/ScopedTimers.h"
#include "RenderCore.h"
#include "RenderUtils.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "Serialization/MemoryImageWriter.h"
#include "ShaderCompiler.h"
#include "ShaderCompilerCore.h"
#include "ShaderPlatformQualitySettings.h"
#include "Stats/StatsMisc.h"
#include "SubstrateDefinitions.h"
#if WITH_EDITOR
#include "MaterialAsyncCacheTracker.h"
#include "MaterialCacheAttemptValidation.h"
#include "MaterialKeyGeneratorContext.h"
#include "Materials/MaterialInsights.h"
#include "MIR/MIRModule.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RHIShaderFormatDefinitions.inl"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Shader/Preshader2Build.h"
#include "Shader/PreshaderEvaluate.h"
#endif

#define LOCTEXT_NAMESPACE "MaterialShared"

// defined in the same module (Material.cpp)
bool PoolSpecialMaterialsCompileJobs();

#if ENABLE_COOK_STATS
namespace MaterialSharedCookStats
{
	static double FinishCacheShadersSec = 0.0;

	static FCookStatsManager::FAutoRegisterCallback RegisterCookStats([](FCookStatsManager::AddStatFuncRef AddStat)
		{
			AddStat(TEXT("Material"), FCookStatsManager::CreateKeyValueArray(
				TEXT("FinishCacheShadersSec"), FinishCacheShadersSec
			));
		});
}
#endif

#if WITH_EDITOR

static TAutoConsoleVariable<bool> CVarMaterialEdPreshaderDumpToHLSL(
	TEXT("r.MaterialEditor.PreshaderDumpToHLSL"),
	true,
	TEXT("Controls whether to append preshader expressions and parameter reference counts to the HLSL source window (as comments at the end of the code)."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarMobileD3DPreviewHalfFloat(
	TEXT("r.Mobile.D3DPreviewHalfFloat"),
	0,
	TEXT("When non-zero, materials with MFPM_Half or MFPM_Half_WithShaderParameters compiled against PC D3D mobile preview\n")
	TEXT("shader platforms (e.g. PCD3D_ES31, PCD3D_ES31_NONSDF) are generated with half precision enabled.  Android / IOS\n")
	TEXT("previews alway generate with half precision enabled regardless of this setting.  Recompile materials after toggling."),
	ECVF_RenderThreadSafe);

// Returns true when materials targeting "ShaderPlatform" should run with half-precision emulation enabled.
static bool ShouldEnableMobilePreviewHalfPrecision(EShaderPlatform ShaderPlatform)
{
	if (FDataDrivenShaderPlatformInfo::GetIsLanguageD3D(ShaderPlatform))
	{
		// Android and iOS always display previews with half float.
		const FName PreviewPlatformName = UObject::ActivePreviewPlatformName.load();
		if (PreviewPlatformName != NAME_None)
		{
			static const FName NAME_Android(TEXT("Android"));
			static const FName NAME_IOS(TEXT("IOS"));
			if (PreviewPlatformName == NAME_Android || PreviewPlatformName == NAME_IOS)
			{
				return true;
			}
		}

		// Other D3D mobile platform variations only display with half float if the CVar is enabled.
		if (CVarMobileD3DPreviewHalfFloat.GetValueOnAnyThread() && FDataDrivenShaderPlatformInfo::GetIsMobile(ShaderPlatform))
		{
			return true;
		}
	}

	return false;
}

#endif

#if WITH_EDITOR
void FMaterial::AddShaderMapIDsWithUnfinishedCompilation(TArray<int32>& ShaderMapIds)
{
	if (GameThreadCompilingShaderMapId != 0u && GShaderCompilingManager->IsCompilingShaderMap(GameThreadCompilingShaderMapId))
	{
		ShaderMapIds.Add(GameThreadCompilingShaderMapId);
	}
}

bool FMaterial::IsCompilationFinished() const
{
	if (PendingCacheAttempt && PendingCacheAttempt->Pending && !PendingCacheAttempt->Pending->IsReady())
	{
		return false;
	}

	// Same for a cache left pending on asynchronous work: finishing it now would block on that work.
	if (!FMaterialAsyncCacheTracker::Get().IsAsyncWorkComplete(*this))
	{
		return false;
	}

	FinishCacheShaders();

	if (GameThreadCompilingShaderMapId != 0u)
	{
		return !GShaderCompilingManager->IsCompilingShaderMap(GameThreadCompilingShaderMapId);
	}
	return true;
}

void FMaterial::CancelSupersededPendingCache()
{
	if (IsCachingShaders())
	{
		// Unlike CancelCompilation, detach from the compiling shader map instead of cancelling its jobs: a pending resource only
		// attaches to one another resource is compiling, which still needs it.
		FMaterialAsyncCacheTracker::Get().Remove(*this);
		PendingCacheAttempt.Reset();
		if (ReleaseGameThreadCompilingShaderMap())
		{
			ReleaseRenderThreadCompilingShaderMap();
		}
	}
}

void FMaterial::CancelCompilation()
{
	// Drop rather than finish a pending cache: the material can already be edited (its translation would be stored under the
	// pre-edit key) or its pointers replaced. See FMaterialAsyncCacheTracker::CancelForEdit.
	FMaterialAsyncCacheTracker::Get().Remove(*this);
	PendingCacheAttempt.Reset();
	if (RunningCacheAttempt)
	{
		RunningCacheAttempt->bRejected = true;
	}

	TArray<int32> ShaderMapIdsToCancel;
	AddShaderMapIDsWithUnfinishedCompilation(ShaderMapIdsToCancel);

	if (ShaderMapIdsToCancel.Num() > 0)
	{
		// Cancel all compile jobs for these shader maps.
		GShaderCompilingManager->CancelCompilation(*GetFriendlyName(), ShaderMapIdsToCancel);
	}
}

void FMaterial::FinishCompilation()
{
	FinishCacheShaders();

	TArray<int32> ShaderMapIdsToFinish;
	AddShaderMapIDsWithUnfinishedCompilation(ShaderMapIdsToFinish);

	if (ShaderMapIdsToFinish.Num() > 0)
	{
		// Block until the shader maps that we will save have finished being compiled
		GShaderCompilingManager->FinishCompilation(*GetFriendlyName(), ShaderMapIdsToFinish);
	}
}

void FMaterial::FinishCompilation(const TCHAR* MaterialName, const TArray<FMaterial*>& MaterialsToCompile)
{
	for(const FMaterial* Material: MaterialsToCompile)
	{
		Material->FinishCacheShaders();
	}

	TArray<int32> ShaderMapIdsToFinish;
	for(FMaterial* Material: MaterialsToCompile)
	{
		Material->AddShaderMapIDsWithUnfinishedCompilation(ShaderMapIdsToFinish);
	}

	if (ShaderMapIdsToFinish.Num() > 0)
	{
		// Block until the shader maps that we will save have finished being compiled
		GShaderCompilingManager->FinishCompilation(MaterialName, ShaderMapIdsToFinish);
	}
}

bool FMaterial::IsUsingNewHLSLGenerator() const
{
	const UMaterialInterface* MaterialInterface = GetMaterialInterface();
	return MaterialInterface ? MaterialInterface->IsUsingNewHLSLGenerator() : false;
}

const FSubstrateCompilationConfig& FMaterial::GetSubstrateCompilationConfig() const
{
	const UMaterialInterface* MaterialInterface = GetMaterialInterface();
	static FSubstrateCompilationConfig DefaultFSubstrateCompilationConfig = FSubstrateCompilationConfig();
	return MaterialInterface ? MaterialInterface->GetSubstrateCompilationConfig() : DefaultFSubstrateCompilationConfig;
}

void FMaterial::SetSubstrateCompilationConfig(FSubstrateCompilationConfig& SubstrateCompilationConfig)
{
	UMaterialInterface* MaterialInterface = GetMaterialInterface();
	if (MaterialInterface)
	{
		MaterialInterface->SetSubstrateCompilationConfig(SubstrateCompilationConfig);
	}
}

#endif // WITH_EDITOR

#if WITH_EDITOR
void FMaterial::SetGameThreadShaderMapForStats(FMaterialShaderMap* InMaterialShaderMap)
{
	checkSlow(IsInGameThread() || IsInAsyncLoadingThread() || IsInParallelLoadingThread());
	check(IsUsedForMaterialStats());

	const bool bIsComplete = InMaterialShaderMap ? InMaterialShaderMap->IsComplete(this, true) : false;
	GameThreadShaderMap = InMaterialShaderMap;
	bGameThreadShaderMapIsComplete.store(bIsComplete, std::memory_order_relaxed);
}
#endif // WITH_EDITOR

#if WITH_EDITOR
void FMaterial::SetCompilingShaderMap(FMaterialShaderMap* InMaterialShaderMap)
{
	checkSlow(IsInGameThread());
	const uint32 CompilingShaderMapId = InMaterialShaderMap->GetCompilingId();
	if (CompilingShaderMapId != GameThreadCompilingShaderMapId)
	{
		ReleaseGameThreadCompilingShaderMap();

		GameThreadCompilingShaderMapId = CompilingShaderMapId;
		check(GameThreadCompilingShaderMapId != 0u);
		InMaterialShaderMap->AddCompilingDependency(this);

		GameThreadPendingCompilerEnvironment = InMaterialShaderMap->GetPendingCompilerEnvironment();
		GameThreadShaderMapSubmittedPriority = EShaderCompileJobPriority::None;

		TRefCountPtr<FMaterial> Material = this;
		TRefCountPtr<FSharedShaderCompilerEnvironment> PendingCompilerEnvironment = InMaterialShaderMap->GetPendingCompilerEnvironment();
		ENQUEUE_RENDER_COMMAND(SetCompilingShaderMap)([Material = MoveTemp(Material), CompilingShaderMapId, PendingCompilerEnvironment = MoveTemp(PendingCompilerEnvironment)](FRHICommandListImmediate& RHICmdList) mutable
		{
			Material->RenderingThreadCompilingShaderMapId = CompilingShaderMapId;
			Material->RenderingThreadPendingCompilerEnvironment = MoveTemp(PendingCompilerEnvironment);
			Material->RenderingThreadShaderMapSubmittedPriority = -1;
		});
	}
}

bool FMaterial::ReleaseGameThreadCompilingShaderMap()
{
	bool bReleased = false;
	if (GameThreadCompilingShaderMapId != 0u)
	{
		FMaterialShaderMap* PrevShaderMap = FMaterialShaderMap::FindCompilingShaderMap(GameThreadCompilingShaderMapId);
		if (PrevShaderMap)
		{
			PrevShaderMap->RemoveCompilingDependency(this);
		}
		GameThreadCompilingShaderMapId = 0u;
		bReleased = true;
	}
	return bReleased;
}

/**
 * Whether the runtime part of two maps' compilation outputs is the same.
 */
static bool HaveSameRuntimeCompilationOutput(const FMaterialShaderMap& ShaderMapA, const FMaterialShaderMap& ShaderMapB)
{
	FShaderMapPointerTable PointerTable;
	const auto Freeze = [&PointerTable](const FMaterialShaderMap& ShaderMap, FMemoryImageResult& OutResult)
	{
		FMemoryImage MemoryImage;
		MemoryImage.PointerTable = &PointerTable;
		MemoryImage.PrevPointerTable = &ShaderMap.GetPointerTable();
		MemoryImage.TargetLayoutParameters.InitializeForCurrent();
		MemoryImage.TargetLayoutParameters.Flags &= ~FPlatformTypeLayoutParameters::Flag_WithEditorOnly;
		FMemoryImageWriter Writer(MemoryImage);
		Writer.WriteRootObject(&ShaderMap.GetCompilationOutput(), StaticGetTypeLayoutDesc<FMaterialCompilationOutput>());
		MemoryImage.Flatten(OutResult, true);
	};
	FMemoryImageResult ResultA;
	FMemoryImageResult ResultB;
	Freeze(ShaderMapA, ResultA);
	Freeze(ShaderMapB, ResultB);
	return ResultA.Bytes == ResultB.Bytes && ResultA.ScriptNames == ResultB.ScriptNames && ResultA.MemoryImageNames == ResultB.MemoryImageNames;
}

bool FMaterial::TryMakeCookedShaderMapCompilable(FString& OutFailureReason)
{
	check(IsInGameThread());
	if (!ensureMsgf(bLoadedCookedShaderMapId, TEXT("TryMakeCookedShaderMapCompilable called on %s, whose shader map isn't cooked."), *GetFriendlyName()))
	{
		OutFailureReason = TEXT("the shader map isn't cooked");
		return false;
	}

	const TRefCountPtr<FMaterialShaderMap> CookedShaderMap = GameThreadShaderMap;
	if (!CookedShaderMap)
	{
		OutFailureReason = TEXT("no cooked shader map");
		return false;
	}
	const bool bCookedContainsInlineShaders = bContainsInlineShaders;

	// Treat the material as uncooked, so CacheShaders translates it and creates an empty compiling map for the cooked shaders to be imported into.
	bContainsInlineShaders = false;
	bLoadedCookedShaderMapId = false;
	// Unless another material with the same id already has a map, which CacheShaders then uses.
	FMaterialShaderMapId ShaderMapId;
	BuildShaderMapId(ShaderMapId, nullptr);
	const bool bShaderMapExists = FMaterialShaderMap::FindId(ShaderMapId, GetShaderPlatform()).IsValid();
	FMaterialShaderMap* CompilingShaderMap = nullptr;
	if (CacheShaders(EMaterialShaderPrecompileMode::None) && GameThreadShaderMap && GameThreadCompilingShaderMapId != 0u)
	{
		CompilingShaderMap = FMaterialShaderMap::FindCompilingShaderMap(GameThreadCompilingShaderMapId);
	}

	if (!CompilingShaderMap)
	{
		if (GameThreadShaderMap)
		{
			// CacheShaders found a finished map with the same id. A complete one already has every
			// shader, so it's used as it is, with nothing to import or compile.
			if (!GameThreadShaderMap->GetShaderMapId().IsCookedId() && GameThreadShaderMap->IsComplete(this, true))
			{
				TMap<TRefCountPtr<FMaterial>, TRefCountPtr<FMaterialShaderMap>> MaterialsToUpdate;
				MaterialsToUpdate.Add(this, GameThreadShaderMap);
				SetShaderMapsOnMaterialResources(MaterialsToUpdate);
				return true;
			}
			// An incomplete one can't compile what it lacks without a compiling id.
			OutFailureReason = TEXT("an equivalent shader map is loaded, incomplete and no longer compiling");
		}
		else
		{
			OutFailureReason = TEXT("translation failed");
			if (!CompileErrors.IsEmpty())
			{
				OutFailureReason += TEXT(": ") + CompileErrors[0];
			}
		}
	}
	else if (bShaderMapExists)
	{
		// Another uncooked material with the same id is compiling this map. Use it as it is.
		TMap<TRefCountPtr<FMaterial>, TRefCountPtr<FMaterialShaderMap>> MaterialsToUpdate;
		MaterialsToUpdate.Add(this, CompilingShaderMap->AcquireFinalizedClone());
		SetShaderMapsOnMaterialResources(MaterialsToUpdate);
		return true;
	}
	else if (!HaveSameRuntimeCompilationOutput(*CookedShaderMap, *CompilingShaderMap))
	{
		// The translation here must give what the cook did. A difference is a bug.
		OutFailureReason = TEXT("the translation differs from the cooked one");
		ensureMsgf(false, TEXT("Cooked editor: %s translates differently than when it was cooked, so its cooked shaders can't be imported."), *GetFriendlyName());
	}
	else
	{
		CompilingShaderMap->ImportShaders(*CookedShaderMap);

		// Set the new map as compile results are set, which also refreshes the uniform expressions of the proxies rendering with this material.
		TMap<TRefCountPtr<FMaterial>, TRefCountPtr<FMaterialShaderMap>> MaterialsToUpdate;
		MaterialsToUpdate.Add(this, CompilingShaderMap->AcquireFinalizedClone());
		SetShaderMapsOnMaterialResources(MaterialsToUpdate);
		return true;
	}

	// CacheShaders replaced the cooked map on both threads: put it back.
	ReleaseGameThreadCompilingShaderMap();
	ReleaseRenderThreadCompilingShaderMap();
	bContainsInlineShaders = bCookedContainsInlineShaders;
	bLoadedCookedShaderMapId = true;
	SetGameThreadShaderMap(CookedShaderMap);
	return false;
}

bool FMaterial::RemoveImportedShaders(const FVertexFactoryType* VertexFactoryType, TConstArrayView<const FShaderType*> ShaderTypes)
{
	check(IsInGameThread());
	// Only compiling maps import shaders.
	FMaterialShaderMap* CompilingShaderMap = GameThreadCompilingShaderMapId != 0u ? FMaterialShaderMap::FindCompilingShaderMap(GameThreadCompilingShaderMapId) : nullptr;
	if (!CompilingShaderMap)
	{
		return false;
	}
	CompilingShaderMap->RemoveImportedShaders(VertexFactoryType, ShaderTypes);

	// Another material with the same id may have removed them already, while this one still has the previous map.
	FMaterialShaderMap* ShaderMap = CompilingShaderMap->AcquireFinalizedClone();
	if (ShaderMap == GameThreadShaderMap)
	{
		return false;
	}
	TMap<TRefCountPtr<FMaterial>, TRefCountPtr<FMaterialShaderMap>> MaterialsToUpdate;
	MaterialsToUpdate.Add(this, ShaderMap);
	SetShaderMapsOnMaterialResources(MaterialsToUpdate);
	return true;
}
#endif // WITH_EDITOR

#if WITH_EDITOR

/** Populates OutEnvironment with defines needed to compile shaders for this material. */
void FMaterial::SetupMaterialEnvironment(
	TConstArrayView<FShaderParametersMetadata*> InUniformBufferStructs,
	const FMaterialUniformView& InUniforms,
	FShaderCompilerEnvironment& OutEnvironment
	) const
{
	// Add the material uniform buffer definition.
	for (const FShaderParametersMetadata* InUniformBufferStruct : InUniformBufferStructs)
	{
		FShaderUniformBufferParameter::ModifyCompilationEnvironment(InUniformBufferStruct->GetShaderVariableName(), *InUniformBufferStruct, GetShaderPlatform(), OutEnvironment);
	}

	if (GetMaterialDomain() == MD_Surface)
	{
		OutEnvironment.CompilerFlags.Add(CFLAG_SupportsMinimalBindless);
	}

	// Mark as using external texture if uniform expression contains external texture
	if (InUniforms.HasExternalTextureExpressions())
	{
		OutEnvironment.CompilerFlags.Add(CFLAG_UsesExternalTexture);
	}

	if (!Substrate::IsSubstrateEnabled())
	{
		switch(GetBlendMode())
		{
		case BLEND_Opaque:
		case BLEND_Masked:
		{
			// Only set MATERIALBLENDING_MASKED if the material is truly masked
			//@todo - this may cause mismatches with what the shader compiles and what the renderer thinks the shader needs
			// For example IsTranslucentBlendMode doesn't check IsMasked
			if(!WritesEveryPixel())
			{
				SET_SHADER_DEFINE(OutEnvironment, MATERIALBLENDING_MASKED, 1);
			}
			else
			{
				SET_SHADER_DEFINE(OutEnvironment, MATERIALBLENDING_SOLID, 1);
			}
			break;
		}
		case BLEND_AlphaComposite:
		{
			// Blend mode will reuse MATERIALBLENDING_TRANSLUCENT
			SET_SHADER_DEFINE_AND_COMPILE_ARGUMENT(OutEnvironment, MATERIALBLENDING_ALPHACOMPOSITE, true);
			SET_SHADER_DEFINE_AND_COMPILE_ARGUMENT(OutEnvironment, MATERIALBLENDING_TRANSLUCENT, true);
			break;
		}
		case BLEND_AlphaHoldout:
		{
			// Blend mode will reuse MATERIALBLENDING_TRANSLUCENT
			SET_SHADER_DEFINE(OutEnvironment, MATERIALBLENDING_ALPHAHOLDOUT, 1);
			SET_SHADER_DEFINE_AND_COMPILE_ARGUMENT(OutEnvironment, MATERIALBLENDING_TRANSLUCENT, true);
			break;
		}
		case BLEND_TranslucentColoredTransmittance:
		case BLEND_Translucent:
			SET_SHADER_DEFINE_AND_COMPILE_ARGUMENT(OutEnvironment, MATERIALBLENDING_TRANSLUCENT, true);
			break;

		case BLEND_Additive: SET_SHADER_DEFINE_AND_COMPILE_ARGUMENT(OutEnvironment, MATERIALBLENDING_ADDITIVE, true); break;
		case BLEND_Modulate: SET_SHADER_DEFINE_AND_COMPILE_ARGUMENT(OutEnvironment, MATERIALBLENDING_MODULATE, true); break;

		default: 
			UE_LOGF(LogMaterial, Warning, "Unknown material blend mode: %u  Setting to BLEND_Opaque",(int32)GetBlendMode());
			SET_SHADER_DEFINE(OutEnvironment, MATERIALBLENDING_SOLID, 1);
		}
	}
	else
	{
		switch (GetBlendMode())
		{
		case BLEND_Opaque:
		case BLEND_Masked:
		{
			// Only set MATERIALBLENDING_MASKED if the material is truly masked
			//@todo - this may cause mismatches with what the shader compiles and what the renderer thinks the shader needs
			// For example IsTranslucentBlendMode doesn't check IsMasked
			if (!WritesEveryPixel())
			{
				SET_SHADER_DEFINE(OutEnvironment, MATERIALBLENDING_MASKED, 1);
			}
			else
			{
				SET_SHADER_DEFINE(OutEnvironment, MATERIALBLENDING_SOLID, 1);
			}
			break;
		}
		case BLEND_Additive:
		{
			SET_SHADER_DEFINE(OutEnvironment, MATERIALBLENDING_ADDITIVE, 1);
			SET_SHADER_DEFINE(OutEnvironment, SUBSTRATE_BLENDING_TRANSLUCENT_GREYTRANSMITTANCE, 1);
			break;
		}
		case BLEND_AlphaComposite:
		{
			SET_SHADER_DEFINE_AND_COMPILE_ARGUMENT(OutEnvironment, MATERIALBLENDING_ALPHACOMPOSITE, true);
			SET_SHADER_DEFINE_AND_COMPILE_ARGUMENT(OutEnvironment, MATERIALBLENDING_TRANSLUCENT, true);
			SET_SHADER_DEFINE(OutEnvironment, SUBSTRATE_BLENDING_TRANSLUCENT_GREYTRANSMITTANCE, 1);
			break;
		}
		case BLEND_TranslucentGreyTransmittance:
		{
			SET_SHADER_DEFINE_AND_COMPILE_ARGUMENT(OutEnvironment, MATERIALBLENDING_TRANSLUCENT, true);
			SET_SHADER_DEFINE(OutEnvironment, SUBSTRATE_BLENDING_TRANSLUCENT_GREYTRANSMITTANCE, 1);
			break;
		}
		case BLEND_TranslucentColoredTransmittance:
		{
			SET_SHADER_DEFINE_AND_COMPILE_ARGUMENT(OutEnvironment, MATERIALBLENDING_TRANSLUCENT, true);
			SET_SHADER_DEFINE(OutEnvironment, SUBSTRATE_BLENDING_TRANSLUCENT_COLOREDTRANSMITTANCE, 1);
			break;
		}
		case BLEND_ColoredTransmittanceOnly:
		{
			SET_SHADER_DEFINE_AND_COMPILE_ARGUMENT(OutEnvironment, MATERIALBLENDING_MODULATE, true);
			SET_SHADER_DEFINE(OutEnvironment, SUBSTRATE_BLENDING_COLOREDTRANSMITTANCEONLY, 1);
			break;
		}
		case BLEND_AlphaHoldout:
		{
			SET_SHADER_DEFINE_AND_COMPILE_ARGUMENT(OutEnvironment, MATERIALBLENDING_TRANSLUCENT, true);
			SET_SHADER_DEFINE(OutEnvironment, MATERIALBLENDING_ALPHAHOLDOUT, 1);
			SET_SHADER_DEFINE(OutEnvironment, SUBSTRATE_BLENDING_ALPHAHOLDOUT, 1);
			break;
		}
		default:
			UE_LOGF(LogMaterial, Error, "%ls: Unkown Substrate material blend mode could not be converted to Starta. (Asset: %ls) Setting to BLEND_Opaque", *GetFriendlyName(), *GetAssetName());
			SET_SHADER_DEFINE(OutEnvironment, MATERIALBLENDING_SOLID, 1);
		}
	}

	{
		EMaterialDecalResponse MaterialDecalResponse = (EMaterialDecalResponse)GetMaterialDecalResponse();

		// bit 0:color/1:normal/2:roughness to enable/disable parts of the DBuffer decal effect
		int32 MaterialDecalResponseMask = 0;

		switch(MaterialDecalResponse)
		{
			case MDR_None:					MaterialDecalResponseMask = 0; break;
			case MDR_ColorNormalRoughness:	MaterialDecalResponseMask = 1 + 2 + 4; break;
			case MDR_Color:					MaterialDecalResponseMask = 1; break;
			case MDR_ColorNormal:			MaterialDecalResponseMask = 1 + 2; break;
			case MDR_ColorRoughness:		MaterialDecalResponseMask = 1 + 4; break;
			case MDR_Normal:				MaterialDecalResponseMask = 2; break;
			case MDR_NormalRoughness:		MaterialDecalResponseMask = 2 + 4; break;
			case MDR_Roughness:				MaterialDecalResponseMask = 4; break;
			default:
				check(0);
		}

		SET_SHADER_DEFINE(OutEnvironment, MATERIALDECALRESPONSEMASK, MaterialDecalResponseMask);
	}

	switch(GetRefractionMode())
	{
	case RM_IndexOfRefraction:			SET_SHADER_DEFINE(OutEnvironment, REFRACTION_USE_INDEX_OF_REFRACTION,			1); break;
	case RM_PixelNormalOffset:			SET_SHADER_DEFINE(OutEnvironment, REFRACTION_USE_PIXEL_NORMAL_OFFSET,			1); break;
	case RM_2DOffset:					SET_SHADER_DEFINE(OutEnvironment, REFRACTION_USE_2D_OFFSET,						1); break;
	case RM_None:						SET_SHADER_DEFINE(OutEnvironment, REFRACTION_USE_NONE,							1); break;
	case RM_IndexOfRefractionFromF0:	SET_SHADER_DEFINE(OutEnvironment, REFRACTION_USE_INDEX_OF_REFRACTION_FROM_F0,	1); break;
	default: 
		UE_LOGF(LogMaterial, Warning, "Unknown material refraction mode: %u  Setting to RM_IndexOfRefraction",(int32)GetRefractionMode());
		SET_SHADER_DEFINE(OutEnvironment, REFRACTION_USE_INDEX_OF_REFRACTION, 1);
	}

	SET_SHADER_DEFINE(OutEnvironment, USE_DITHERED_LOD_TRANSITION_FROM_MATERIAL, IsDitheredLODTransition());
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_TWOSIDED, IsTwoSided());
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_ISTHINSURFACE, IsThinSurface());
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_TANGENTSPACENORMAL, IsTangentSpaceNormal());
	SET_SHADER_DEFINE(OutEnvironment, GENERATE_SPHERICAL_PARTICLE_NORMALS,ShouldGenerateSphericalParticleNormals());
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_USES_SCENE_COLOR_COPY, RequiresSceneColorCopy_GameThread());
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_USE_PREINTEGRATED_GF, IsUsingPreintegratedGFForSimpleIBL());
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_HQ_FORWARD_REFLECTION_CAPTURES, IsUsingHQForwardReflections());
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_FORWARD_BLENDS_SKYLIGHT_CUBEMAPS, GetForwardBlendsSkyLightCubemaps());
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_PLANAR_FORWARD_REFLECTIONS, IsUsingPlanarForwardReflections());
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_NONMETAL, IsNonmetal());
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_USE_LM_DIRECTIONALITY, UseLmDirectionality());
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_SSR, ShouldDoSSR() && IsTranslucentBlendMode(GetBlendMode()));
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_CONTACT_SHADOWS, ShouldDoContactShadows() && IsTranslucentBlendMode(GetBlendMode()));
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DITHER_OPACITY_MASK, IsDitherMasked());
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_NORMAL_CURVATURE_TO_ROUGHNESS, UseNormalCurvatureToRoughness() ? 1 : 0);
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_ALLOW_NEGATIVE_EMISSIVECOLOR, AllowNegativeEmissiveColor());
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_OUTPUT_OPACITY_AS_ALPHA, GetBlendableOutputAlpha());
	SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENT_SHADOW_WITH_MASKED_OPACITY, GetCastDynamicShadowAsMasked());
	SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENT_WRITING_VELOCITY, IsTranslucencyWritingVelocity());
	SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_VELOCITY_FROM_DEPTH, IsTranslucencyWritingVelocity() && IsTranslucencyVelocityFromDepth());
	SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENT_WRITING_FRONT_LAYER_TRANSPARENCY, IsTranslucencyWritingFrontLayerTransparency());
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_USE_ALPHA_TO_COVERAGE, IsUsingAlphaToCoverage() ? 1 : 0);
	SET_SHADER_DEFINE(OutEnvironment, MATERIAL_TRANSLUCENT_PASS_AFTERMOTIONBLUR, IsTranslucencyAfterMotionBlurEnabled() ? 1 : 0);

	bool bFullPrecisionInMaterial = false;
	bool bFullFloatPrecision = false;
	GetOutputPrecision((EShaderPlatform)GetShaderPlatform(), GetMaterialFloatPrecisionMode(), bFullFloatPrecision, bFullPrecisionInMaterial);

	if (bFullPrecisionInMaterial)
	{
		SET_SHADER_DEFINE(OutEnvironment, FORCE_MATERIAL_FLOAT_FULL_PRECISION, 1);
	}

	// Mobile-preview half-precision emulation: when targeting D3D PCD3D_ES3_1 with a material that requested half precision,
	// flag the compile so ShaderFormatD3D defines PLATFORM_SUPPORTS_RELAXED_PRECISION and 'half' aliases to 'min16float'.
	{
		const EMaterialFloatPrecisionMode FloatPrecisionMode = GetMaterialFloatPrecisionMode();
		if ((FloatPrecisionMode == MFPM_Half || FloatPrecisionMode == MFPM_Half_WithShaderParameters)
			&& ShouldEnableMobilePreviewHalfPrecision((EShaderPlatform)GetShaderPlatform()))
		{
			OutEnvironment.CompilerFlags.Add(CFLAG_UseHalfFloatPrecision);
		}
	}

	switch(GetMaterialDomain())
	{
		case MD_Surface:				SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DOMAIN_SURFACE,			1); break;
		case MD_DeferredDecal:			SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DOMAIN_DEFERREDDECAL,	1); break;
		case MD_LightFunction:			SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DOMAIN_LIGHTFUNCTION,	1); break;
		case MD_Volume:					SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DOMAIN_VOLUME,			1); break;
		case MD_PostProcess:			SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DOMAIN_POSTPROCESS,		1); break;
		case MD_UI:						SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DOMAIN_UI,				1); break;
		default:
			UE_LOGF(LogMaterial, Warning, "Unknown material domain: %u  Setting to MD_Surface",(int32)GetMaterialDomain());
			SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DOMAIN_SURFACE, 1);
	};

	if (IsTranslucentBlendMode(GetBlendMode()))
	{
		switch(GetTranslucencyLightingMode())
		{
		case TLM_VolumetricNonDirectional: SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_LIGHTING_VOLUMETRIC_NONDIRECTIONAL, 1); break;
		case TLM_VolumetricDirectional: SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_LIGHTING_VOLUMETRIC_DIRECTIONAL, 1); break;
		case TLM_VolumetricPerVertexNonDirectional: SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_LIGHTING_VOLUMETRIC_PERVERTEX_NONDIRECTIONAL, 1); break;
		case TLM_VolumetricPerVertexDirectional: SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_LIGHTING_VOLUMETRIC_PERVERTEX_DIRECTIONAL, 1); break;
		case TLM_Surface: SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_LIGHTING_SURFACE_LIGHTINGVOLUME, 1); break;
		case TLM_SurfacePerPixelLighting: SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_LIGHTING_SURFACE_FORWARDSHADING, 1); break;

		default: 
			UE_LOGF(LogMaterial, Warning, "Unknown lighting mode: %u",(int32)GetTranslucencyLightingMode());
			SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_LIGHTING_VOLUMETRIC_NONDIRECTIONAL, 1); break;
		};
	}

	if( IsUsedWithEditorCompositing() )
	{
		SET_SHADER_DEFINE(OutEnvironment, EDITOR_PRIMITIVE_MATERIAL, 1);
	}

	SET_SHADER_DEFINE(OutEnvironment, USE_STENCIL_LOD_DITHER_DEFAULT, IsStencilForLODDitherEnabled(GetShaderPlatform()) != 0 ? 1 : 0);

	{
		switch (GetMaterialDomain())
		{
			case MD_Surface:		SET_SHADER_DEFINE(OutEnvironment, MATERIALDOMAIN_SURFACE, 1); break;
			case MD_DeferredDecal:	SET_SHADER_DEFINE(OutEnvironment, MATERIALDOMAIN_DEFERREDDECAL, 1); break;
			case MD_LightFunction:	SET_SHADER_DEFINE(OutEnvironment, MATERIALDOMAIN_LIGHTFUNCTION, 1); break;
			case MD_PostProcess:	SET_SHADER_DEFINE(OutEnvironment, MATERIALDOMAIN_POSTPROCESS, 1); break;
			case MD_UI:				SET_SHADER_DEFINE(OutEnvironment, MATERIALDOMAIN_UI, 1); break;
		}
	}
}
#endif // WITH_EDITOR

#if WITH_EDITOR
// Deprecated in 5.7
FString FMaterial::GetUniqueAssetName(EShaderPlatform Platform, const FMaterialShaderMapId& ShaderMapId) const
{
	return GetUniqueAssetName(ShaderMapId);
}

FString FMaterial::GetUniqueAssetName(const FMaterialShaderMapId& ShaderMapId) const
{
	FXxHash64Builder Hasher;
	// Construct a hash representing the material shadermap ID key, but excluding source code hashes and material function/parameter 
	// collection guids, such that this hash remains stable when edits to this data are applied (including source version bumps)
	FMaterialKeyGeneratorContext KeyGenCtx([&Hasher](const void* Data, uint64 Size) { Hasher.Update(Data, Size); }, GetShaderPlatform());
	KeyGenCtx.RemoveFlags(EMaterialKeyInclude::SourceAndMaterialState | EMaterialKeyInclude::Globals | EMaterialKeyInclude::ShaderDependencies);
	const_cast<FMaterialShaderMapId&>(ShaderMapId).RecordAndEmit(KeyGenCtx);
	// Hash the base material path as well to differentiate materials with the same name and different paths.
	// note we explicitly _do not_ use the path of the asset itself as if the asset is a material instance we 
	// want it to properly deduplicate against other instances which might end up pointing to the same shadermap.
	FString BaseMaterialPath = GetBaseMaterialPathName();
	Hasher.Update(*BaseMaterialPath, BaseMaterialPath.NumBytesWithoutNull());
	return FString::Printf(TEXT("%s_%llx"), *GetFriendlyName(), Hasher.Finalize().Hash);
}
#endif // WITH_EDITOR

#if WITH_EDITOR

// Deprecated in 5.7
void FMaterial::BeginCacheShaders(EShaderPlatform Platform, EMaterialShaderPrecompileMode PrecompileMode, const ITargetPlatform* TargetPlatform, TUniqueFunction<void(bool bSuccess)>&& CompletionCallback)
{
	BeginCacheShaders(PrecompileMode, TargetPlatform, MoveTemp(CompletionCallback));
}

void FMaterial::BeginCacheShaders(EMaterialShaderPrecompileMode PrecompileMode, const ITargetPlatform* TargetPlatform, TUniqueFunction<void(bool bSuccess)>&& CompletionCallback)
{
	// Before building the id: that reads the uniform expressions, which would finish the superseded cache.
	CancelSupersededPendingCache();

	FAllowCachingStaticParameterValues AllowCachingStaticParameterValues(*this);
	FMaterialShaderMapId NoStaticParametersId;
	BuildShaderMapId(NoStaticParametersId, TargetPlatform);
	return BeginCacheShaders(NoStaticParametersId, PrecompileMode, TargetPlatform, MoveTemp(CompletionCallback));
}

bool FMaterial::IsCachingShaders() const
{
	return PendingCacheAttempt.IsValid();
}

bool FMaterial::ValidateCacheAttempt() const
{
	// Keep a pending attempt alive while its rejection resets the member. A running one is owned by FinishCacheShaders's stack.
	const TSharedPtr<FMaterialCacheAttempt> Pending = PendingCacheAttempt;
	FMaterialCacheAttempt* Attempt = RunningCacheAttempt ? RunningCacheAttempt : Pending.Get();
	if (!Attempt)
	{
		return true;
	}
	if (Attempt->bRejected)
	{
		return false;
	}
	if (!Attempt->Validation)
	{
		return true;
	}

	// The first check on the FinishCacheShaders stack rehashes the inputs, which also catches writes that bypass Modify. The later
	// ones (after translation, before completion) only need to see edits made on this stack, which CancelForEdit observes; the
	// stack does not run GC or the editor tick in between.
	const uint64 EditGeneration = FMaterialAsyncCacheTracker::Get().GetEditGeneration();
	const bool bRunning = Attempt == RunningCacheAttempt;
	if (bRunning && EditGeneration != 0 && Attempt->ValidatedEditGeneration == EditGeneration)
	{
		return true;
	}

	FString Reason;
	const bool bValid = Attempt->Validation->IsValid(*this, Reason);
	if (bValid)
	{
		if (bRunning)
		{
			Attempt->ValidatedEditGeneration = EditGeneration;
		}
		return true;
	}
	Attempt->bRejected = true;

	FMaterialAsyncCacheTracker& Tracker = FMaterialAsyncCacheTracker::Get();
	// Bookkeeping only: recovery must not replace this resource while its completion or translator is on the stack.
	const FMaterialCacheAttemptValidation& Validation = *Attempt->Validation;
	Tracker.QueueRejectedCacheAttempt(*this, Validation.GetOwner(), Validation.GetBaseMaterial(), Validation.GetBaseMaterialStateId());

	// A running completion may have begun a newer attempt. Never clear its pending data or shader-map associations.
	if (!RunningCacheAttempt || !PendingCacheAttempt)
	{
		if (Tracker.IsPending(*this))
		{
			Tracker.Remove(*this);
		}
		PendingCacheAttempt.Reset();
		FMaterial* MutableThis = const_cast<FMaterial*>(this);
		if (MutableThis->ReleaseGameThreadCompilingShaderMap())
		{
			MutableThis->ReleaseRenderThreadCompilingShaderMap();
		}
		MutableThis->GameThreadPendingCompilerEnvironment.SafeRelease();
		if (IsUsedForMaterialStats())
		{
			MutableThis->SetGameThreadShaderMapForStats(nullptr);
		}
		else
		{
			MutableThis->SetGameThreadShaderMap(nullptr);
		}
	}

	// The owner became unreachable or garbage before its BeginDestroy detached this resource; incremental purge can leave
	// that window open across ticks. Nothing is stale, the attempt is just moot.
	const UMaterialInterface* Owner = Validation.GetOwner();
	if (!Owner)
	{
		UE_LOGF(LogMaterial, Verbose, "Dropped material cache attempt for %ls (%ls, %ls): owner was destroyed",
			*GetAssetPath().ToString(), *LexToString(GetShaderPlatform()), *LexToString(GetQualityLevel()));
		return false;
	}

	// Name the owner object: the asset path of a transient or nested owner is only its package.
	const FString OwnerName = Owner->GetPathName();
#if DO_CHECK
	checkf(bValid, TEXT("Rejected stale material cache attempt for %s (%s, %s): %s"),
		*OwnerName, *LexToString(GetShaderPlatform()), *LexToString(GetQualityLevel()), *Reason);
#else
	UE_LOGF(LogMaterial, Error, "Rejected stale material cache attempt for %ls (%ls, %ls): %ls",
		*OwnerName, *LexToString(GetShaderPlatform()), *LexToString(GetQualityLevel()), *Reason);
#endif
	return false; // A disabled checkf expands to CA_ASSUME, so it must not erase this rejection path.
}

bool FMaterial::FinishCacheShaders() const
{
	COOK_STAT(FScopedDurationTimer BlockingTimer(MaterialSharedCookStats::FinishCacheShadersSec));
	if (!PendingCacheAttempt)
	{
		return false;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FinishCacheShaders);

	// Take the attempt off the material before validation or completion can re-enter through a getter: a nested BeginCacheShaders
	// then begins a newer pending attempt and marks this one rejected, and nothing below resets the newer one.
	const TSharedPtr<FMaterialCacheAttempt> Attempt = MoveTemp(PendingCacheAttempt);
	PendingCacheAttempt.Reset();
	TGuardValue<FMaterialCacheAttempt*> RunningScope(RunningCacheAttempt, Attempt.Get());

	// Before FFinishScope removes pending status or makes any cached result available to translation/compilation.
	if (!ValidateCacheAttempt())
	{
		return false;
	}

	FMaterialAsyncCacheTracker::FFinishScope TrackerFinishScope(*this);
	return Attempt->Completion(MoveTemp(Attempt->Pending)) && !Attempt->bRejected;
}

// Deprecated in 5.7
bool FMaterial::CacheShaders(const FMaterialShaderMapId& ShaderMapId, EShaderPlatform Platform, EMaterialShaderPrecompileMode PrecompileMode, const ITargetPlatform* TargetPlatform)
{
	return CacheShaders(ShaderMapId, PrecompileMode, TargetPlatform);
}

bool FMaterial::CacheShaders(const FMaterialShaderMapId& ShaderMapId, EMaterialShaderPrecompileMode PrecompileMode, const ITargetPlatform* TargetPlatform)
{
	BeginCacheShaders(ShaderMapId, PrecompileMode, TargetPlatform);

	return FinishCacheShaders();
}

// Deprecated in 5.7
void FMaterial::CacheGivenTypes(EShaderPlatform Platform, const TArray<const FVertexFactoryType*>& VFTypes, const TArray<const FShaderPipelineType*>& PipelineTypes, const TArray<const FShaderType*>& ShaderTypes)
{
	CacheGivenTypes(VFTypes, PipelineTypes, ShaderTypes);
}

void FMaterial::CacheGivenTypes(const TArray<const FVertexFactoryType*>& VFTypes, const TArray<const FShaderPipelineType*>& PipelineTypes, const TArray<const FShaderType*>& ShaderTypes)
{
	if (CompileErrors.Num())
	{
		UE_LOGF(LogMaterial, Warning, "Material failed to compile.");
		for (const FString& CompileError : CompileErrors)
		{
			UE_LOGF(LogMaterial, Warning, "%ls", *CompileError);
		}

		return;
	}

	if (bGameThreadShaderMapIsComplete.load(std::memory_order_relaxed))
	{
		UE_LOGF(LogMaterial, Verbose, "Cache given types for a material resource %ls with a complete ShaderMap", *GetFriendlyName());
		return;
	}

	if (GameThreadShaderMap)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::CacheGivenTypes);
		check(IsInGameThread());
		checkf(ShaderTypes.Num() == VFTypes.Num(), TEXT("The size of the shader type array and vertex factory type array must match."));
		checkf(PipelineTypes.Num() == ShaderTypes.Num(), TEXT("The size of the pipeline type array and shader type array must match.  Pass in null entries if pipelines are not used."));
		checkf(GetGameThreadCompilingShaderMapId() != 0, TEXT("Material is not prepared to compile yet.  Please call CacheShaders first."));

		TArray<FShaderCommonCompileJobPtr> CompileJobs;
		for (int i = 0; i < VFTypes.Num(); ++i)
		{
			const FVertexFactoryType* VFType = VFTypes[i];
			const FShaderPipelineType* PipelineType = PipelineTypes[i];
			const FShaderType* ShaderType = ShaderTypes[i];

			if (PipelineType)
			{
				FMeshMaterialShaderType::BeginCompileShaderPipeline(
					EShaderCompileJobPriority::ForceLocal,
					GetGameThreadCompilingShaderMapId(),
					0,
					GetShaderPlatform(),
					GameThreadShaderMap->GetPermutationFlags(),
					this,
					GameThreadShaderMap->GetCompilationOutput(),
					GameThreadPendingCompilerEnvironment,
					VFType,
					PipelineType,
					CompileJobs,
					GetDebugGroupName(),
					nullptr,
					nullptr);
			}
			else if (ShaderType->GetTypeForDynamicCast() == FShaderType::EShaderTypeForDynamicCast::Material)
			{
				const EShaderPermutationFlags ShaderPermutation = GameThreadShaderMap->GetPermutationFlags();
				const FMaterialCompilationOutput& CompilationOutput = GameThreadShaderMap->GetCompilationOutput();

				const uint32 CompilingShaderMapId = GetGameThreadCompilingShaderMapId();
				const FMaterialShaderType* MaterialShaderType = ShaderType->GetMaterialShaderType();

				for (int32 PermutationId = 0; PermutationId < ShaderType->GetPermutationCount(); ++PermutationId)
				{
					const bool bShaderShouldCompile = MaterialShaderType->ShouldCompilePermutation(GetShaderPlatform(), FCompilationShaderParameters(this, CompilationOutput), PermutationId, ShaderPermutation);
					if (!bShaderShouldCompile)
					{
						continue;
					}

					MaterialShaderType->BeginCompileShader(
						EShaderCompileJobPriority::ForceLocal,
						CompilingShaderMapId,
						PermutationId,
						this,
						GameThreadShaderMap->GetCompilationOutput(),
						GameThreadPendingCompilerEnvironment,
						GetShaderPlatform(),
						ShaderPermutation,
						CompileJobs,
						DebugGroupName,
						nullptr,
						nullptr);
				}
			}
			else if (ShaderType->GetTypeForDynamicCast() == FShaderType::EShaderTypeForDynamicCast::MeshMaterial)
			{
				const EShaderPermutationFlags ShaderPermutation = GameThreadShaderMap->GetPermutationFlags();
				const FMaterialCompilationOutput& CompilationOutput = GameThreadShaderMap->GetCompilationOutput();

				const FMeshMaterialShaderType* MeshMaterialShaderType = ShaderType->GetMeshMaterialShaderType();

				for (int32 PermutationId = 0; PermutationId < ShaderType->GetPermutationCount(); ++PermutationId)
				{
					const bool bShaderShouldCompile = MeshMaterialShaderType->ShouldCompilePermutation(GetShaderPlatform(), FCompilationShaderParameters(this, CompilationOutput), VFType, PermutationId, ShaderPermutation);
					if (!bShaderShouldCompile)
					{
						continue;
					}

					ShaderType->AsMeshMaterialShaderType()->BeginCompileShader(
						EShaderCompileJobPriority::ForceLocal,
						GetGameThreadCompilingShaderMapId(),
						PermutationId,
						GetShaderPlatform(),
						ShaderPermutation,
						this,
						GameThreadShaderMap->GetCompilationOutput(),
						GameThreadPendingCompilerEnvironment,
						VFType,
						CompileJobs,
						DebugGroupName,
						nullptr,
						nullptr);
				}
			}
		}

#if WITH_EDITOR
		// These jobs bypass FMaterialShaderMap::SubmitCompileJobs, which normally reports debug paths, so also report them here.
		UE::MaterialDebug::ReportShaderDebugInfoPath(*this, GetShaderPlatform());
#endif

		GShaderCompilingManager->SubmitJobs(CompileJobs, GetBaseMaterialPathName(), GameThreadShaderMap->GetDebugDescription());
	}
}

// Whether translating a material for ShaderPlatform should capture insights for the editor UI.
//
// Feature levels compiled for all materials are the editor's own plus, while a preview platform is active, the previewed
// one.  Check if the ShaderPlatform passed in matches one of those platforms, going through GShaderPlatformForFeatureLevel
// to remap from feature level to platform.  The goal is to avoid generating Insights for platforms compiled for stats only.
static bool ShouldCaptureMaterialInsights(EShaderPlatform ShaderPlatform)
{
	bool bShouldCapture = false;
	UMaterialInterface::IterateOverActiveFeatureLevels([&bShouldCapture, ShaderPlatform](ERHIFeatureLevel::Type FeatureLevel)
	{
		bShouldCapture |= (GShaderPlatformForFeatureLevel[FeatureLevel] == ShaderPlatform);
	});

	return bShouldCapture;
}

bool FMaterial::Translate(const FMaterialShaderMapId& InShaderMapId, const FStaticParameterSet& InStaticParameters, const ITargetPlatform* InTargetPlatform, FMaterialCompilationOutput& OutCompilationOutput, TRefCountPtr<FSharedShaderCompilerEnvironment>& OutMaterialEnvironment)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::Translate);
	FTranslateMaterialParams Params;
	Params.Material = this;
	Params.TargetPlatform = InTargetPlatform;
	Params.FeatureLevel = InShaderMapId.FeatureLevel;
	Params.QualityLevel = InShaderMapId.QualityLevel;
	Params.StaticParameters = &InStaticParameters;
	Params.PreviewExpression = GetMaterialGraphNodePreviewExpression();
	Params.PreviewOutputIndex = GetMaterialGraphNodePreviewOutputIndex();
	Params.bPreviewLinear = IsMaterialGraphPreviewLinear();
	Params.ShaderMapId = &InShaderMapId;
	Params.bAllowPixelDepthOffset = AllowPixelDepthOffset();
	Params.OutCompileErrors = &CompileErrors;
	Params.OutErrorExpressions = &ErrorExpressions;

	// MaterialInsights is an editor-only diagnostic payload, kept on the resource that produced it.  Skip during cook, skip
	// for resources that are never inspected (preview thumbnails), and skip shader platforms the editor has no way to display
	// (see ShouldCaptureMaterialInsights), typically those compiled only for stats.
	if (GetMaterialInterface() != nullptr && !IsRunningCookCommandlet() && ShouldWriteMaterialInsights() && (ShouldCaptureMaterialInsightsOnAnyPlatform() || ShouldCaptureMaterialInsights(GetShaderPlatform())))
	{
		// Discard whatever the previous translation captured; these insights describe this translation only.
		MaterialInsights = MakePimpl<FMaterialInsights>();
		Params.TargetInsights = MaterialInsights.Get();
	}

	return MaterialTranslation::TranslateMaterialToHLSL(Params, OutCompilationOutput, OutMaterialEnvironment);
}

/**
* Compiles this material for Platform
*
* @param ShaderMapId - the set of static parameters to compile
* @param Platform - the platform to compile for
* @param StaticParameterSet - static parameters
* @return - true if compile succeeded or was not necessary (shader map for ShaderMapId was found and was complete)
*/
bool FMaterial::BeginCompileShaderMap(
	const FMaterialShaderMapId& ShaderMapId, 
	const FStaticParameterSet &StaticParameterSet,
	EMaterialShaderPrecompileMode PrecompileMode,
	const ITargetPlatform* TargetPlatform)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::BeginCompileShaderMap);
	bool bSuccess = false;

	STAT(double MaterialCompileTime = 0);

	TRefCountPtr<FMaterialShaderMap> NewShaderMap = new FMaterialShaderMap();
	NewShaderMap->SetIsFromMaterialStats(IsUsedForMaterialStats());

	SCOPE_SECONDS_COUNTER(MaterialCompileTime);

	NewShaderMap->AssociateWithAsset(GetAssetPath());

	// Generate the material shader code.
	FMaterialCompilationOutput NewCompilationOutput;
	TRefCountPtr<FSharedShaderCompilerEnvironment> MaterialEnvironment;
	bSuccess = Translate(ShaderMapId, StaticParameterSet, TargetPlatform, NewCompilationOutput, MaterialEnvironment);
	// Before compiling or installing the translation: a DDC hit or a nested edit during translation can leave it stale.
	if (!ValidateCacheAttempt())
	{
		return false;
	}

	if(bSuccess)
	{
		FShaderCompileUtilities::GenerateBrdfHeaders((EShaderPlatform)GetShaderPlatform());
		FShaderCompileUtilities::ApplyDerivedDefines(*MaterialEnvironment, nullptr, (EShaderPlatform)GetShaderPlatform());

		{
			// Get this material's override floating point precision setting
			EMaterialFloatPrecisionMode MaterialFloatPrecisionMode = EMaterialFloatPrecisionMode::MFPM_Default;
			const UMaterialInterface* MaterialInterface = GetMaterialInterface();
			if (MaterialInterface)
			{
				MaterialFloatPrecisionMode = MaterialInterface->GetMaterial()->FloatPrecisionMode;
			}

			// Sets the floating point precision to be used for the PreshaderBuffer uniform. This is controlled via this material's floating point override set in the material editor
			EShaderPrecisionModifier::Type ParameterPrecision = (IsMobilePlatform((EShaderPlatform)GetShaderPlatform()) && MaterialFloatPrecisionMode == MFPM_Half_WithShaderParameters) ? EShaderPrecisionModifier::Half : EShaderPrecisionModifier::Float;
			// Mobile-preview: on D3D PCD3D_ES3_1 the constant buffer stays FP32 in memory, as D3D doesn't natively support half
			// types in uniform buffers (would need manual unpacking logic).  So to emulate the lower precision with minimal added
			// complexity, we round-trip the PreshaderBuffer floats through FFloat16 when the uniform buffer is filled.
			const bool bQuantizePreshaderToHalf = MaterialFloatPrecisionMode == MFPM_Half_WithShaderParameters
				&& ShouldEnableMobilePreviewHalfPrecision((EShaderPlatform)GetShaderPlatform());

			TArray<FShaderParametersMetadata*> UniformBufferStructs;
			if (NewCompilationOutput.UsesUniformTable())
			{
				UniformBufferStructs = NewCompilationOutput.UniformTable.CreateBufferStructs();
				NewCompilationOutput.UniformTable.PreshaderData.bQuantizePreshaderToHalf = bQuantizePreshaderToHalf;
			}
			else
			{
				UniformBufferStructs = NewCompilationOutput.UniformExpressionSet.CreateBufferStructs(ParameterPrecision);
				NewCompilationOutput.UniformExpressionSet.UniformPreshaderData.bQuantizePreshaderToHalf = bQuantizePreshaderToHalf;
			}

			SetupMaterialEnvironment(UniformBufferStructs, FMaterialUniformView(NewCompilationOutput), *MaterialEnvironment);
			for (FShaderParametersMetadata* UniformBufferStruct : UniformBufferStructs)
			{
				delete UniformBufferStruct;
			}
		}

		// we can ignore requests for synch compilation if we are compiling for a different platform than we're running, or we're a commandlet that doesn't render (e.g. cooker)
		const bool bCanIgnoreSynchronousRequirement = (TargetPlatform && !TargetPlatform->IsRunningPlatform()) || (IsRunningCommandlet() && !IsAllowCommandletRendering());
		// A client refuses to start without a complete map for the default and special engine materials, so those compile even here.
		const bool bSkipCompilationForODSC = !IsRequiredComplete() && GShaderCompilingManager->IsShaderCompilationSkipped();
		if (bSkipCompilationForODSC)
		{
			// Force compilation off.
			PrecompileMode = EMaterialShaderPrecompileMode::None;
		}
		else if (!bCanIgnoreSynchronousRequirement && RequiresSynchronousCompilation())
		{
			// Force sync compilation by material
			PrecompileMode = EMaterialShaderPrecompileMode::Synchronous;
		}
		else if (!GShaderCompilingManager->AllowAsynchronousShaderCompiling() && PrecompileMode != EMaterialShaderPrecompileMode::None)
		{
			// No support for background async compile
			PrecompileMode = EMaterialShaderPrecompileMode::Synchronous;
		}
		NewShaderMap->Compile(this, ShaderMapId, MaterialEnvironment, NewCompilationOutput, GetShaderPlatform(), PrecompileMode);

		// early in the startup we can save some time by compiling all special/default materials asynchronously, even if normally they are synchronous
		if (PrecompileMode == EMaterialShaderPrecompileMode::Synchronous && !PoolSpecialMaterialsCompileJobs())
		{
			// If this is a synchronous compile, assign the compile result to the output
			check(NewShaderMap->GetCompilingId() == 0u);
			if (NewShaderMap->CompiledSuccessfully())
			{
				NewShaderMap->FinalizeContent();
				SetGameThreadShaderMap(NewShaderMap);
			}
			else
			{
				SetGameThreadShaderMap(nullptr);
			}
		}
		else if (PrecompileMode == EMaterialShaderPrecompileMode::None && bSkipCompilationForODSC)
		{
			// We didn't perform a compile so do ODSC specific cleanup here.
			ReleaseGameThreadCompilingShaderMap();
			ReleaseRenderThreadCompilingShaderMap();

			NewShaderMap->ReleaseCompilingId();
			check(NewShaderMap->GetCompilingId() == 0u);

			// Tell the map it was successful even though we didn't compile shaders into.
			// This ensures the map will be saved and cooked out.
			NewShaderMap->SetCompiledSuccessfully(true);

			// We didn't compile any shaders but still assign the result
			NewShaderMap->FinalizeContent();
			SetGameThreadShaderMap(NewShaderMap);
		}
		else
		{
			SetGameThreadShaderMap(NewShaderMap->AcquireFinalizedClone());
		}
	}

	INC_FLOAT_STAT_BY(STAT_ShaderCompiling_MaterialCompiling,(float)MaterialCompileTime);
	INC_FLOAT_STAT_BY(STAT_ShaderCompiling_MaterialShaders,(float)MaterialCompileTime);

	return bSuccess;
}

#endif // WITH_EDITOR

#if WITH_EDITOR
void FMaterial::SubmitCompileJobs_GameThread(EShaderCompileJobPriority Priority)
{
	check(IsInGameThread());

	// A pending attempt the tracker owns has no compiling shader map yet; finishing it validates it and starts its compile. Other
	// pending attempts (full-map DDC loads) keep submitting nothing until they finish on their own, as before.
	if (PendingCacheAttempt && FMaterialAsyncCacheTracker::Get().IsPending(*this) && !FinishCacheShaders())
	{
		return;
	}

	if (GameThreadCompilingShaderMapId != 0u && GameThreadShaderMap)
	{
		const EShaderCompileJobPriority SubmittedPriority = GameThreadShaderMapSubmittedPriority;

		// To avoid as much useless work as possible, we make sure to submit our compile jobs only once per priority upgrade.
		if (GameThreadShaderMapSubmittedPriority == EShaderCompileJobPriority::None || Priority > SubmittedPriority)
		{
			check(GameThreadPendingCompilerEnvironment.IsValid());

			GameThreadShaderMapSubmittedPriority = Priority;
			GameThreadShaderMap->SubmitCompileJobs(GameThreadCompilingShaderMapId, this, GameThreadPendingCompilerEnvironment, Priority);
		}
	}
}

void FMaterial::SubmitCompileJobs_RenderThread(EShaderCompileJobPriority Priority) const
{
	check(IsInParallelRenderingThread());
	if (RenderingThreadCompilingShaderMapId != 0u && RenderingThreadShaderMap)
	{
		// std::atomic don't support enum class, so we have to make sure our cast assumptions are respected.
		static_assert((int8)EShaderCompileJobPriority::None == -1 && EShaderCompileJobPriority::Low < EShaderCompileJobPriority::ForceLocal, "Revise EShaderCompileJobPriority cast assumptions");
		EShaderCompileJobPriority SubmittedPriority = (EShaderCompileJobPriority)RenderingThreadShaderMapSubmittedPriority.load(std::memory_order_relaxed);

		// To avoid as much useless work as possible, we make sure to submit our compile jobs only once per priority upgrade.
		if (SubmittedPriority == EShaderCompileJobPriority::None || Priority > SubmittedPriority)
		{
			RenderingThreadShaderMapSubmittedPriority = (int8)Priority;
			RenderingThreadShaderMap->SubmitCompileJobs(RenderingThreadCompilingShaderMapId, this, RenderingThreadPendingCompilerEnvironment, Priority);
		}
	}
}
#endif // WITH_EDITOR

#if WITH_EDITOR
/** Returns the number of samplers used in this material, or -1 if the material does not have a valid shader map (compile error or still compiling). */
int32 FMaterialResource::GetSamplerUsage() const
{
	if (GetGameThreadShaderMap())
	{
		return GetGameThreadShaderMap()->GetMaxTextureSamplers();
	}

	return -1;
}
#endif // WITH_EDITOR

#if WITH_EDITOR
void FMaterialResource::GetUserInterpolatorUsage(uint32& NumUsedUVScalars, uint32& NumUsedCustomInterpolatorScalars) const
{
	NumUsedUVScalars = NumUsedCustomInterpolatorScalars = 0;

	if (const FMaterialShaderMap* ShaderMap = GetGameThreadShaderMap())
	{
		NumUsedUVScalars = ShaderMap->GetNumUsedUVScalars();
		NumUsedCustomInterpolatorScalars = ShaderMap->GetNumUsedCustomInterpolatorScalars();
	}
}

void FMaterialResource::GetEstimatedNumTextureSamples(uint32& VSSamples, uint32& PSSamples) const
{
	VSSamples = PSSamples = 0;
	if (const FMaterialShaderMap* ShaderMap = GetGameThreadShaderMap())
	{
		ShaderMap->GetEstimatedNumTextureSamples(VSSamples, PSSamples);
	}
}

uint32 FMaterialResource::GetEstimatedNumVirtualTextureLookups() const
{
	if (const FMaterialShaderMap* ShaderMap = GetGameThreadShaderMap())
	{
		return ShaderMap->GetEstimatedNumVirtualTextureLookups();
	}
	return 0;
}

void FMaterialResource::GetEstimatedLWCFuncUsages(FLWCUsagesArray& UsagesVS, FLWCUsagesArray& UsagesPS, FLWCUsagesArray& UsagesCS) const
{
	if (const FMaterialShaderMap* ShaderMap = GetGameThreadShaderMap())
	{
		ShaderMap->GetEstimatedLWCFuncUsages(UsagesVS, UsagesPS, UsagesCS);
	}
}

void FMaterialResource::GetEstimatedPrecisionUsage(uint32& OutHalfComponents, uint32& OutFullComponents) const
{
	OutHalfComponents = 0;
	OutFullComponents = 0;

	if (const FMaterialShaderMap* ShaderMap = GetGameThreadShaderMap())
	{
		ShaderMap->GetEstimatedPrecisionUsage(OutHalfComponents, OutFullComponents);
	}
}

#endif // WITH_EDITOR

#if WITH_EDITOR
uint64 FMaterial::GetReferencedTexturesHash() const
{
	FXxHash64Builder HashState;

	const TArray<TObjectPtr<UObject>>& ReferencedTextures = GetMatDefaultTextures();
	// Hash the names of the uniform expression textures to capture changes in their order or values resulting from material compiler code changes
	for (int32 TextureIndex = 0; TextureIndex < ReferencedTextures.Num(); TextureIndex++)
	{
		FString TextureName;

		if (ReferencedTextures[TextureIndex])
		{
			TextureName = ReferencedTextures[TextureIndex]->GetPathName();
		}

		HashState.Update(*TextureName, TextureName.NumBytesWithoutNull());
	}

	UMaterialShaderQualitySettings* MaterialShaderQualitySettings = UMaterialShaderQualitySettings::Get();
	if(MaterialShaderQualitySettings->HasPlatformQualitySettings(GetShaderPlatform(), QualityLevel))
	{
		MaterialShaderQualitySettings->GetShaderPlatformQualitySettings(GetShaderPlatform())->AppendToHashState(QualityLevel, HashState);
	}

	return HashState.Finalize().Hash;
}

uint64 FMaterial::GetExpressionIncludesHash() const
{
	FXxHash64Builder HashState;

	for (const FString& ExpressionIncludeFilePath : GetCachedExpressionData().EditorOnlyData->ExpressionIncludeFilePaths)
	{
		checkf(!ExpressionIncludeFilePath.IsEmpty(), TEXT("Expression include path is empty but it should have been previously validated."));

		const FShaderHash& FileHash = GetShaderFileHash(*ExpressionIncludeFilePath, GetShaderPlatform());
		HashState.Update(&FileHash.Hash, sizeof(FileHash.Hash));
	}

	return HashState.Finalize().Hash;
}

uint64 FMaterial::GetExternalCodeReferencesHash() const
{
	return GetCachedExpressionData().GetExternalCodeReferencesHash();
}
#endif // WITH_EDITOR

bool FMaterial::GetMaterialExpressionSource(FString& OutSource)
{
#if WITH_EDITOR
	const ITargetPlatform* TargetPlatform = nullptr;

	FMaterialShaderMapId ShaderMapId;
	BuildShaderMapId(ShaderMapId, TargetPlatform);
	FStaticParameterSet StaticParameterSet;
	GetStaticParameterSet(StaticParameterSet);

	FMaterialCompilationOutput NewCompilationOutput;
	TRefCountPtr<FSharedShaderCompilerEnvironment> MaterialEnvironment;
	const bool bSuccess = Translate(ShaderMapId, StaticParameterSet, TargetPlatform, NewCompilationOutput, MaterialEnvironment);

	if (bSuccess)
	{
		FString* Source = MaterialEnvironment->IncludeVirtualPathToContentsMap.Find(TEXT("/Engine/Generated/Material.ush"));
		if (Source)
		{
			OutSource = MoveTemp(*Source);

			// If we've succesfully translated using the new translator, let's compile w/ the old translator so we have source to compare against.
			if (ShaderMapId.bUsingNewHLSLGenerator)
			{
				ShaderMapId.bUsingNewHLSLGenerator = false;
				UE::MaterialBuild::RestoreForcedDynamicStaticSwitches(ShaderMapId, StaticParameterSet);

				// Translate_Legacy will fill out FMaterialInsights::Legacy_ShaderStringParameters
				FMaterialCompilationOutput LegacyNewCompilationOutput;
				TRefCountPtr<FSharedShaderCompilerEnvironment> LegacyMaterialEnvironment;
				FTranslateMaterialParams LegacyParams;
				LegacyParams.Material = this;
				LegacyParams.TargetPlatform = TargetPlatform;
				LegacyParams.FeatureLevel = ShaderMapId.FeatureLevel;
				LegacyParams.QualityLevel = GetQualityLevel();
				LegacyParams.StaticParameters = &StaticParameterSet;
				LegacyParams.ShaderMapId = &ShaderMapId;
				LegacyParams.bAllowPixelDepthOffset = AllowPixelDepthOffset();
				MaterialTranslation::TranslateMaterialToHLSL(LegacyParams, LegacyNewCompilationOutput, LegacyMaterialEnvironment);
			}

			if (CVarMaterialEdPreshaderDumpToHLSL.GetValueOnGameThread())
			{
				OutSource.AppendChar('\n');

				TMap<FString, uint32> ParameterReferences;
				FMaterialRenderContext MaterialContext(nullptr, *this, nullptr);
				UE::Shader::FPreshaderDataContext PreshaderContextBase(NewCompilationOutput.UniformExpressionSet.UniformPreshaderData);
				for (int32 PreshaderIndex = 0; PreshaderIndex < NewCompilationOutput.UniformExpressionSet.UniformPreshaders.Num(); PreshaderIndex++)
				{
					const FMaterialUniformPreshaderHeader& PreshaderHeader = NewCompilationOutput.UniformExpressionSet.UniformPreshaders[PreshaderIndex];

					UE::Shader::FPreshaderDataContext PreshaderContext(PreshaderContextBase, PreshaderHeader.OpcodeOffset, PreshaderHeader.OpcodeSize);
					FString PreshaderDebug = PreshaderGenerateDebugString(NewCompilationOutput.UniformExpressionSet, MaterialContext, PreshaderContext, &ParameterReferences);

					// If this is a numeric field, add a swizzle for it
					const TCHAR* SwizzleSuffix = TEXT("");
					if (((uint8)PreshaderHeader.Type >= (uint8)UE::Shader::EValueType::Float1 && (uint8)PreshaderHeader.Type <= (uint8)UE::Shader::EValueType::Float4) ||
						((uint8)PreshaderHeader.Type >= (uint8)UE::Shader::EValueType::Int1 && (uint8)PreshaderHeader.Type <= (uint8)UE::Shader::EValueType::Int4) ||
						((uint8)PreshaderHeader.Type >= (uint8)UE::Shader::EValueType::Bool1 && (uint8)PreshaderHeader.Type <= (uint8)UE::Shader::EValueType::Bool4))
					{
						UE::Shader::FType ShaderType(PreshaderHeader.Type);

						// First axis is offset, second axis is number of components (minus one)
						static const TCHAR* SwizzleTable[4][4] =
						{
							{ TEXT(".x"), TEXT(".xy"), TEXT(".xyz"), TEXT(".xyzw") },
							{ TEXT(".y"), TEXT(".yz"), TEXT(".yzw"), TEXT(".yzw?") },
							{ TEXT(".z"), TEXT(".zw"), TEXT(".zw?"), TEXT(".zw??") },
							{ TEXT(".w"), TEXT(".w?"), TEXT(".w??"), TEXT(".w???") },
						};
						SwizzleSuffix = SwizzleTable[PreshaderHeader.BufferOffset % 4][ShaderType.GetNumComponents() - 1];
					}

					OutSource.Appendf(TEXT("// PreshaderBuffer[%d]%s = %s\n"), PreshaderHeader.BufferOffset / 4, SwizzleSuffix, *PreshaderDebug);
				}

				// Sort parameter references by frequency
				TArray<FSetElementId> ParameterReferencesSort;
				ParameterReferencesSort.Reserve(ParameterReferences.Num());
				for (auto ParameterReferenceIt = ParameterReferences.CreateConstIterator(); ParameterReferenceIt; ++ParameterReferenceIt)
				{
					ParameterReferencesSort.Add(ParameterReferenceIt.GetId());
				}
				Algo::Sort(ParameterReferencesSort, [&ParameterReferences](const FSetElementId& A, const FSetElementId& B)
					{
						const auto& ParameterReferenceA = ParameterReferences.Get(A);
						const auto& ParameterReferenceB = ParameterReferences.Get(B);
						if (ParameterReferenceA.Value != ParameterReferenceB.Value)
						{
							// Descending count
							return ParameterReferenceA.Value > ParameterReferenceB.Value;
						}
						return ParameterReferenceA.Key < ParameterReferenceB.Key;
					});

				// Print parameter references
				OutSource.Append("\n// Preshader parameter reference counts:\n");

				for (int32 ParameterReferenceIndex = 0; ParameterReferenceIndex < ParameterReferencesSort.Num(); ++ParameterReferenceIndex)
				{
					const auto& ParameterReference = ParameterReferences.Get(ParameterReferencesSort[ParameterReferenceIndex]);
					OutSource.Appendf(TEXT("// Param[\"%s\"] = %d\n"), *ParameterReference.Key, ParameterReference.Value);
				}
			}
			return true;
		}
	}
	return false;
#else
	UE_LOGF(LogMaterial, Fatal,"Not supported.");
	return false;
#endif
}

void FMaterial::GetPreshaderStats(uint32& TotalParameters, uint32& TotalOps) const
{
	FPreshaderStats Stats;
	GetPreshaderStats(Stats);

	TotalParameters = Stats.NumParameters;
	TotalOps = Stats.NumOps;
}

void FMaterial::GetPreshaderStats(FPreshaderStats& OutStats) const
{
	OutStats = FPreshaderStats();

#if WITH_EDITOR
	const FMaterialShaderMap* ShaderMap = GetGameThreadShaderMap();
	if (ShaderMap)
	{
		const FMaterialCompilationOutput& CompilationOutput = ShaderMap->GetCompilationOutput();
		if (CompilationOutput.UsesUniformTable())
		{
			const FMaterialUniformTable& UniformTable = CompilationOutput.UniformTable;

			TArray<FString> PreshaderInstructions;
			UE::Preshader2::Print(UniformTable.PreshaderData, {}, PreshaderInstructions);

			OutStats.NumOutputs = CompilationOutput.NumPreshaderOutputs;
			OutStats.NumParameters = (uint32)UniformTable.NumericParameterSlots.Num();
			OutStats.NumOps = (uint32)(PreshaderInstructions.Num() + UniformTable.TextureValues.Num());
			OutStats.NumOpBytes = UniformTable.PreshaderData.Data.Num();
			return;
		}

		const FUniformExpressionSet& UniformExpressionSet = ShaderMap->GetUniformExpressionSet();

		// Original translator: one opcode block per output, walked by the stack machine's debug evaluator.
		FMaterialRenderContext MaterialContext(nullptr, *this, nullptr);
		UE::Shader::FPreshaderDataContext PreshaderContextBase(UniformExpressionSet.UniformPreshaderData);
		for (const FMaterialUniformPreshaderHeader& PreshaderHeader : UniformExpressionSet.UniformPreshaders)
		{
			UE::Shader::FPreshaderDataContext PreshaderContext(PreshaderContextBase, PreshaderHeader.OpcodeOffset, PreshaderHeader.OpcodeSize);
			PreshaderComputeDebugStats(UniformExpressionSet, MaterialContext, PreshaderContext, OutStats.NumParameters, OutStats.NumOps);

			OutStats.NumOpBytes += PreshaderHeader.OpcodeSize;
		}
		OutStats.NumOutputs += (uint32)UniformExpressionSet.UniformPreshaders.Num();

		// New translator: a single Preshader2 bytecode stream, preceded by a batch of direct parameter evaluations which
		// load parameters into the buffer without any bytecode.
		//
		// Note this is keyed off the original translator's header array being empty rather than off FPreshaderData::bPreshader2,
		// which is only set when the first opcode is emitted, and so is still false for a material with only direct parameter copies.
		if (UniformExpressionSet.UniformPreshaders.IsEmpty())
		{
			const uint32 NumParameterEvaluations = (uint32)UniformExpressionSet.UniformParameterEvaluations.Num();

			TArray<FString> Preshader2Instructions;
			UE::Preshader2::Print(UniformExpressionSet.UniformPreshaderData, {}, Preshader2Instructions);

			OutStats.NumOutputs += ShaderMap->GetCompilationOutput().NumPreshaderOutputs;
			OutStats.NumParameters += NumParameterEvaluations;
			OutStats.NumOps += Preshader2Instructions.Num();
			OutStats.NumOpBytes += UniformExpressionSet.UniformPreshaderData.Data.Num();
		}
	}
#else
	UE_LOGF(LogMaterial, Fatal,"GetPreshaderStats is only supported for WITH_EDITOR builds.");
#endif
}

#if WITH_EDITOR
/** Recompiles any materials in the EditorLoadedMaterialResources list if they are not complete. */
void FMaterial::UpdateEditorLoadedMaterialResources(EShaderPlatform InShaderPlatform)
{
	for (TSet<FMaterial*>::TIterator It(EditorLoadedMaterialResources); It; ++It)
	{
		FMaterial* CurrentMaterial = *It;
		if (!CurrentMaterial->GetGameThreadShaderMap() || !CurrentMaterial->GetGameThreadShaderMap()->IsComplete(CurrentMaterial, true))
		{
			CurrentMaterial->CacheShaders();
		}
	}
}
#endif // WITH_EDITOR

#if WITH_EDITOR
void FMaterial::GetShaderTypesForLayout(EShaderPlatform Platform, const FShaderMapLayout& Layout, FVertexFactoryType* VertexFactory, TArray<FDebugShaderTypeInfo>& OutShaderInfo) const
{
	GetShaderTypesForLayout(Layout, VertexFactory, OutShaderInfo);
}

void FMaterial::GetShaderTypesForLayout(const FShaderMapLayout& Layout, FVertexFactoryType* VertexFactory, TArray<FDebugShaderTypeInfo>& OutShaderInfo) const
{
	FDebugShaderTypeInfo DebugInfo;
	DebugInfo.VFType = VertexFactory;

	for (const FShaderLayoutEntry& Shader : Layout.Shaders)
	{
		if (ShouldCache(Shader.ShaderType, VertexFactory))
		{
			DebugInfo.ShaderTypes.Add(Shader.ShaderType);
		}
	}

	for (const FShaderPipelineType* Pipeline : Layout.ShaderPipelines)
	{
		if (ShouldCachePipeline(Pipeline, VertexFactory))
		{
			FDebugShaderPipelineInfo PipelineInfo;
			PipelineInfo.Pipeline = Pipeline;

			for (const FShaderType* Type : Pipeline->GetStages())
			{
				PipelineInfo.ShaderTypes.Add((FShaderType*)Type);
			}

			DebugInfo.Pipelines.Add(PipelineInfo);
		}
	}

	OutShaderInfo.Add(DebugInfo);
}

// Deprecated in 5.7
void FMaterial::GetShaderTypes(EShaderPlatform Platform, const FPlatformTypeLayoutParameters& LayoutParams, TArray<FDebugShaderTypeInfo>& OutShaderInfo) const
{
	GetShaderTypes(LayoutParams, OutShaderInfo, FConservativeShaderParameters(this));
}

void FMaterial::GetShaderTypes(const FPlatformTypeLayoutParameters& LayoutParams, TArray<FDebugShaderTypeInfo>& OutShaderInfo) const
{
	const FConservativeShaderParameters MaterialParameters(this);
	GetShaderTypes(LayoutParams, OutShaderInfo, MaterialParameters);
}

void FMaterial::GetShaderTypes(const FPlatformTypeLayoutParameters& LayoutParams, TArray<FDebugShaderTypeInfo>& OutShaderInfo, const FMaterialShaderParameters& InParameters) const
{
	const FMaterialShaderMapLayout& Layout = AcquireMaterialShaderMapLayout(GetShaderPlatform(), GetShaderPermutationFlags(LayoutParams), InParameters);
	GetShaderTypesForLayout(Layout, nullptr, OutShaderInfo);

	for (const FMeshMaterialShaderMapLayout& MeshLayout : Layout.MeshShaderMaps)
	{
		GetShaderTypesForLayout(MeshLayout, MeshLayout.VertexFactoryType, OutShaderInfo);
	}
}

#endif

#if WITH_EDITOR
void FMaterialShaderParametersBase::SetupPrecisionCompileEnvironment(EShaderPlatform ShaderPlatform, FShaderCompilerEnvironment& OutEnvironment) const
{
	bool bFullFloatPrecision = false;
	bool bFullPrecisionInMaterial = false;
	FMaterial::GetOutputPrecision(ShaderPlatform, FloatPrecisionMode, bFullFloatPrecision, bFullPrecisionInMaterial);
	if (bFullFloatPrecision)
	{
		OutEnvironment.CompilerFlags.Add(CFLAG_ForceFullFloatPrecision);
	}
}

void FMaterialShaderParametersBase::Save(FCbWriter& Writer) const
{
	Writer.AddBinary(FMemoryView(this, sizeof(*this)));
}

bool FMaterialShaderParametersBase::TryLoad(FCbFieldView Field)
{
	*this = FMaterialShaderParametersBase();

	FMemoryView MemoryView = Field.AsBinaryView();
	if (Field.HasError() || MemoryView.GetSize() != sizeof(*this))
	{
		return false;
	}
	FMemory::Memcpy(this, MemoryView.GetData(), sizeof(*this));
	return true;
}

bool LoadFromCompactBinary(FCbFieldView Field, FMaterialShaderParametersBase& OutValue)
{
	return OutValue.TryLoad(Field);
}

void FConservativeShaderParameters::Record(FMaterialKeyGeneratorContext& Context)
{
	Context.Record("MaterialShaderParametersBase", static_cast<FMaterialShaderParametersBase&>(*this));
	Context.Record("MaterialShaderTags", MaterialShaderTags);
}

int32 FMaterialCompilationOutput::FindOrAddUserSceneTexture(FName UserSceneTexture)
{
	FScriptName UserSceneTextureScript(UserSceneTexture);
	int32 FoundIndex = UserSceneTextureInputs.Find(UserSceneTextureScript);
	if (FoundIndex != INDEX_NONE)
	{
		return FoundIndex + PPI_UserSceneTexture0;
	}

	if (UserSceneTextureInputs.Num() < kPostProcessMaterialInputCountMax)
	{
		FoundIndex = UserSceneTextureInputs.Num();
		UserSceneTextureInputs.Add(UserSceneTextureScript);
		return FoundIndex + PPI_UserSceneTexture0;
	}
	return INDEX_NONE;
}

int32 FMaterialCompilationOutput::FindUserSceneTexture(FName UserSceneTexture) const
{
	FScriptName UserSceneTextureScript(UserSceneTexture);
	int32 FoundIndex = UserSceneTextureInputs.Find(UserSceneTextureScript);
	if (FoundIndex != INDEX_NONE)
	{
		return FoundIndex + PPI_UserSceneTexture0;
	}
	return INDEX_NONE;
}

int32 FMaterialCompilationOutput::GetNumPostProcessInputsUsed() const
{
	// Check how many post process inputs are used in the mask (SceneTexture nodes explicitly referencing PostProcessInput0-6)
	int32 NumPostProcessInputs = 0;
	for (int32 InputIndex = 0; InputIndex < kPostProcessMaterialInputCountMax; InputIndex++)
	{
		if (IsSceneTextureUsed((ESceneTextureId)(PPI_PostProcessInput0 + InputIndex)))
		{
			NumPostProcessInputs++;
		}
	}

	// Add any UserSceneTexture inputs, which take up any remaining unused input slots
	return NumPostProcessInputs + UserSceneTextureInputs.Num();
}


FString DescribeCompilationShaderParametersDifferences(const FMaterial* InMaterial, const FCompilationShaderParameters& InCompilationParams)
{
	const FConservativeShaderParameters ConservativeParams(InMaterial);
	return DescribeShaderParameterDifferences(ConservativeParams, InCompilationParams, TEXT("Conservative Parameters"), TEXT("Compilation Parameters"));
}

FString DescribeShaderParameterDifferences(
	const FMaterialShaderParametersBase& A,
	const FMaterialShaderParametersBase& B,
	const TCHAR* LabelA,
	const TCHAR* LabelB)
{
	TStringBuilder<2048> Result;
	int32 DiffCount = 0;

#define COMPARE_BOOL(Field) \
    if (A.Field != B.Field) \
    { \
        Result.Appendf(TEXT("  DIFF [%s]: %s=%s vs %s=%s\n"), TEXT(#Field), LabelA, A.Field ? TEXT("true") : TEXT("false"), LabelB, B.Field ? TEXT("true") : TEXT("false")); \
        ++DiffCount; \
    }

#define COMPARE_INT(Field) \
    if (A.Field != B.Field) \
    { \
        Result.Appendf(TEXT("  DIFF [%s]: %s=%d vs %s=%d\n"), TEXT(#Field), LabelA, (int32)A.Field, LabelB, (int32)B.Field); \
        ++DiffCount; \
    }

	// --- Scalar / Enum fields ---
	COMPARE_INT(MaterialDomain);
	COMPARE_INT(BlendMode);
	COMPARE_INT(FeatureLevel);
	COMPARE_INT(QualityLevel);
	COMPARE_INT(PreshaderGap);
	COMPARE_INT(BlendableLocation);
	COMPARE_INT(NumCustomizedUVs);
	COMPARE_INT(StencilCompare);
	COMPARE_INT(NumMaterialCacheTags);

	if (A.ShadingModels != B.ShadingModels)
	{
		Result.Appendf(TEXT("  DIFF [ShadingModels]: %s=0x%X vs %s=0x%X\n"),
			LabelA, A.ShadingModels.GetShadingModelField(),
			LabelB, B.ShadingModels.GetShadingModelField());
		++DiffCount;
	}

	// --- 16-bit packed flags ---
	COMPARE_BOOL(bIsUsedWithStaticMesh);
	COMPARE_BOOL(bIsTranslucentSurfaceLighting);
	COMPARE_BOOL(bHasFirstPersonInterpolation);
	COMPARE_BOOL(bIsSubstrateMaterial);
	COMPARE_BOOL(bUsesTemporalResponsiveness);
	COMPARE_BOOL(bUsesMotionVectorWorldOffset);
	COMPARE_BOOL(bSamplesMaterialCache);
	COMPARE_BOOL(bHasMaterialCacheOutput);
	COMPARE_BOOL(bIsUsedWithMeshDeformer);
	COMPARE_BOOL(bIsUsedWithInstancedSkinnedMesh);

	// --- 64-bit packed flags: General ---
	COMPARE_BOOL(bIsDefaultMaterial);
	COMPARE_BOOL(bIsSpecialEngineMaterial);
	COMPARE_BOOL(bIsMasked);
	COMPARE_BOOL(bIsDitherMasked);
	COMPARE_BOOL(bIsTwoSided);
	COMPARE_BOOL(bIsThinSurface);
	COMPARE_BOOL(bIsDistorted);
	COMPARE_BOOL(bShouldCastDynamicShadows);
	COMPARE_BOOL(bWritesEveryPixel);
	COMPARE_BOOL(bWritesEveryPixelShadowPass);
	COMPARE_BOOL(bWritesEveryPixelForNullPixelShaderVF);
	COMPARE_INT(OITWeights);

	// --- Property connected flags ---
	COMPARE_BOOL(bHasDiffuseAlbedoConnected);
	COMPARE_BOOL(bHasF0Connected);
	COMPARE_BOOL(bHasBaseColorConnected);
	COMPARE_BOOL(bHasNormalConnected);
	COMPARE_BOOL(bHasRoughnessConnected);
	COMPARE_BOOL(bHasSpecularConnected);
	COMPARE_BOOL(bHasMetallicConnected);
	COMPARE_BOOL(bHasEmissiveColorConnected);
	COMPARE_BOOL(bHasAmbientOcclusionConnected);
	COMPARE_BOOL(bHasAnisotropyConnected);

	// --- Mesh modification flags ---
	COMPARE_BOOL(bIsTessellationEnabled);
	COMPARE_BOOL(bHasDisplacementConnected);
	COMPARE_BOOL(bHasVertexPositionOffsetConnected);
	COMPARE_BOOL(bHasPixelDepthOffsetConnected);
	COMPARE_BOOL(bMaterialMayModifyMeshPosition);

	// --- Usage flags (bIsUsedWith*) ---
	COMPARE_BOOL(bIsUsedWithStaticLighting);
	COMPARE_BOOL(bIsUsedWithParticleSprites);
	COMPARE_BOOL(bIsUsedWithMeshParticles);
	COMPARE_BOOL(bIsUsedWithNiagaraSprites);
	COMPARE_BOOL(bIsUsedWithNiagaraMeshParticles);
	COMPARE_BOOL(bIsUsedWithNiagaraRibbons);
	COMPARE_BOOL(bIsUsedWithLandscape);
	COMPARE_BOOL(bIsUsedWithBeamTrails);
	COMPARE_BOOL(bIsUsedWithSplineMeshes);
	COMPARE_BOOL(bIsUsedWithSkeletalMesh);
	COMPARE_BOOL(bIsUsedWithMorphTargets);
	COMPARE_BOOL(bIsUsedWithAPEXCloth);
	COMPARE_BOOL(bIsUsedWithGeometryCache);
	COMPARE_BOOL(bIsUsedWithGeometryCollections);
	COMPARE_BOOL(bIsUsedWithHairStrands);
	COMPARE_BOOL(bIsUsedWithWater);
	COMPARE_BOOL(bIsUsedWithInstancedStaticMeshes);
	COMPARE_BOOL(bIsUsedWithLidarPointCloud);
	COMPARE_BOOL(bIsUsedWithVirtualHeightfieldMesh);
	COMPARE_BOOL(bIsUsedWithNeuralNetworks);
	COMPARE_BOOL(bIsUsedWithNanite);
	COMPARE_BOOL(bIsUsedWithVoxels);
	COMPARE_BOOL(bIsUsedWithCurves);
	COMPARE_BOOL(bIsUsedWithNaniteAssemblies);
	COMPARE_BOOL(bIsUsedWithGridSampleGrass);
	COMPARE_BOOL(bIsUsedWithVolumetricCloud);
	COMPARE_BOOL(bIsUsedWithHeterogeneousVolumes);

	// --- Misc flags ---
	COMPARE_BOOL(bIsTranslucencyWritingVelocity);
	COMPARE_BOOL(bIsTranslucencyWritingCustomDepth);
	COMPARE_BOOL(bIsDitheredLODTransition);
	COMPARE_BOOL(bHasPerInstanceCustomData);
	COMPARE_BOOL(bHasPerInstanceRandom);
	COMPARE_BOOL(bHasVertexInterpolator);
	COMPARE_BOOL(bHasRuntimeVirtualTextureOutput);
	COMPARE_BOOL(bIsStencilTestEnabled);
	COMPARE_BOOL(bIsTranslucencySurface);
	COMPARE_BOOL(bShouldDisableDepthTest);
	COMPARE_BOOL(bHasRenderTracePhysicalMaterialOutput);
	COMPARE_BOOL(bIsMobileSeparateTranslucencyEnabled);
	COMPARE_BOOL(bAlwaysEvaluateWorldPositionOffset);
	COMPARE_BOOL(bDisablePreExposureScale);
	COMPARE_BOOL(bAllowVariableRateShading);

#undef COMPARE_BOOL
#undef COMPARE_INT

	if (DiffCount == 0)
	{
		// Make sure no additional properties have been added which have been missed here.
		if (FMemory::Memcmp(&A, &B, sizeof(FMaterialShaderParametersBase)) == 0)
		{
			Result.Appendf(TEXT("FMaterialShaderParametersBase: %s and %s are identical."), LabelA, LabelB);
		}
		else
		{
			Result.Appendf(TEXT("FMaterialShaderParametersBase: %s and %s are different but properties are missing from DescribeShaderParameterDifferences ."), LabelA, LabelB);
		}
	}
	else
	{
		Result.Appendf(TEXT("FMaterialShaderParametersBase: %d difference(s) between %s and %s."), DiffCount, LabelA, LabelB);
	}

	return FString(Result);
}

const TArray<TObjectPtr<UObject>>& FEditorMaterialResourceBase::GetMatDefaultTextures() const
{
	return ReferencedTextures;
}

int32 FEditorMaterialResourceBase::GetMatDefaultTextureIdx(TObjectPtr<UObject> InTexture) const
{
	return ReferencedTextures.Find(InTexture);
}

TObjectPtr<UObject> FEditorMaterialResourceBase::GetMatDefaultTextureAtIdx(const int32 InIdx) const
{
	if (!ensureAlwaysMsgf(ReferencedTextures.IsValidIndex(InIdx), TEXT("Invalid texture Idx %d requested from Array with %d Elements."), InIdx, ReferencedTextures.Num()))
	{
		return nullptr;
	}

	return ReferencedTextures[InIdx];
}

TArrayView<const TObjectPtr<UObject>> FEditorMaterialResourceBase::GetReferencedTextures() const
{
	return ReferencedTextures;
}

TConstArrayView<TObjectPtr<UObject>> FEditorMaterialResourceBase::GetReferencedTextureCollections() const
{
	return MakeArrayView(ReferencedTextureCollections);
}

// Helper class for getting translation output from a Material/Material Instance.
class FDebugShaderInfoMaterialResource : public FMaterialResource
{
public:
	FDebugShaderInfoMaterialResource(UMaterial* InMat, UMaterialInstance* InMatInstance, const ERHIFeatureLevel::Type FeatureLevel, const EShaderPlatform ShaderPlatform,
		const EMaterialQualityLevel::Type QualityLevel)
		: FMaterialResource()
	{
		SetMaterial(InMat);
		SetMaterialInstance(InMatInstance);

		SetQualityLevelProperties(ShaderPlatform, QualityLevel);
	}

	virtual ~FDebugShaderInfoMaterialResource() = default;

	// OutErrors, when given, receives the translation errors. TargetPlatform selects the shader map id the cook builds.
	bool TryBuildCompilationOutput(FMaterialCompilationOutput& OutCompilationOutput, TArray<FString>* OutErrors = nullptr, const ITargetPlatform* TargetPlatform = nullptr)
	{
		FStaticParameterSet UsedStaticParams;

		if (MaterialInstance)
		{
			MaterialInstance->GetStaticParameterValues(UsedStaticParams);
		}
		else if (Material)
		{
			Material->GetStaticParameterValues(UsedStaticParams);
		}
		else
		{
			UE_LOGF(LogMaterial, Error, "FDebugShaderInfoMaterialResource created without Material or MaterialInstance");
			return false;
		}

		FMaterialShaderMapId ShaderMapId;
		BuildShaderMapId(ShaderMapId, TargetPlatform);

		// This path stays deliberately MIR-only rather than routing through the shared dispatch in
		// TranslateMaterialToHLSL: it gates no content and only estimates a shader layout.
		// TODO: Handle DDC Key creation once new translator supports it
		if (ShaderMapId.bUsingNewHLSLGenerator)
		{
			// Everything else this material needs is derived from the resource itself, so the remaining
			// fields stay null: no preview expression and no insights.
			FTranslateMaterialParams TranslateParams;
			TranslateParams.Material = this;
			TranslateParams.TargetPlatform = TargetPlatform;
			TranslateParams.FeatureLevel = ShaderMapId.FeatureLevel;
			TranslateParams.QualityLevel = GetQualityLevel();
			TranslateParams.StaticParameters = &UsedStaticParams;
			TranslateParams.bAllowPixelDepthOffset = AllowPixelDepthOffset();
			TranslateParams.OutCompileErrors = OutErrors;

			MIR::FModule Module;
			return MaterialTranslation::TranslateMaterialToMIR(TranslateParams, Module, OutCompilationOutput);
		}
		else
		{
			FUtf8String MaterialTranslationDDCKeyString = GetMaterialShaderMapKeyString(ShaderMapId, FConservativeShaderParameters(this), GetShaderPlatform(), false);
			// A translator is single use, and a derived data cache entry that fails validation asks for a fresh one that skips the cache.
			auto Translate = [this, &OutCompilationOutput, &UsedStaticParams, &ShaderMapId, TargetPlatform, &MaterialTranslationDDCKeyString](bool bDisableDDC)
			{
				FHLSLMaterialTranslator MaterialTranslator(this, OutCompilationOutput, UsedStaticParams, GetShaderPlatform(), GetQualityLevel(), ShaderMapId.FeatureLevel, TargetPlatform, &ShaderMapId.SubstrateCompilationConfig, MaterialTranslationDDCKeyString);
				return MaterialTranslator.Translate(bDisableDDC);
			};
			EHLSLMaterialTranslatorResult Result = Translate(false);
			if (Result == EHLSLMaterialTranslatorResult::RetryWithoutDDC)
			{
				OutCompilationOutput = FMaterialCompilationOutput();
				Result = Translate(true);
			}
			if (OutErrors)
			{
				*OutErrors = GetCompileErrors();
			}

			return Result == EHLSLMaterialTranslatorResult::Success;
		}
	}

};

TArray<FDebugShaderTypeInfo> GetShadersUsingCompilationParameters_GameThread(UMaterialInterface* InMaterial, const EShaderPlatform InShaderPlatform)
{
	UMaterialInstance* Inst = Cast<UMaterialInstance>(InMaterial);
	FPlatformTypeLayoutParameters LayoutParams;
	LayoutParams.InitializeForPlatform(nullptr);

	FMaterialResource* Resource = InMaterial->GetMaterialResource(InShaderPlatform);

	if (Resource)
	{
		if (Resource->IsGameThreadShaderMapComplete())
		{
			const FMaterialShaderMap* ShaderMap = Resource->GetGameThreadShaderMap();
			const FMaterialCompilationOutput& CompOutput = ShaderMap->GetCompilationOutput();

			TArray<FDebugShaderTypeInfo> ShaderTypeInfos;
			Resource->GetShaderTypes(LayoutParams, ShaderTypeInfos, FCompilationShaderParameters(Resource, CompOutput));

			return ShaderTypeInfos;
		}

	}
	UMaterial* BaseMaterial = InMaterial->GetMaterial();
	FDebugShaderInfoMaterialResource ShaderInfoResource(BaseMaterial, Inst, GMaxRHIFeatureLevel, InShaderPlatform, EMaterialQualityLevel::Num);

	FMaterialCompilationOutput CompOutput;
	const bool bValidOutput = ShaderInfoResource.TryBuildCompilationOutput(CompOutput);

	TArray<FDebugShaderTypeInfo> ShaderTypeInfos;
	if (bValidOutput)
	{
		ShaderInfoResource.GetShaderTypes(LayoutParams, ShaderTypeInfos, FCompilationShaderParameters(&ShaderInfoResource, CompOutput));
	}
	else
	{
		UE_LOGF(LogMaterial, Display, ("Failed to translate material resource (in %ls hierarchy) for Compilation Output. Returning Conservative Shader Layout"),
			*ShaderInfoResource.GetFriendlyName());

		ShaderInfoResource.GetShaderTypes(LayoutParams, ShaderTypeInfos, FConservativeShaderParameters(&ShaderInfoResource));
	}

	return ShaderTypeInfos;
}

bool ForEachMaterialShaderInLayout_GameThread(
	UMaterialInterface* InMaterial,
	const EShaderPlatform InShaderPlatform,
	const EMaterialQualityLevel::Type InQualityLevel,
	const ITargetPlatform* InTargetPlatform,
	const FMaterialShaderMap* InCompiledShaderMap,
	TArray<FString>& OutErrors,
	TFunctionRef<void(const FVertexFactoryType* VertexFactoryType, const FShaderType* ShaderType, const FShaderPipelineType* PipelineType, int32 PermutationId)> Visitor)
{
	OutErrors.Reset();

	FDebugShaderInfoMaterialResource ShaderInfoResource(InMaterial->GetMaterial(), Cast<UMaterialInstance>(InMaterial), FDataDrivenShaderPlatformInfo::GetMaxFeatureLevel(InShaderPlatform), InShaderPlatform, InQualityLevel);

	FMaterialCompilationOutput TranslatedOutput;
	if (!InCompiledShaderMap && !ShaderInfoResource.TryBuildCompilationOutput(TranslatedOutput, &OutErrors, InTargetPlatform))
	{
		if (OutErrors.IsEmpty())
		{
			OutErrors.Add(FString::Printf(TEXT("Failed to translate material %s."), *ShaderInfoResource.GetFriendlyName()));
		}
		return false;
	}

	FPlatformTypeLayoutParameters LayoutParams;
	LayoutParams.InitializeForPlatform(InTargetPlatform);

	// The editor adds IsODSCOnly to every permutation, for shaders it compiles on demand; a cook for a target platform does not.
	EShaderPermutationFlags PermutationFlags = GetShaderPermutationFlags(LayoutParams);
	if (InTargetPlatform)
	{
		EnumRemoveFlags(PermutationFlags, EShaderPermutationFlags::IsODSCOnly);
	}

	const FMaterialCompilationOutput& CompilationOutput = InCompiledShaderMap ? InCompiledShaderMap->GetCompilationOutput() : TranslatedOutput;
	FCompilationShaderParameters MaterialParameters(&ShaderInfoResource, CompilationOutput);
	// The parameters read the material cache tag count off the resource's shader map, which this resource has none of.
	MaterialParameters.NumMaterialCacheTags = (int8)FMaterialUniformView(CompilationOutput).GetMaterialCacheTagStacks().Num();
	const FMaterialShaderMapLayout& Layout = AcquireMaterialShaderMapLayout(InShaderPlatform, PermutationFlags, MaterialParameters);
	FMaterialShaderMapId ShaderMapId;
	if (InCompiledShaderMap)
	{
		ShaderMapId = InCompiledShaderMap->GetShaderMapId();
	}
	else
	{
		ShaderInfoResource.BuildShaderMapId(ShaderMapId, InTargetPlatform);
	}
	ForEachShaderInMaterialShaderMapLayout(ShaderInfoResource, InShaderPlatform, Layout, ShaderMapId, Visitor);
	return true;
}

EMaterialQualityLevel::Type GetMaterialQualityLevelForCooking(UMaterialInterface* InShaderMapOwner, const EShaderPlatform InShaderPlatform, const EMaterialQualityLevel::Type InQualityLevel)
{
	if (InQualityLevel >= EMaterialQualityLevel::Num)
	{
		return EMaterialQualityLevel::Num;
	}

	TArray<bool, TInlineAllocator<EMaterialQualityLevel::Num>> QualityLevelsUsed;
	InShaderMapOwner->GetQualityLevelUsageForCooking(QualityLevelsUsed, InShaderPlatform);
	return QualityLevelsUsed[InQualityLevel] ? InQualityLevel : EMaterialQualityLevel::Num;
}

namespace UE::MaterialDebug
{
	static bool IsReportingEnabled()
	{
		return GShaderCompilingManager && GShaderCompilingManager->GetDumpShaderDebugInfo() == FShaderCompilingManager::EDumpShaderDebugInfo::Always;
	}

	void ReportShaderDebugInfoPath(const FMaterial& Material, EShaderPlatform ShaderPlatform)
	{
		// Ignore transient editor materials (preview or stats materials), to avoid spam during edits.  Also don't bother for cooks.
		if (!IsReportingEnabled() || Material.IsPreview() || !Material.IsPersistent() || IsRunningCookCommandlet())
		{
			return;
		}

		// Matches the layout the compile jobs use: <debug root>/<platform>/<unique asset name>/<quality>.
		UE_LOGF(LogMaterial, Display, "Shader debug info: %ls/%ls/%ls",
			*GShaderCompilingManager->GetAbsoluteShaderDebugInfoDirectory(),
			*FDataDrivenShaderPlatformInfo::GetName(ShaderPlatform).ToString(),
			*Material.GetDebugGroupName());
	}
}
#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
