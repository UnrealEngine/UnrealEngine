// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	MaterialSharedBuild.cpp: Editor material compilation, translation, and
	debug/inspection utilities.
=============================================================================*/

#include "Materials/MaterialSharedBuild.h"

#include "Algo/AnyOf.h"
#include "Algo/Sort.h"
#include "ComponentRecreateRenderStateContext.h"
#include "Components/PrimitiveComponent.h"
#include "Cooker/CookDependency.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Engine/Engine.h"
#include "Engine/RendererSettings.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "MaterialCachedData.h"
#include "MaterialDomain.h"
#include "MaterialShaderQualitySettings.h"
#include "MaterialShared.h"
#include "MaterialSharedPrivate.h"
#include "Materials/HLSLMaterialTranslator.h"
#include "Materials/Material.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialBuildHost.h"
#include "Materials/MaterialExpressionBreakMaterialAttributes.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialHost.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialRenderProxy.h"
#include "Materials/MaterialShaderMapLayout.h"
#include "Materials/MaterialUpdateContext.h"
#include "Materials/Translation/MaterialTranslator.h"
#include "Materials/Translation/MaterialTranslatorDDC.h"
#include "MeshMaterialShader.h"
#include "MeshMaterialShaderType.h"
#include "Misc/AsciiSet.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/ScopeRWLock.h"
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
#include "UObject/ICookInfo.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/UObjectIterator.h"

#if WITH_EDITOR
#include "MIR/MIRModule.h"
#include "MaterialAsyncCacheTracker.h"
#include "MaterialCacheAttemptValidation.h"
#include "MaterialKeyGeneratorContext.h"
#include "Materials/MaterialInsights.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RHIShaderFormatDefinitions.inl"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Shader/Preshader2Build.h"
#include "Shader/PreshaderDebug.h"
#include "Shader/PreshaderEvaluate.h"
#endif

#if WITH_EDITOR
static_assert(UE::Materials::MaxPostProcessMaterialInputs == kPostProcessMaterialInputCountMax,
	"UE::Materials::MaxPostProcessMaterialInputs must match kPostProcessMaterialInputCountMax");
#endif

#define LOCTEXT_NAMESPACE "MaterialShared"

// defined in RenderAssets (Material.cpp)
RENDERASSETS_API bool PoolSpecialMaterialsCompileJobs();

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

#if WITH_EDITORONLY_DATA
//Reorder the output index for any FExpressionInput connected to a UMaterialExpressionBreakMaterialAttributes.
//If the order of pins in the material results or the make/break attributes nodes changes
//then the OutputIndex stored in any FExpressionInput coming from UMaterialExpressionBreakMaterialAttributes will be wrong and needs reordering.
void DoMaterialAttributeReorder(FExpressionInput* Input, const FPackageFileVersion& UEVer, int32 RenderObjVer, int32 UE5MainVer)
{
	if (Input && Input->Expression && Input->Expression->IsA(UMaterialExpressionBreakMaterialAttributes::StaticClass()))
	{
		if (UEVer < VER_UE4_MATERIAL_ATTRIBUTES_REORDERING)
		{
			switch (Input->OutputIndex)
			{
			case 4: Input->OutputIndex = 7; break;
			case 5: Input->OutputIndex = 4; break;
			case 6: Input->OutputIndex = 5; break;
			case 7: Input->OutputIndex = 6; break;
			}
		}

		if (UEVer < VER_UE4_FIX_REFRACTION_INPUT_MASKING && Input->OutputIndex == 13)
		{
			Input->Mask = 1;
			Input->MaskR = 1;
			Input->MaskG = 1;
			Input->MaskB = 1;
			Input->MaskA = 0;
		}

		// closest version to the clear coat change
		if (UEVer < VER_UE4_ADD_ROOTCOMPONENT_TO_FOLIAGEACTOR && Input->OutputIndex >= 12)
		{
			Input->OutputIndex += 2;
		}

		if (RenderObjVer < FRenderingObjectVersion::AnisotropicMaterial)
		{
			int32 OutputIdx = Input->OutputIndex;

			if (OutputIdx >= 4)
			{
				++Input->OutputIndex;
			}

			if (OutputIdx >= 8)
			{
				++Input->OutputIndex;
			}
		}

		if (UE5MainVer < FUE5MainStreamObjectVersion::RemovingTessellationParameters)
		{
			// Removing MP_WorldDisplacement (11) and MP_TessellationMultiplier (12)
			if (Input->OutputIndex == 11 || Input->OutputIndex == 12)
			{
				Input->Expression = nullptr;
			}
			else if (Input->OutputIndex >= 13)
			{
				Input->OutputIndex -= 2;
			}
		}
	}
}
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
class FMaterialDumpDebugInfoExecHelper : public FSelfRegisteringExec
{
	virtual bool Exec_Editor(class UWorld* InWorld, const TCHAR* Cmd, FOutputDevice& Ar) override
	{
		if (FParse::Command(&Cmd, TEXT("material dumpdebuginfo")))
		{
			FString RequestedMaterialName(FParse::Token(Cmd, 0));

			if (RequestedMaterialName.Len() > 0)
			{
				for (TObjectIterator<UMaterialInterface> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
				{
					UMaterialInterface* Material = *It;
					if (Material && Material->GetName() == RequestedMaterialName)
					{
						Material->DumpDebugInfo(Ar);
						break;
					}
				}
				return true;
			}
		}
		return false;
	}
};
static FMaterialDumpDebugInfoExecHelper GMaterialDumpDebugInfoExecHelper;

static FDelayedAutoRegisterHelper GBlockedMaterialDebugDelegateRegister(EDelayedRegisterRunPhase::StartOfEnginePreInit, []
	{
		UE::Cook::FDelegates::PackageBlocked.AddLambda([](const UObject* Obj, FStringBuilderBase& OutDebugInfo)
			{
				const UMaterialInterface* MaterialInterface = Cast<UMaterialInterface>(Obj);
				if (MaterialInterface)
				{
					MaterialInterface->AppendCompileStateDebugInfo(OutDebugInfo);
				}
			});
	});

// A complete shader map never compiles missing shaders on demand, so a material whose map predates a late type is
// recompiled instead.
static FRWLock GLateShaderMaterialRecompileLock;
static TArray<FWeakObjectPtr> GLateShaderMaterialRecompileQueue;
static TSet<FObjectKey> GLateShaderMaterialsQueued;

void QueueLateShaderMaterialRecompile(const FMaterial* Material)
{
	UMaterialInterface* MaterialInterface = Material->GetMaterialInterface();
	if (!MaterialInterface)
	{
		return;
	}
	const FObjectKey MaterialKey(MaterialInterface);
	{
		FReadScopeLock ReadLock(GLateShaderMaterialRecompileLock);
		if (GLateShaderMaterialsQueued.Contains(MaterialKey))
		{
			return;
		}
	}
	FWriteScopeLock WriteLock(GLateShaderMaterialRecompileLock);
	bool bAlreadyQueued = false;
	GLateShaderMaterialsQueued.Add(MaterialKey, &bAlreadyQueued);
	if (!bAlreadyQueued)
	{
		GLateShaderMaterialRecompileQueue.Add(FWeakObjectPtr(MaterialInterface));
	}
}

void ResetLateShaderMaterialRecompiles()
{
	FWriteScopeLock WriteLock(GLateShaderMaterialRecompileLock);
	GLateShaderMaterialsQueued.Reset();
}

void RecompileSpecialEngineMaterialsForLateTypes()
{
	check(IsInGameThread());
	TArray<UMaterial*> Materials;
	for (TObjectIterator<UMaterial> It; It; ++It)
	{
		if (It->bUsedAsSpecialEngineMaterial)
		{
			Materials.Add(*It);
		}
	}
	const double StartSeconds = FPlatformTime::Seconds();
	FMaterialUpdateContext UpdateContext;
	for (UMaterial* Material : Materials)
	{
		Material->ForceRecompileForRendering();
		UpdateContext.AddMaterial(Material);
	}
	for (UMaterial* Material : Materials)
	{
		for (int32 PlatformIndex = 0; PlatformIndex < SP_NumPlatforms; ++PlatformIndex)
		{
			if (FMaterialResource* Resource = Material->GetMaterialResource(EShaderPlatform(PlatformIndex)))
			{
				Resource->FinishCompilation();
			}
		}
	}
	UE_LOGF(LogMaterial, Display, "Late shader registration: recompiled %d special engine material(s), %.1f ms",
		Materials.Num(), (FPlatformTime::Seconds() - StartSeconds) * 1000.0);
}

int32 ProcessLateShaderMaterialRecompiles()
{
	check(IsInGameThread());
	TArray<FWeakObjectPtr> Queue;
	{
		FWriteScopeLock WriteLock(GLateShaderMaterialRecompileLock);
		Swap(Queue, GLateShaderMaterialRecompileQueue);
	}

	TArray<UMaterialInterface*> Materials;
	TSet<UMaterialInterface*> UniqueMaterials;
	bool bAnySpecialEngineMaterial = false;
	for (const FWeakObjectPtr& Weak : Queue)
	{
		UMaterialInterface* MaterialInterface = Cast<UMaterialInterface>(Weak.Get());
		// A batch reset between queueing and now lets a material be queued twice.
		bool bAlreadyAdded = true;
		if (MaterialInterface)
		{
			UniqueMaterials.Add(MaterialInterface, &bAlreadyAdded);
		}
		if (!bAlreadyAdded)
		{
			Materials.Add(MaterialInterface);
			const UMaterial* BaseMaterial = MaterialInterface->GetMaterial();
			bAnySpecialEngineMaterial |= BaseMaterial && BaseMaterial->bUsedAsSpecialEngineMaterial;
		}
	}
	if (Materials.IsEmpty())
	{
		return 0;
	}

	const double StartSeconds = FPlatformTime::Seconds();
	int32 NumComponents = 0;
	if (bAnySpecialEngineMaterial)
	{
		// Any cached draw command may use the default materials' shaders (depth prepass, shadows, fallbacks).
		FMaterialUpdateContext UpdateContext;
		for (UMaterialInterface* MaterialInterface : Materials)
		{
			MaterialInterface->ForceRecompileForRendering();
			UpdateContext.AddMaterialInterface(MaterialInterface);
		}
	}
	else
	{
		TSet<const UMaterialInterface*> Recompiled(Materials);
		TArray<UActorComponent*> Components;
		TArray<UMaterialInterface*> UsedMaterials;
		for (TObjectIterator<UPrimitiveComponent> It; It; ++It)
		{
			if (!It->IsRegistered() || !It->IsRenderStateCreated())
			{
				continue;
			}
			UsedMaterials.Reset();
			It->GetUsedMaterials(UsedMaterials);
			const bool bUsesRecompiled = Algo::AnyOf(UsedMaterials, [&Recompiled](const UMaterialInterface* Used)
			{
				for (const UMaterialInterface* Ancestor = Used; Ancestor; Ancestor = Ancestor->IsA<UMaterialInstance>() ? static_cast<const UMaterialInstance*>(Ancestor)->Parent.Get() : nullptr)
				{
					if (Recompiled.Contains(Ancestor))
					{
						return true;
					}
				}
				return false;
			});
			if (bUsesRecompiled)
			{
				Components.Add(*It);
			}
		}
		NumComponents = Components.Num();
		FGlobalComponentRecreateRenderStateContext RecreateContext(Components);
		FMaterialUpdateContext UpdateContext(FMaterialUpdateContext::EOptions::SyncWithRenderingThread);
		for (UMaterialInterface* MaterialInterface : Materials)
		{
			MaterialInterface->ForceRecompileForRendering();
			UpdateContext.AddMaterialInterface(MaterialInterface);
		}
	}
	UE_LOGF(LogMaterial, Display, "Late shader registration: recompiled %d material(s) whose shader maps predate late types, %.1f ms (%ls)",
		Materials.Num(), (FPlatformTime::Seconds() - StartSeconds) * 1000.0,
		bAnySpecialEngineMaterial ? TEXT("includes a special engine material: all render state recreated")
			: *FString::Printf(TEXT("render state recreated for %d component(s) using them"), NumComponents));
	return Materials.Num();
}

static TAutoConsoleVariable<bool> CVarMaterialAsyncTranslationOnLoad(
	TEXT("r.Material.AsyncTranslationOnLoad"),
	false,
	TEXT("Editor only. When enabled, materials translated while loading look up their MIR translation in the DDC without waiting for it.\n")
	TEXT("They finish caching their shaders once the lookup completed instead of during PostLoad."),
	ECVF_Default);

static bool IsAsyncTranslationOnLoadEnabled()
{
	return GIsEditor && !IsRunningCommandlet() && FApp::CanEverRender() && CVarMaterialAsyncTranslationOnLoad.GetValueOnAnyThread();
}

static TAutoConsoleVariable<bool> CVarMaterialAsyncCacheValidation(
	TEXT("r.Material.AsyncCacheValidation"),
	true,
	TEXT("Editor only, with r.Material.AsyncTranslationOnLoad. When enabled, each shader cache attempt snapshots its material source and\n")
	TEXT("fails a check when the source changed without the attempt being cancelled, instead of caching a stale shader map.\n")
	TEXT("Costs a material graph walk per attempt and per validation point, also with a warm DDC."),
	ECVF_Default);

// Leaves the shader cache of Material pending on an asynchronous MIR translation lookup, so FinishCacheShaders does not block on it.
// Only for caches begun under a FMaterialAsyncCacheTracker::FAllowPendingScope that do not compile anything right away.
static bool BeginPendingTranslationLookup(FMaterial& Material, const FMaterialShaderMapId& ShaderMapId, EMaterialShaderPrecompileMode PrecompileMode)
{
	FMaterialAsyncCacheTracker& Tracker = FMaterialAsyncCacheTracker::Get();
	if (!Tracker.IsPendingAllowed()
		|| !IsAsyncTranslationOnLoadEnabled()
		|| PrecompileMode != EMaterialShaderPrecompileMode::None
		|| Material.IsRequiredComplete()
		// Slate reads the used textures of UI materials once, possibly on the rendering thread where pending caches cannot finish.
		|| Material.IsUIMaterial()
		|| UE::Materials::GetMaterialBuildHost().IsShaderCompilationSkipped())
	{
		return false;
	}

	return Tracker.BeginTranslationLookup(Material, ShaderMapId);
}

static TAutoConsoleVariable<int32> CVarMIRSamplerEstimateBias(
	TEXT("r.Material.Translator.MIRSamplerEstimateBias"),
	0,
	TEXT("Added to the estimated texture sample count before it is compared against the platform sampler limit."),
	ECVF_Default);

// Applied at comparison time only, never baked into the stored estimate.
static uint16 GetMIRSamplerEstimateBias()
{
	return (uint16)FMath::Clamp(CVarMIRSamplerEstimateBias.GetValueOnAnyThread(), 0, (int32)MAX_uint16);
}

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

#endif // WITH_EDITOR

namespace UE::Materials::Private
{

#if WITH_EDITORONLY_DATA
void MaterialInterface_AnalyzeMaterialPropertyExImpl(UMaterialInterface& Material, EMaterialProperty InProperty, FMaterialAnalysisResult& OutResult)
{
	Material.AnalyzeMaterialCompilationInCallback([InProperty, &Material](FMaterialCompiler* Compiler)
	{
		Compiler->SetMaterialProperty(InProperty);
		Material.CompileProperty(Compiler, InProperty);
	}, OutResult);
}

void MaterialInterface_AnalyzeMaterialCustomOutputImpl(UMaterialInterface& Material, UMaterialExpressionCustomOutput* InCustomOutput, int32 InOutputIndex, FMaterialAnalysisResult& OutResult)
{
	Material.AnalyzeMaterialCompilationInCallback([InCustomOutput, InOutputIndex](FMaterialCompiler* Compiler)
	{
		Compiler->SetMaterialProperty(MP_MAX, InCustomOutput->GetShaderFrequency(InOutputIndex));
		InCustomOutput->Compile(Compiler, InOutputIndex);
	}, OutResult);
}

void MaterialInterface_AnalyzeMaterialCompilationInCallbackImpl(UMaterialInterface& Material, TFunctionRef<void(FMaterialCompiler*)> InCompilationCallback, FMaterialAnalysisResult& OutResult)
{
	// FHLSLMaterialTranslator collects all required information during translation, but these data are protected. Needs to
	// derive own class from it to get access to these data.
	class FMaterialAnalyzer : public FHLSLMaterialTranslator
	{
	public:
		FMaterialAnalyzer(FMaterial* InMaterial, FMaterialCompilationOutput& InMaterialCompilationOutput, const FStaticParameterSet& StaticParameters, EShaderPlatform InPlatform, EMaterialQualityLevel::Type InQualityLevel, ERHIFeatureLevel::Type InFeatureLevel)
			: FHLSLMaterialTranslator(InMaterial, InMaterialCompilationOutput, StaticParameters, InPlatform, InQualityLevel, InFeatureLevel)
		{}

		using FHLSLMaterialTranslator::AllocatedUserTexCoords;
		using FHLSLMaterialTranslator::ShadingModelsFromCompilation;
		using FHLSLMaterialTranslator::bUsesVertexColor;
		using FHLSLMaterialTranslator::bUsesTransformVector;
		using FHLSLMaterialTranslator::bNeedsWorldPositionExcludingShaderOffsets;
		using FHLSLMaterialTranslator::bUsesAOMaterialMask;
		using FHLSLMaterialTranslator::bUsesLightmapUVs;
		using FHLSLMaterialTranslator::bUsesVertexPosition;
	};

	FMaterialCompilationOutput TempOutput;
	FMaterialResource* MaterialResource = Material.GetMaterialResource(GMaxRHIShaderPlatform);
	if (MaterialResource == nullptr)
	{
		Material.ForceRecompileForRendering(); // Make sure material has a resource to avoid crash
		MaterialResource = Material.GetMaterialResource(GMaxRHIShaderPlatform);
	}

	FMaterialShaderMapId ShaderMapID;
	MaterialResource->BuildShaderMapId(ShaderMapID, nullptr);
	FStaticParameterSet StaticParamSet;
	MaterialResource->GetStaticParameterSet(StaticParamSet);
	FMaterialAnalyzer MaterialTranslator(MaterialResource, TempOutput, StaticParamSet, GMaxRHIShaderPlatform, MaterialResource->GetQualityLevel(), GMaxRHIFeatureLevel);

	InCompilationCallback(&MaterialTranslator);

	// Request data from translator
	OutResult.TextureCoordinates = MaterialTranslator.AllocatedUserTexCoords;
	OutResult.ShadingModels = MaterialTranslator.ShadingModelsFromCompilation;
	OutResult.bRequiresVertexData =
		MaterialTranslator.bUsesVertexColor ||
		MaterialTranslator.bUsesTransformVector ||
		MaterialTranslator.bNeedsWorldPositionExcludingShaderOffsets ||
		MaterialTranslator.bUsesAOMaterialMask ||
		MaterialTranslator.bUsesLightmapUVs ||
		MaterialTranslator.bUsesVertexPosition;
	OutResult.bRequiresWorldPosition =
		MaterialTranslator.bUsesVertexPosition ||
		MaterialTranslator.bNeedsWorldPositionExcludingShaderOffsets;
	OutResult.EstimatedNumTextureSamplesVS = TempOutput.EstimatedNumTextureSamplesVS;
	OutResult.EstimatedNumTextureSamplesPS = TempOutput.EstimatedNumTextureSamplesPS;
}
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR

struct FMaterialSharedBuildAccess
{
	static void AddShaderMapIDsWithUnfinishedCompilation(FMaterial& Material, TArray<int32>& ShaderMapIds)
	{
		if (Material.GameThreadCompilingShaderMapId != 0u && GShaderCompilingManager->IsCompilingShaderMap(Material.GameThreadCompilingShaderMapId))
		{
			ShaderMapIds.Add(Material.GameThreadCompilingShaderMapId);
		}
	}

	static bool IsCompilationFinished(const FMaterial& Material)
	{
		if (Material.PendingCacheAttempt && Material.PendingCacheAttempt->Pending && !Material.PendingCacheAttempt->Pending->IsReady())
		{
			return false;
		}

		// Same for a cache left pending on asynchronous work: finishing it now would block on that work.
		if (!FMaterialAsyncCacheTracker::Get().IsAsyncWorkComplete(Material))
		{
			return false;
		}

		Material.FinishCacheShaders();

		if (Material.GameThreadCompilingShaderMapId != 0u)
		{
			return !GShaderCompilingManager->IsCompilingShaderMap(Material.GameThreadCompilingShaderMapId);
		}
		return true;
	}

	static void CancelSupersededPendingCache(FMaterial& Material)
	{
		if (Material.IsCachingShaders())
		{
			// Unlike CancelCompilation, detach from the compiling shader map instead of cancelling its jobs: a pending resource only
			// attaches to one another resource is compiling, which still needs it.
			FMaterialAsyncCacheTracker::Get().Remove(Material);
			Material.PendingCacheAttempt.Reset();
			if (Material.ReleaseGameThreadCompilingShaderMap())
			{
				Material.ReleaseRenderThreadCompilingShaderMap();
			}
		}
	}

	static void CancelCompilation(FMaterial& Material)
	{
		// Drop rather than finish a pending cache: the material can already be edited (its translation would be stored under the
		// pre-edit key) or its pointers replaced. See FMaterialAsyncCacheTracker::CancelForEdit.
		FMaterialAsyncCacheTracker::Get().Remove(Material);
		Material.PendingCacheAttempt.Reset();
		if (Material.RunningCacheAttempt)
		{
			Material.RunningCacheAttempt->bRejected = true;
		}

		TArray<int32> ShaderMapIdsToCancel;
		Material.AddShaderMapIDsWithUnfinishedCompilation(ShaderMapIdsToCancel);

		if (ShaderMapIdsToCancel.Num() > 0)
		{
			// Cancel all compile jobs for these shader maps.
			GShaderCompilingManager->CancelCompilation(*Material.GetFriendlyName(), ShaderMapIdsToCancel);
		}
	}

	static void FinishCompilation(FMaterial& Material)
	{
		Material.FinishCacheShaders();

		TArray<int32> ShaderMapIdsToFinish;
		Material.AddShaderMapIDsWithUnfinishedCompilation(ShaderMapIdsToFinish);

		if (ShaderMapIdsToFinish.Num() > 0)
		{
			// Block until the shader maps that we will save have finished being compiled
			GShaderCompilingManager->FinishCompilation(*Material.GetFriendlyName(), ShaderMapIdsToFinish);
		}
	}

	static void FinishCompilationBatch(const TCHAR* MaterialName, const TArray<FMaterial*>& MaterialsToCompile)
	{
		for (const FMaterial* Material : MaterialsToCompile)
		{
			Material->FinishCacheShaders();
		}

		TArray<int32> ShaderMapIdsToFinish;
		for (FMaterial* Material : MaterialsToCompile)
		{
			Material->AddShaderMapIDsWithUnfinishedCompilation(ShaderMapIdsToFinish);
		}

		if (ShaderMapIdsToFinish.Num() > 0)
		{
			// Block until the shader maps that we will save have finished being compiled
			GShaderCompilingManager->FinishCompilation(MaterialName, ShaderMapIdsToFinish);
		}
	}

	static void SetCompilingShaderMap(FMaterial& Material, FMaterialShaderMap* InMaterialShaderMap)
	{
		checkSlow(IsInGameThread());
		const uint32 CompilingShaderMapId = InMaterialShaderMap->GetCompilingId();
		if (CompilingShaderMapId != Material.GameThreadCompilingShaderMapId)
		{
			Material.ReleaseGameThreadCompilingShaderMap();

			Material.GameThreadCompilingShaderMapId = CompilingShaderMapId;
			check(Material.GameThreadCompilingShaderMapId != 0u);
			InMaterialShaderMap->AddCompilingDependency(&Material);

			Material.GameThreadPendingCompilerEnvironment = InMaterialShaderMap->GetPendingCompilerEnvironment();
			Material.GameThreadShaderMapSubmittedPriority = EShaderCompileJobPriority::None;

			TRefCountPtr<FMaterial> MaterialRef = &Material;
			TRefCountPtr<FSharedShaderCompilerEnvironment> PendingCompilerEnvironment = InMaterialShaderMap->GetPendingCompilerEnvironment();
			ENQUEUE_RENDER_COMMAND(SetCompilingShaderMap)([Material = MoveTemp(MaterialRef), CompilingShaderMapId, PendingCompilerEnvironment = MoveTemp(PendingCompilerEnvironment)](FRHICommandListImmediate& RHICmdList) mutable
			{
				Material->RenderingThreadCompilingShaderMapId = CompilingShaderMapId;
				Material->RenderingThreadPendingCompilerEnvironment = MoveTemp(PendingCompilerEnvironment);
				Material->RenderingThreadShaderMapSubmittedPriority = -1;
			});
		}
	}

	static bool ReleaseGameThreadCompilingShaderMap(FMaterial& Material)
	{
		bool bReleased = false;
		if (Material.GameThreadCompilingShaderMapId != 0u)
		{
			FMaterialShaderMap* PrevShaderMap = FMaterialShaderMap::FindCompilingShaderMap(Material.GameThreadCompilingShaderMapId);
			if (PrevShaderMap)
			{
				PrevShaderMap->RemoveCompilingDependency(&Material);
			}
			Material.GameThreadCompilingShaderMapId = 0u;
			bReleased = true;
		}
		return bReleased;
	}

	static bool TryMakeCookedShaderMapCompilable(FMaterial& Material, FString& OutFailureReason)
	{
		check(IsInGameThread());
		if (!ensureMsgf(Material.bLoadedCookedShaderMapId, TEXT("TryMakeCookedShaderMapCompilable called on %s, whose shader map isn't cooked."), *Material.GetFriendlyName()))
		{
			OutFailureReason = TEXT("the shader map isn't cooked");
			return false;
		}

		const TRefCountPtr<FMaterialShaderMap> CookedShaderMap = Material.GameThreadShaderMap;
		if (!CookedShaderMap)
		{
			OutFailureReason = TEXT("no cooked shader map");
			return false;
		}
		const bool bCookedContainsInlineShaders = Material.bContainsInlineShaders;

		// Treat the material as uncooked, so CacheShaders translates it and creates an empty compiling map for the cooked shaders to be imported into.
		Material.bContainsInlineShaders = false;
		Material.bLoadedCookedShaderMapId = false;
		// Unless another material with the same id already has a map, which CacheShaders then uses.
		FMaterialShaderMapId ShaderMapId;
		Material.BuildShaderMapId(ShaderMapId, nullptr);
		const bool bShaderMapExists = FMaterialShaderMap::FindId(ShaderMapId, Material.GetShaderPlatform()).IsValid();
		FMaterialShaderMap* CompilingShaderMap = nullptr;
		if (Material.CacheShaders(EMaterialShaderPrecompileMode::None) && Material.GameThreadShaderMap && Material.GameThreadCompilingShaderMapId != 0u)
		{
			CompilingShaderMap = FMaterialShaderMap::FindCompilingShaderMap(Material.GameThreadCompilingShaderMapId);
		}

		if (!CompilingShaderMap)
		{
			if (Material.GameThreadShaderMap)
			{
				// CacheShaders found a finished map with the same id. A complete one already has every
				// shader, so it's used as it is, with nothing to import or compile.
				if (!Material.GameThreadShaderMap->GetShaderMapId().IsCookedId() && Material.GameThreadShaderMap->IsComplete(&Material, true))
				{
					TMap<TRefCountPtr<FMaterial>, TRefCountPtr<FMaterialShaderMap>> MaterialsToUpdate;
					MaterialsToUpdate.Add(&Material, Material.GameThreadShaderMap);
					FMaterial::SetShaderMapsOnMaterialResources(MaterialsToUpdate);
					return true;
				}
				// An incomplete one can't compile what it lacks without a compiling id.
				OutFailureReason = TEXT("an equivalent shader map is loaded, incomplete and no longer compiling");
			}
			else
			{
				OutFailureReason = TEXT("translation failed");
				if (!Material.CompileErrors.IsEmpty())
				{
					OutFailureReason += TEXT(": ") + Material.CompileErrors[0];
				}
			}
		}
		else if (bShaderMapExists)
		{
			// Another uncooked material with the same id is compiling this map. Use it as it is.
			TMap<TRefCountPtr<FMaterial>, TRefCountPtr<FMaterialShaderMap>> MaterialsToUpdate;
			MaterialsToUpdate.Add(&Material, CompilingShaderMap->AcquireFinalizedClone());
			FMaterial::SetShaderMapsOnMaterialResources(MaterialsToUpdate);
			return true;
		}
		else if (!HaveSameRuntimeCompilationOutput(*CookedShaderMap, *CompilingShaderMap))
		{
			// The translation here must give what the cook did. A difference is a bug.
			OutFailureReason = TEXT("the translation differs from the cooked one");
			ensureMsgf(false, TEXT("Cooked editor: %s translates differently than when it was cooked, so its cooked shaders can't be imported."), *Material.GetFriendlyName());
		}
		else
		{
			CompilingShaderMap->ImportShaders(*CookedShaderMap);

			// Set the new map as compile results are set, which also refreshes the uniform expressions of the proxies rendering with this material.
			TMap<TRefCountPtr<FMaterial>, TRefCountPtr<FMaterialShaderMap>> MaterialsToUpdate;
			MaterialsToUpdate.Add(&Material, CompilingShaderMap->AcquireFinalizedClone());
			FMaterial::SetShaderMapsOnMaterialResources(MaterialsToUpdate);
			return true;
		}

		// CacheShaders replaced the cooked map on both threads: put it back.
		Material.ReleaseGameThreadCompilingShaderMap();
		Material.ReleaseRenderThreadCompilingShaderMap();
		Material.bContainsInlineShaders = bCookedContainsInlineShaders;
		Material.bLoadedCookedShaderMapId = true;
		Material.SetGameThreadShaderMap(CookedShaderMap);
		return false;
	}

	static void SetupMaterialEnvironment(
		const FMaterial& Material,
		TConstArrayView<FShaderParametersMetadata*> InUniformBufferStructs,
		const FMaterialUniformView& InUniforms,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		// Add the material uniform buffer definition.
		for (const FShaderParametersMetadata* InUniformBufferStruct : InUniformBufferStructs)
		{
			FShaderUniformBufferParameter::ModifyCompilationEnvironment(InUniformBufferStruct->GetShaderVariableName(), *InUniformBufferStruct, Material.GetShaderPlatform(), OutEnvironment);
		}

		if (Material.GetMaterialDomain() == MD_Surface)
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
			switch (Material.GetBlendMode())
			{
			case BLEND_Opaque:
			case BLEND_Masked:
			{
				// Only set MATERIALBLENDING_MASKED if the material is truly masked
				//@todo - this may cause mismatches with what the shader compiles and what the renderer thinks the shader needs
				// For example IsTranslucentBlendMode doesn't check IsMasked
				if (!Material.WritesEveryPixel())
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
				UE_LOGF(LogMaterial, Warning, "Unknown material blend mode: %u  Setting to BLEND_Opaque", (int32)Material.GetBlendMode());
				SET_SHADER_DEFINE(OutEnvironment, MATERIALBLENDING_SOLID, 1);
			}
		}
		else
		{
			switch (Material.GetBlendMode())
			{
			case BLEND_Opaque:
			case BLEND_Masked:
			{
				// Only set MATERIALBLENDING_MASKED if the material is truly masked
				//@todo - this may cause mismatches with what the shader compiles and what the renderer thinks the shader needs
				// For example IsTranslucentBlendMode doesn't check IsMasked
				if (!Material.WritesEveryPixel())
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
				UE_LOGF(LogMaterial, Error, "%ls: Unkown Substrate material blend mode could not be converted to Starta. (Asset: %ls) Setting to BLEND_Opaque", *Material.GetFriendlyName(), *Material.GetAssetName());
				SET_SHADER_DEFINE(OutEnvironment, MATERIALBLENDING_SOLID, 1);
			}
		}

		{
			EMaterialDecalResponse MaterialDecalResponse = (EMaterialDecalResponse)Material.GetMaterialDecalResponse();

			// bit 0:color/1:normal/2:roughness to enable/disable parts of the DBuffer decal effect
			int32 MaterialDecalResponseMask = 0;

			switch (MaterialDecalResponse)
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

		switch (Material.GetRefractionMode())
		{
		case RM_IndexOfRefraction:			SET_SHADER_DEFINE(OutEnvironment, REFRACTION_USE_INDEX_OF_REFRACTION,			1); break;
		case RM_PixelNormalOffset:			SET_SHADER_DEFINE(OutEnvironment, REFRACTION_USE_PIXEL_NORMAL_OFFSET,			1); break;
		case RM_2DOffset:					SET_SHADER_DEFINE(OutEnvironment, REFRACTION_USE_2D_OFFSET,						1); break;
		case RM_None:						SET_SHADER_DEFINE(OutEnvironment, REFRACTION_USE_NONE,							1); break;
		case RM_IndexOfRefractionFromF0:	SET_SHADER_DEFINE(OutEnvironment, REFRACTION_USE_INDEX_OF_REFRACTION_FROM_F0,	1); break;
		default:
			UE_LOGF(LogMaterial, Warning, "Unknown material refraction mode: %u  Setting to RM_IndexOfRefraction", (int32)Material.GetRefractionMode());
			SET_SHADER_DEFINE(OutEnvironment, REFRACTION_USE_INDEX_OF_REFRACTION, 1);
		}

		SET_SHADER_DEFINE(OutEnvironment, USE_DITHERED_LOD_TRANSITION_FROM_MATERIAL, Material.IsDitheredLODTransition());
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_TWOSIDED, Material.IsTwoSided());
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_ISTHINSURFACE, Material.IsThinSurface());
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_TANGENTSPACENORMAL, Material.IsTangentSpaceNormal());
		SET_SHADER_DEFINE(OutEnvironment, GENERATE_SPHERICAL_PARTICLE_NORMALS, Material.ShouldGenerateSphericalParticleNormals());
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_USES_SCENE_COLOR_COPY, Material.RequiresSceneColorCopy_GameThread());
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_USE_PREINTEGRATED_GF, Material.IsUsingPreintegratedGFForSimpleIBL());
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_HQ_FORWARD_REFLECTION_CAPTURES, Material.IsUsingHQForwardReflections());
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_FORWARD_BLENDS_SKYLIGHT_CUBEMAPS, Material.GetForwardBlendsSkyLightCubemaps());
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_PLANAR_FORWARD_REFLECTIONS, Material.IsUsingPlanarForwardReflections());
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_NONMETAL, Material.IsNonmetal());
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_USE_LM_DIRECTIONALITY, Material.UseLmDirectionality());
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_SSR, Material.ShouldDoSSR() && IsTranslucentBlendMode(Material.GetBlendMode()));
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_CONTACT_SHADOWS, Material.ShouldDoContactShadows() && IsTranslucentBlendMode(Material.GetBlendMode()));
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DITHER_OPACITY_MASK, Material.IsDitherMasked());
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_NORMAL_CURVATURE_TO_ROUGHNESS, Material.UseNormalCurvatureToRoughness() ? 1 : 0);
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_ALLOW_NEGATIVE_EMISSIVECOLOR, Material.AllowNegativeEmissiveColor());
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_OUTPUT_OPACITY_AS_ALPHA, Material.GetBlendableOutputAlpha());
		SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENT_SHADOW_WITH_MASKED_OPACITY, Material.GetCastDynamicShadowAsMasked());
		SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENT_WRITING_VELOCITY, Material.IsTranslucencyWritingVelocity());
		SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_VELOCITY_FROM_DEPTH, Material.IsTranslucencyWritingVelocity() && Material.IsTranslucencyVelocityFromDepth());
		SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENT_WRITING_FRONT_LAYER_TRANSPARENCY, Material.IsTranslucencyWritingFrontLayerTransparency());
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_USE_ALPHA_TO_COVERAGE, Material.IsUsingAlphaToCoverage() ? 1 : 0);
		SET_SHADER_DEFINE(OutEnvironment, MATERIAL_TRANSLUCENT_PASS_AFTERMOTIONBLUR, Material.IsTranslucencyAfterMotionBlurEnabled() ? 1 : 0);

		bool bFullPrecisionInMaterial = false;
		bool bFullFloatPrecision = false;
		FMaterial::GetOutputPrecision((EShaderPlatform)Material.GetShaderPlatform(), Material.GetMaterialFloatPrecisionMode(), bFullFloatPrecision, bFullPrecisionInMaterial);

		if (bFullPrecisionInMaterial)
		{
			SET_SHADER_DEFINE(OutEnvironment, FORCE_MATERIAL_FLOAT_FULL_PRECISION, 1);
		}

		// Mobile-preview half-precision emulation: when targeting D3D PCD3D_ES3_1 with a material that requested half precision,
		// flag the compile so ShaderFormatD3D defines PLATFORM_SUPPORTS_RELAXED_PRECISION and 'half' aliases to 'min16float'.
		{
			const EMaterialFloatPrecisionMode FloatPrecisionMode = Material.GetMaterialFloatPrecisionMode();
			if ((FloatPrecisionMode == MFPM_Half || FloatPrecisionMode == MFPM_Half_WithShaderParameters)
				&& ShouldEnableMobilePreviewHalfPrecision((EShaderPlatform)Material.GetShaderPlatform()))
			{
				OutEnvironment.CompilerFlags.Add(CFLAG_UseHalfFloatPrecision);
			}
		}

		switch (Material.GetMaterialDomain())
		{
			case MD_Surface:				SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DOMAIN_SURFACE,			1); break;
			case MD_DeferredDecal:			SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DOMAIN_DEFERREDDECAL,	1); break;
			case MD_LightFunction:			SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DOMAIN_LIGHTFUNCTION,	1); break;
			case MD_Volume:					SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DOMAIN_VOLUME,			1); break;
			case MD_PostProcess:			SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DOMAIN_POSTPROCESS,		1); break;
			case MD_UI:						SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DOMAIN_UI,				1); break;
			default:
				UE_LOGF(LogMaterial, Warning, "Unknown material domain: %u  Setting to MD_Surface", (int32)Material.GetMaterialDomain());
				SET_SHADER_DEFINE(OutEnvironment, MATERIAL_DOMAIN_SURFACE, 1);
		};

		if (IsTranslucentBlendMode(Material.GetBlendMode()))
		{
			switch (Material.GetTranslucencyLightingMode())
			{
			case TLM_VolumetricNonDirectional: SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_LIGHTING_VOLUMETRIC_NONDIRECTIONAL, 1); break;
			case TLM_VolumetricDirectional: SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_LIGHTING_VOLUMETRIC_DIRECTIONAL, 1); break;
			case TLM_VolumetricPerVertexNonDirectional: SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_LIGHTING_VOLUMETRIC_PERVERTEX_NONDIRECTIONAL, 1); break;
			case TLM_VolumetricPerVertexDirectional: SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_LIGHTING_VOLUMETRIC_PERVERTEX_DIRECTIONAL, 1); break;
			case TLM_Surface: SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_LIGHTING_SURFACE_LIGHTINGVOLUME, 1); break;
			case TLM_SurfacePerPixelLighting: SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_LIGHTING_SURFACE_FORWARDSHADING, 1); break;

			default:
				UE_LOGF(LogMaterial, Warning, "Unknown lighting mode: %u", (int32)Material.GetTranslucencyLightingMode());
				SET_SHADER_DEFINE(OutEnvironment, TRANSLUCENCY_LIGHTING_VOLUMETRIC_NONDIRECTIONAL, 1); break;
			};
		}

		if (Material.IsUsedWithEditorCompositing())
		{
			SET_SHADER_DEFINE(OutEnvironment, EDITOR_PRIMITIVE_MATERIAL, 1);
		}

		SET_SHADER_DEFINE(OutEnvironment, USE_STENCIL_LOD_DITHER_DEFAULT, IsStencilForLODDitherEnabled(Material.GetShaderPlatform()) != 0 ? 1 : 0);

		{
			switch (Material.GetMaterialDomain())
			{
				case MD_Surface:		SET_SHADER_DEFINE(OutEnvironment, MATERIALDOMAIN_SURFACE, 1); break;
				case MD_DeferredDecal:	SET_SHADER_DEFINE(OutEnvironment, MATERIALDOMAIN_DEFERREDDECAL, 1); break;
				case MD_LightFunction:	SET_SHADER_DEFINE(OutEnvironment, MATERIALDOMAIN_LIGHTFUNCTION, 1); break;
				case MD_PostProcess:	SET_SHADER_DEFINE(OutEnvironment, MATERIALDOMAIN_POSTPROCESS, 1); break;
				case MD_UI:				SET_SHADER_DEFINE(OutEnvironment, MATERIALDOMAIN_UI, 1); break;
			}
		}
	}

	static FString GetUniqueAssetName(const FMaterial& Material, const FMaterialShaderMapId& ShaderMapId)
	{
		FXxHash64Builder Hasher;
		// Construct a hash representing the material shadermap ID key, but excluding source code hashes and material function/parameter
		// collection guids, such that this hash remains stable when edits to this data are applied (including source version bumps)
		FMaterialKeyGeneratorContext KeyGenCtx([&Hasher](const void* Data, uint64 Size) { Hasher.Update(Data, Size); }, Material.GetShaderPlatform());
		KeyGenCtx.RemoveFlags(EMaterialKeyInclude::SourceAndMaterialState | EMaterialKeyInclude::Globals | EMaterialKeyInclude::ShaderDependencies);
		RecordAndEmitMaterialShaderMapId(KeyGenCtx, const_cast<FMaterialShaderMapId&>(ShaderMapId));
		// Hash the base material path as well to differentiate materials with the same name and different paths.
		// note we explicitly _do not_ use the path of the asset itself as if the asset is a material instance we
		// want it to properly deduplicate against other instances which might end up pointing to the same shadermap.
		FString BaseMaterialPath = Material.GetBaseMaterialPathName();
		Hasher.Update(*BaseMaterialPath, BaseMaterialPath.NumBytesWithoutNull());
		return FString::Printf(TEXT("%s_%llx"), *Material.GetFriendlyName(), Hasher.Finalize().Hash);
	}

	static void BeginCacheShaders(
		FMaterial& Material,
		const FMaterialShaderMapId& ShaderMapId,
		EMaterialShaderPrecompileMode PrecompileMode,
		const ITargetPlatform* TargetPlatform,
		TUniqueFunction<void(bool bSuccess)>&& CompletionCallback)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::BeginCacheShaders);
		UE_CLOGF(!ShaderMapId.IsValid(), LogMaterial, Warning, "Invalid shader map ID caching shaders for '%ls', will use default material.", *Material.GetFriendlyName());
		Material.DebugGroupName = Material.GetUniqueAssetName(ShaderMapId) / LexToString(Material.GetQualityLevel());

		FString DDCKeyHash;

		Material.CancelSupersededPendingCache();

		// Just make sure that we don't already have a pending cache going on.
		Material.FinishCacheShaders();

		// A cache begun from a completion supersedes that completion, but its cleanup must leave this new attempt alone.
		if (Material.RunningCacheAttempt)
		{
			Material.RunningCacheAttempt->bRejected = true;
		}
		// Installed as PendingCacheAttempt once fully set up, at the end of this function.
		TSharedPtr<FMaterialCacheAttempt> Attempt = MakeShared<FMaterialCacheAttempt>();
		bool bBeginFoundCompiling = false;

		// If we loaded this material with inline shaders, use what was loaded (GameThreadShaderMap) instead of looking in the DDC
		if (Material.bContainsInlineShaders)
		{
			TRefCountPtr<FMaterialShaderMap> ExistingShaderMap = nullptr;

			if (Material.GameThreadShaderMap)
			{
				// Note: in the case of an inlined shader map, the shadermap Id will not be valid because we stripped some editor-only data needed to create it
				// Get the shadermap Id from the shadermap that was inlined into the package, if it exists
				ExistingShaderMap = FMaterialShaderMap::FindId(Material.GameThreadShaderMap->GetShaderMapId(), Material.GetShaderPlatform());
				if (ExistingShaderMap && ExistingShaderMap->HasOrphanedResource())
				{
					UE_LOGF(LogMaterial, Log, "Material '%ls' is not reusing the cached shader map because its shader library resource was orphaned by a library close, the inlined shader map is registered instead", *Material.GetFriendlyName());
					ExistingShaderMap = nullptr;
				}
			}

			// Re-use an identical shader map in memory if possible, removing the reference to the inlined shader map
			if (ExistingShaderMap)
			{
				Material.SetGameThreadShaderMap(ExistingShaderMap);
			}
			else if (Material.GameThreadShaderMap)
			{
				// We are going to use the inlined shader map, register it so it can be re-used by other materials
				Material.UpdateInlineShaderMapIsComplete();
				Material.GameThreadShaderMap->Register(Material.GetShaderPlatform());
			}
		}
		else
		{
			const bool bSkipCachedShaderMap = UE::Materials::GetMaterialBuildHost().IsShaderCompilationSkipped() && !Material.IsRequiredComplete();
			if (AllowShaderCompiling() && !bSkipCachedShaderMap)
			{
				TRefCountPtr<FMaterialShaderMap> ShaderMap = FMaterialShaderMap::FindId(ShaderMapId, Material.GetShaderPlatform());
				if (ShaderMap)
				{
					// another material has registered this shader map and its compilation is in-progress
					// we only need to ensure it contains all shaders required for this material
					if (ShaderMap->GetCompilingId() != 0u)
					{
						Material.SetCompilingShaderMap(ShaderMap);
						ShaderMap = ShaderMap->GetFinalizedClone();
						bBeginFoundCompiling = true;
					}
				}

				// If we are loading individual shaders from the shader job cache don't attempt to load full maps.
				const bool bSkipCompilationOnPostLoad = !UE::Materials::GetMaterialBuildHost().IsMaterialMapDDCEnabled();

				// Attempt to load from the derived data cache if we are uncooked and don't have any shadermap.
				// If we have an incomplete shadermap, continue with it to prevent creation of duplicate shadermaps for the same ShaderMapId
				if (!ShaderMap && !FPlatformProperties::RequiresCookedData())
				{
					if (bSkipCompilationOnPostLoad == false || Material.IsRequiredComplete())
					{
						TRefCountPtr<FMaterialShaderMap> LoadedShaderMap;
						Attempt->Pending = FMaterialShaderMap::BeginLoadFromDerivedDataCache(&Material, ShaderMapId, Material.GetShaderPlatform(), TargetPlatform, LoadedShaderMap, DDCKeyHash);
					}
				}

				// Nothing in memory and no full shader map load, so FinishCacheShaders will translate. Lets a bulk recompile or a load overlap the lookup.
				if (!ShaderMap && !Attempt->Pending.IsValid() && !FPlatformProperties::RequiresCookedData() && !Material.IsUsedForMaterialStats())
				{
					if (BeginPendingTranslationLookup(Material, ShaderMapId, PrecompileMode))
					{
						// Only attempts the tracker leaves pending span source edits, which cancel them. They own a snapshot of their sources
						// to detect a change no cancellation saw. Untracked attempts (cook, shader queries) cannot be cancelled by an edit,
						// so they are not validated.
						if (CVarMaterialAsyncCacheValidation.GetValueOnAnyThread())
						{
							Attempt->Validation = MakeUnique<FMaterialCacheAttemptValidation>(Material, ShaderMapId);
						}
					}
					else
					{
						MaterialTranslation::QueueMaterialTranslationPrefetch(Material, ShaderMapId);
					}
				}

				if (Material.IsUsedForMaterialStats())
				{
					Material.SetGameThreadShaderMapForStats(ShaderMap);
				}
				else
				{
					check(!ShaderMap || ShaderMap->GetFrozenContentSize() > 0u);
					Material.SetGameThreadShaderMap(ShaderMap);
				}
			}
		}

		// In editor, we split the function in half with the remaining to be called as part of the
		// FinishCacheShaders once the DDC call initiated in BeginLoadFromDerivedDataCache above has finished.
		FMaterial* MaterialPtr = &Material;
		Attempt->Completion = [MaterialPtr, ShaderMapId, DDCKeyHash, bBeginFoundCompiling, PrecompileMode, TargetPlatform, CompletionCallback = MoveTemp(CompletionCallback)](TSharedPtr<FMaterialShaderMap::FAsyncLoadContext> Pending)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::CacheShadersCompletion);

			bool bFoundCompiling = bBeginFoundCompiling;
			if (!MaterialPtr->GameThreadShaderMap)
			{
				TRefCountPtr<FMaterialShaderMap> ShaderMap;
				if (Pending.IsValid()) // we started a load above, check the result
				{
					ShaderMap = Pending->Get();
					Pending.Reset();
				}

				// Same exception as the FindId in BeginCacheShaders, a cook that skips material shader compilation must not pick up a cached map here either.
				const bool bSkipCachedShaderMap = UE::Materials::GetMaterialBuildHost().IsShaderCompilationSkipped() && !MaterialPtr->IsRequiredComplete();
				if (!ShaderMap && !bSkipCachedShaderMap) // if we still don't have a shader map it wasn't initially in the inprocess cache and also was not in the DDC
				{
					// we need to check again if another material has created, registered and began compilation on the shader map we need
					// since our previous call to FMaterialShaderMap::FindId in BeginCacheShaders
					// this can occur if multiple materials referencing the same shadermap get a BeginCacheShaders call in the same tick
					ShaderMap = FMaterialShaderMap::FindId(ShaderMapId, MaterialPtr->GetShaderPlatform());
					if (ShaderMap)
					{
						// as above, it's possible (and in this case likely) that if we found a shader map that its compilation is already
						// in progress, triggered by another material being processed in this tick. similarly we need to check that it contains
						// all shaders required for this material (and queue compilation for any that are missing).
						if (ShaderMap->GetCompilingId() != 0u)
						{
							MaterialPtr->SetCompilingShaderMap(ShaderMap);
							ShaderMap = ShaderMap->GetFinalizedClone();
							bFoundCompiling = true;
						}
					}
				}
				if (MaterialPtr->IsUsedForMaterialStats())
				{
					MaterialPtr->SetGameThreadShaderMapForStats(ShaderMap);
				}
				else
				{
					check(!ShaderMap || ShaderMap->GetFrozenContentSize() > 0u);
					MaterialPtr->SetGameThreadShaderMap(ShaderMap);
				}
			}

			// some of the above paths did not mark the shader map as associated with an asset, do so
			if (MaterialPtr->GameThreadShaderMap)
			{
				MaterialPtr->GameThreadShaderMap->AssociateWithAsset(MaterialPtr->GetAssetPath());
			}

			UMaterialInterface* MaterialInterface = MaterialPtr->GetMaterialInterface();
			const bool bMaterialInstance = MaterialInterface && MaterialInterface->IsA(UMaterialInstance::StaticClass());
			const bool bRequiredComplete = !bMaterialInstance && MaterialPtr->IsRequiredComplete();

			bool bShaderMapValid = (bool)MaterialPtr->GameThreadShaderMap;
			if (bShaderMapValid && bRequiredComplete && !bFoundCompiling)
			{
				// Special engine materials (default materials) are required to be complete
				// We can bypass this check in the case where we found a "required complete" shader map whose compilation is in progress;
				// we will check if it's complete below and queue any jobs necessary if not (we only need to log warnings if we found a map without
				// compilation in progress that is incomplete).
				bool bAssumeShaderMapIsComplete = false;
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
				bAssumeShaderMapIsComplete = FPlatformProperties::RequiresCookedData();
#endif
				bShaderMapValid = bAssumeShaderMapIsComplete || MaterialPtr->GameThreadShaderMap->IsComplete(MaterialPtr, false);
			}

			if (!bShaderMapValid)
			{
				// if we can't compile shaders, fall into the requires cooked path
				if (MaterialPtr->bContainsInlineShaders || FPlatformProperties::RequiresCookedData() || !AllowShaderCompiling())
				{
#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
					// There are two mitigation cases here:
					// - The secondary feature level does not have cooked shaders for this material. Bail from RFLS if we are still PreInit.
					// - The quality level and feature level are out of sync, leaving the primary without a shader map to draw with. Try to "borrow" from another quality level.
					FMaterialShaderMap* FLSwitchBorrowedMap = nullptr;
					bool bFLSwitchHandledNonFatally = false;
					if (bRequiredComplete && AllowRuntimeFeatureLevelSwitch()
						&& MaterialPtr->GetShaderPlatform() == GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1]
						&& IsRuntimeFeatureLevelSwitchSecondaryPlatform(MaterialPtr->GetShaderPlatform()) && MaterialPtr->GetShaderPlatform() != GMaxRHIShaderPlatform)
					{
						// RFLS enabled and secondary platform confirmed.
						UE_LOGF(LogMaterial, Warning, "FLSwitch: required-complete material %ls has no complete shader map for secondary platform %ls; it will not render at that feature level",
							*MaterialPtr->GetFriendlyName(), *LexToString(MaterialPtr->GetShaderPlatform()));
						bFLSwitchHandledNonFatally = true;
						// If we are in PreInit, we are still able to cancel RFLS.
						if (GRuntimeFeatureLevelOverride != ERHIFeatureLevel::Num && !UE::Materials::GetMaterialHost().IsEngineInitialized())
						{
							UE_LOGF(LogMaterial, Warning, "FLSwitch: clearing the pending boot feature-level override - the secondary platform is missing required-complete material shaders");
							GRuntimeFeatureLevelOverride = ERHIFeatureLevel::Num;
						}
						else if (GRuntimeFeatureLevelOverride == ERHIFeatureLevel::ES3_1)
						{
							// Otherwise, print an error and expect draw-time failure.
							UE_LOGF(LogMaterial, Error, "FLSwitch: required-complete material %ls is missing its secondary shader map while that level is pending or active", *MaterialPtr->GetFriendlyName());
						}
					}
					else if (bRequiredComplete && AllowRuntimeFeatureLevelSwitch() && MaterialPtr->GetShaderPlatform() == GMaxRHIShaderPlatform
						&& IsRuntimeFeatureLevelSwitchSecondaryPlatform(GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1])
						&& GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1] != GMaxRHIShaderPlatform)
					{
						// Look for a shader map to borrow from another quality level if we are in an inconsistent feature/quality level state during transition.
						if (UMaterialInterface* OwnerMI = MaterialPtr->GetMaterialInterface())
						{
							// Don't borrow from the Num slot, let bAllowDefaultQuality manage that.
							for (int32 QualityIndex = 0; QualityIndex < EMaterialQualityLevel::Num && FLSwitchBorrowedMap == nullptr; ++QualityIndex)
							{
								const FMaterialResource* OtherResource = OwnerMI->GetMaterialResource(MaterialPtr->GetShaderPlatform(), (EMaterialQualityLevel::Type)QualityIndex);
								if (OtherResource && (const FMaterial*)OtherResource != MaterialPtr)
								{
									FMaterialShaderMap* CandidateMap = OtherResource->GetGameThreadShaderMap();
									if (CandidateMap && CandidateMap->IsComplete(MaterialPtr, true))
									{
										FLSwitchBorrowedMap = CandidateMap;
									}
								}
							}
						}
						if (FLSwitchBorrowedMap)
						{
							UE_LOGF(LogMaterial, Warning, "FLSwitch: required-complete material %ls has no cooked %ls shader map at the active quality; borrowing a complete map from another quality so the primary platform stays renderable",
								*MaterialPtr->GetFriendlyName(), *LexToString(MaterialPtr->GetShaderPlatform()));
							bFLSwitchHandledNonFatally = true;
						}
						// else: genuine cook failure.
					}
					if (!bFLSwitchHandledNonFatally)
#endif
					{
						if (bRequiredComplete)
						{
							UMaterialInterface* Interface = MaterialPtr->GetMaterialInterface();
							FString Instance;
							if (Interface)
							{
								Instance = Interface->GetPathName();
							}

							//assert if the default material's shader map was not found, since it will cause problems later
							UE_LOGF(LogMaterial, Fatal, "Failed to find shader map for default material %ls(%ls)! Please make sure cooking was successful (%ls inline shaders, %ls GTSM)",
								*MaterialPtr->GetFriendlyName(),
								*Instance,
								MaterialPtr->bContainsInlineShaders ? TEXT("Contains") : TEXT("No"),
								MaterialPtr->GameThreadShaderMap ? TEXT("has") : TEXT("null")
							);
						}
						else
						{
							UE_LOGF(LogMaterial, Log, "Can't compile %ls with cooked content, will use default material instead", *MaterialPtr->GetFriendlyName());
						}
					}

#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
					if (FLSwitchBorrowedMap)
					{
						MaterialPtr->SetGameThreadShaderMap(FLSwitchBorrowedMap);
						bShaderMapValid = true;
					}
					else
#endif
					{
						// Reset the shader map so the default material will be used.
						MaterialPtr->SetGameThreadShaderMap(nullptr);
					}
				}
				else
				{
					const bool bSkipCompilationForODSC = !MaterialPtr->IsRequiredComplete() && (UE::Materials::GetMaterialBuildHost().IsShaderCompilationSkipped() || !UE::Materials::GetMaterialBuildHost().IsMaterialMapDDCEnabled());
					// If we aren't actually generating shadermaps, don't print the debug message that we are generating shadermaps.
					if (!bSkipCompilationForODSC)
					{
						const TCHAR* ShaderMapCondition;
						if (MaterialPtr->GameThreadShaderMap)
						{
							ShaderMapCondition = TEXT("Incomplete");
						}
						else
						{
							ShaderMapCondition = TEXT("Missing");
						}
						FString ShaderPlatformName = FGenericDataDrivenShaderPlatformInfo::GetName(MaterialPtr->GetShaderPlatform()).ToString();
						UE_LOGF(LogMaterial, Display, "%ls cached shadermap for %ls in %ls, %ls, %ls, %ls (DDC key hash: %ls), compiling. %ls",
							ShaderMapCondition,
							*MaterialPtr->GetFullPath(),
							*ShaderPlatformName,
							*LexToString(ShaderMapId.QualityLevel),
							*LexToString(ShaderMapId.FeatureLevel),
							ShaderMapId.LayoutParams.WithEditorOnly() ? TEXT("Editor") : TEXT("Game"),
							*DDCKeyHash,
							MaterialPtr->IsSpecialEngineMaterial() ? TEXT("Is special engine material.") : TEXT("")
						);
					}

#if WITH_EDITORONLY_DATA
					FStaticParameterSet StaticParameterSet;
					MaterialPtr->GetStaticParameterSet(StaticParameterSet);

					// If there's no cached shader map for this material, compile a new one.
					// This is just kicking off the async compile, GameThreadShaderMap will not be complete yet
					bShaderMapValid = MaterialPtr->BeginCompileShaderMap(ShaderMapId, StaticParameterSet, PrecompileMode, TargetPlatform);
#endif // WITH_EDITORONLY_DATA

					if (!bShaderMapValid)
					{
						// If it failed to compile the material, reset the shader map so the material isn't used.
						MaterialPtr->SetGameThreadShaderMap(nullptr);

						if (MaterialPtr->IsDefaultMaterial())
						{
							for (int32 ErrorIndex = 0; ErrorIndex < MaterialPtr->CompileErrors.Num(); ErrorIndex++)
							{
								// Always log material errors in an unsuppressed category
								UE_LOGF(LogMaterial, Warning, "\t%ls", *MaterialPtr->CompileErrors[ErrorIndex]);
							}

							// Assert if the default material could not be compiled, since there will be nothing for other failed materials to fall back on.
							if (UE::Materials::GetMaterialBuildHost().AreShaderErrorsFatal())
							{
								UE_LOGF(LogMaterial, Fatal, "Failed to compile default material %ls!", *MaterialPtr->GetFriendlyName());
							}
							else
							{
								UE_LOGF(LogMaterial, Error, "Failed to compile default material %ls!", *MaterialPtr->GetFriendlyName());
							}
						}
					}
				}
			}
			else
			{
				// We have a shader map, the shader map is incomplete, and we've been asked to compile.
				if (AllowShaderCompiling() &&
					!MaterialPtr->IsGameThreadShaderMapComplete() &&
					(PrecompileMode != EMaterialShaderPrecompileMode::None))
				{
					// Submit the remaining shaders in the map for compilation.
					MaterialPtr->SubmitCompileJobs_GameThread(EShaderCompileJobPriority::High);
				}
				else
				{
					// Clear outdated compile errors as we're not calling Translate on this path
					MaterialPtr->CompileErrors.Empty();
					MaterialPtr->ErrorExpressions.Empty();
				}
			}

			// Before reporting success: a nested edit or newer attempt during compilation rejects this one.
			if (!MaterialPtr->ValidateCacheAttempt())
			{
				return false;
			}
			if (CompletionCallback)
			{
				CompletionCallback(bShaderMapValid);
			}
			return bShaderMapValid;
		}; // Close the lambda
		Material.PendingCacheAttempt = MoveTemp(Attempt);
	}

	static bool ValidateCacheAttempt(const FMaterial& Material)
	{
		// Keep a pending attempt alive while its rejection resets the member. A running one is owned by FinishCacheShaders's stack.
		const TSharedPtr<FMaterialCacheAttempt> Pending = Material.PendingCacheAttempt;
		FMaterialCacheAttempt* Attempt = Material.RunningCacheAttempt ? Material.RunningCacheAttempt : Pending.Get();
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
		const bool bRunning = Attempt == Material.RunningCacheAttempt;
		if (bRunning && EditGeneration != 0 && Attempt->ValidatedEditGeneration == EditGeneration)
		{
			return true;
		}

		FString Reason;
		const bool bValid = Attempt->Validation->IsValid(Material, Reason);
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
		Tracker.QueueRejectedCacheAttempt(Material, Validation.GetOwner(), Validation.GetBaseMaterial(), Validation.GetBaseMaterialStateId());

		// A running completion may have begun a newer attempt. Never clear its pending data or shader-map associations.
		if (!Material.RunningCacheAttempt || !Material.PendingCacheAttempt)
		{
			if (Tracker.IsPending(Material))
			{
				Tracker.Remove(Material);
			}
			Material.PendingCacheAttempt.Reset();
			FMaterial* MutableThis = const_cast<FMaterial*>(&Material);
			if (MutableThis->ReleaseGameThreadCompilingShaderMap())
			{
				MutableThis->ReleaseRenderThreadCompilingShaderMap();
			}
			MutableThis->GameThreadPendingCompilerEnvironment.SafeRelease();
			if (Material.IsUsedForMaterialStats())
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
				*Material.GetAssetPath().ToString(), *LexToString(Material.GetShaderPlatform()), *LexToString(Material.GetQualityLevel()));
			return false;
		}

		// Name the owner object: the asset path of a transient or nested owner is only its package.
		const FString OwnerName = Owner->GetPathName();
#if DO_CHECK
		checkf(bValid, TEXT("Rejected stale material cache attempt for %s (%s, %s): %s"),
			*OwnerName, *LexToString(Material.GetShaderPlatform()), *LexToString(Material.GetQualityLevel()), *Reason);
#else
		UE_LOGF(LogMaterial, Error, "Rejected stale material cache attempt for %ls (%ls, %ls): %ls",
			*OwnerName, *LexToString(Material.GetShaderPlatform()), *LexToString(Material.GetQualityLevel()), *Reason);
#endif
		return false; // A disabled checkf expands to CA_ASSUME, so it must not erase this rejection path.
	}

	static bool FinishCacheShaders(const FMaterial& Material)
	{
		COOK_STAT(FScopedDurationTimer BlockingTimer(MaterialSharedCookStats::FinishCacheShadersSec));
		if (!Material.PendingCacheAttempt)
		{
			return false;
		}

		TRACE_CPUPROFILER_EVENT_SCOPE(FinishCacheShaders);

		// Take the attempt off the material before validation or completion can re-enter through a getter: a nested BeginCacheShaders
		// then begins a newer pending attempt and marks this one rejected, and nothing below resets the newer one.
		const TSharedPtr<FMaterialCacheAttempt> Attempt = MoveTemp(Material.PendingCacheAttempt);
		Material.PendingCacheAttempt.Reset();
		TGuardValue<FMaterialCacheAttempt*> RunningScope(Material.RunningCacheAttempt, Attempt.Get());

		// Before FFinishScope removes pending status or makes any cached result available to translation/compilation.
		if (!Material.ValidateCacheAttempt())
		{
			return false;
		}

		FMaterialAsyncCacheTracker::FFinishScope TrackerFinishScope(Material);
		return Attempt->Completion(MoveTemp(Attempt->Pending)) && !Attempt->bRejected;
	}

	static void CacheGivenTypes(
		FMaterial& Material,
		const TArray<const FVertexFactoryType*>& VFTypes,
		const TArray<const FShaderPipelineType*>& PipelineTypes,
		const TArray<const FShaderType*>& ShaderTypes)
	{
		if (Material.CompileErrors.Num())
		{
			UE_LOGF(LogMaterial, Warning, "Material failed to compile.");
			for (const FString& CompileError : Material.CompileErrors)
			{
				UE_LOGF(LogMaterial, Warning, "%ls", *CompileError);
			}

			return;
		}

		if (Material.bGameThreadShaderMapIsComplete.load(std::memory_order_relaxed))
		{
			UE_LOGF(LogMaterial, Verbose, "Cache given types for a material resource %ls with a complete ShaderMap", *Material.GetFriendlyName());
			return;
		}

		if (Material.GameThreadShaderMap)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::CacheGivenTypes);
			check(IsInGameThread());
			checkf(ShaderTypes.Num() == VFTypes.Num(), TEXT("The size of the shader type array and vertex factory type array must match."));
			checkf(PipelineTypes.Num() == ShaderTypes.Num(), TEXT("The size of the pipeline type array and shader type array must match.  Pass in null entries if pipelines are not used."));
			checkf(Material.GetGameThreadCompilingShaderMapId() != 0, TEXT("Material is not prepared to compile yet.  Please call CacheShaders first."));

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
						Material.GetGameThreadCompilingShaderMapId(),
						0,
						Material.GetShaderPlatform(),
						Material.GameThreadShaderMap->GetPermutationFlags(),
						&Material,
						Material.GameThreadShaderMap->GetCompilationOutput(),
						Material.GameThreadPendingCompilerEnvironment,
						VFType,
						PipelineType,
						CompileJobs,
						Material.GetDebugGroupName(),
						nullptr,
						nullptr);
				}
				else if (ShaderType->GetTypeForDynamicCast() == FShaderType::EShaderTypeForDynamicCast::Material)
				{
					const EShaderPermutationFlags ShaderPermutation = Material.GameThreadShaderMap->GetPermutationFlags();
					const FMaterialCompilationOutput& CompilationOutput = Material.GameThreadShaderMap->GetCompilationOutput();

					const uint32 CompilingShaderMapId = Material.GetGameThreadCompilingShaderMapId();
					const FMaterialShaderType* MaterialShaderType = ShaderType->GetMaterialShaderType();

					for (int32 PermutationId = 0; PermutationId < ShaderType->GetPermutationCount(); ++PermutationId)
					{
						const bool bShaderShouldCompile = MaterialShaderType->ShouldCompilePermutation(Material.GetShaderPlatform(), FCompilationShaderParameters(&Material, CompilationOutput), PermutationId, ShaderPermutation);
						if (!bShaderShouldCompile)
						{
							continue;
						}

						MaterialShaderType->BeginCompileShader(
							EShaderCompileJobPriority::ForceLocal,
							CompilingShaderMapId,
							PermutationId,
							&Material,
							Material.GameThreadShaderMap->GetCompilationOutput(),
							Material.GameThreadPendingCompilerEnvironment,
							Material.GetShaderPlatform(),
							ShaderPermutation,
							CompileJobs,
							Material.DebugGroupName,
							nullptr,
							nullptr);
					}
				}
				else if (ShaderType->GetTypeForDynamicCast() == FShaderType::EShaderTypeForDynamicCast::MeshMaterial)
				{
					const EShaderPermutationFlags ShaderPermutation = Material.GameThreadShaderMap->GetPermutationFlags();
					const FMaterialCompilationOutput& CompilationOutput = Material.GameThreadShaderMap->GetCompilationOutput();

					const FMeshMaterialShaderType* MeshMaterialShaderType = ShaderType->GetMeshMaterialShaderType();

					for (int32 PermutationId = 0; PermutationId < ShaderType->GetPermutationCount(); ++PermutationId)
					{
						const bool bShaderShouldCompile = MeshMaterialShaderType->ShouldCompilePermutation(Material.GetShaderPlatform(), FCompilationShaderParameters(&Material, CompilationOutput), VFType, PermutationId, ShaderPermutation);
						if (!bShaderShouldCompile)
						{
							continue;
						}

						ShaderType->AsMeshMaterialShaderType()->BeginCompileShader(
							EShaderCompileJobPriority::ForceLocal,
							Material.GetGameThreadCompilingShaderMapId(),
							PermutationId,
							Material.GetShaderPlatform(),
							ShaderPermutation,
							&Material,
							Material.GameThreadShaderMap->GetCompilationOutput(),
							Material.GameThreadPendingCompilerEnvironment,
							VFType,
							CompileJobs,
							Material.DebugGroupName,
							nullptr,
							nullptr);
					}
				}
			}

			// These jobs bypass FMaterialShaderMap::SubmitCompileJobs, which normally reports debug paths, so also report them here.
			UE::MaterialDebug::ReportShaderDebugInfoPath(Material, Material.GetShaderPlatform());

			GShaderCompilingManager->SubmitJobs(CompileJobs, Material.GetBaseMaterialPathName(), Material.GameThreadShaderMap->GetDebugDescription());
		}
	}

	static bool Translate(
		FMaterial& Material,
		const FMaterialShaderMapId& InShaderMapId,
		const FStaticParameterSet& InStaticParameters,
		const ITargetPlatform* InTargetPlatform,
		FMaterialCompilationOutput& OutCompilationOutput,
		TRefCountPtr<FSharedShaderCompilerEnvironment>& OutMaterialEnvironment)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::Translate);
		FTranslateMaterialParams Params;
		Params.Material = &Material;
		Params.TargetPlatform = InTargetPlatform;
		Params.FeatureLevel = InShaderMapId.FeatureLevel;
		Params.QualityLevel = InShaderMapId.QualityLevel;
		Params.StaticParameters = &InStaticParameters;
		Params.PreviewExpression = Material.GetMaterialGraphNodePreviewExpression();
		Params.PreviewOutputIndex = Material.GetMaterialGraphNodePreviewOutputIndex();
		Params.bPreviewLinear = Material.IsMaterialGraphPreviewLinear();
		Params.ShaderMapId = &InShaderMapId;
		Params.bAllowPixelDepthOffset = Material.AllowPixelDepthOffset();
		Params.OutCompileErrors = &Material.CompileErrors;
		Params.OutErrorExpressions = &Material.ErrorExpressions;

		// MaterialInsights is an editor-only diagnostic payload, kept on the resource that produced it.  Skip during cook, skip
		// for resources that are never inspected (preview thumbnails), and skip shader platforms the editor has no way to display
		// (see ShouldCaptureMaterialInsights), typically those compiled only for stats.
		if (Material.GetMaterialInterface() != nullptr && !IsRunningCookCommandlet() && Material.ShouldWriteMaterialInsights() && (Material.ShouldCaptureMaterialInsightsOnAnyPlatform() || ShouldCaptureMaterialInsights(Material.GetShaderPlatform())))
		{
			// Discard whatever the previous translation captured; these insights describe this translation only.
			Material.MaterialInsights = MakePimpl<FMaterialInsights>();
			Params.TargetInsights = Material.MaterialInsights.Get();
		}

		return MaterialTranslation::TranslateMaterialToHLSL(Params, OutCompilationOutput, OutMaterialEnvironment);
	}

	static bool BeginCompileShaderMap(
		FMaterial& Material,
		const FMaterialShaderMapId& ShaderMapId,
		const FStaticParameterSet& StaticParameterSet,
		EMaterialShaderPrecompileMode PrecompileMode,
		const ITargetPlatform* TargetPlatform)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FMaterial::BeginCompileShaderMap);
		bool bSuccess = false;

		STAT(double MaterialCompileTime = 0);

		TRefCountPtr<FMaterialShaderMap> NewShaderMap = new FMaterialShaderMap();
		NewShaderMap->SetIsFromMaterialStats(Material.IsUsedForMaterialStats());

		SCOPE_SECONDS_COUNTER(MaterialCompileTime);

		NewShaderMap->AssociateWithAsset(Material.GetAssetPath());

		// Generate the material shader code.
		FMaterialCompilationOutput NewCompilationOutput;
		TRefCountPtr<FSharedShaderCompilerEnvironment> MaterialEnvironment;
		bSuccess = Material.Translate(ShaderMapId, StaticParameterSet, TargetPlatform, NewCompilationOutput, MaterialEnvironment);
		// Before compiling or installing the translation: a DDC hit or a nested edit during translation can leave it stale.
		if (!Material.ValidateCacheAttempt())
		{
			return false;
		}

		if (bSuccess)
		{
			FShaderCompileUtilities::GenerateBrdfHeaders((EShaderPlatform)Material.GetShaderPlatform());
			FShaderCompileUtilities::ApplyDerivedDefines(*MaterialEnvironment, nullptr, (EShaderPlatform)Material.GetShaderPlatform());

			{
				// Get this material's override floating point precision setting
				EMaterialFloatPrecisionMode MaterialFloatPrecisionMode = EMaterialFloatPrecisionMode::MFPM_Default;
				const UMaterialInterface* MaterialInterface = Material.GetMaterialInterface();
				if (MaterialInterface)
				{
					MaterialFloatPrecisionMode = MaterialInterface->GetMaterial()->FloatPrecisionMode;
				}

				// Sets the floating point precision to be used for the PreshaderBuffer uniform. This is controlled via this material's floating point override set in the material editor
				EShaderPrecisionModifier::Type ParameterPrecision = (IsMobilePlatform((EShaderPlatform)Material.GetShaderPlatform()) && MaterialFloatPrecisionMode == MFPM_Half_WithShaderParameters) ? EShaderPrecisionModifier::Half : EShaderPrecisionModifier::Float;
				// Mobile-preview: on D3D PCD3D_ES3_1 the constant buffer stays FP32 in memory, as D3D doesn't natively support half
				// types in uniform buffers (would need manual unpacking logic).  So to emulate the lower precision with minimal added
				// complexity, we round-trip the PreshaderBuffer floats through FFloat16 when the uniform buffer is filled.
				const bool bQuantizePreshaderToHalf = MaterialFloatPrecisionMode == MFPM_Half_WithShaderParameters
					&& ShouldEnableMobilePreviewHalfPrecision((EShaderPlatform)Material.GetShaderPlatform());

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

				Material.SetupMaterialEnvironment(UniformBufferStructs, FMaterialUniformView(NewCompilationOutput), *MaterialEnvironment);
				for (FShaderParametersMetadata* UniformBufferStruct : UniformBufferStructs)
				{
					delete UniformBufferStruct;
				}
			}

			// we can ignore requests for synch compilation if we are compiling for a different platform than we're running, or we're a commandlet that doesn't render (e.g. cooker)
			const bool bCanIgnoreSynchronousRequirement = (TargetPlatform && !TargetPlatform->IsRunningPlatform()) || (IsRunningCommandlet() && !IsAllowCommandletRendering());
			// A client refuses to start without a complete map for the default and special engine materials, so those compile even here.
			const bool bSkipCompilationForODSC = !Material.IsRequiredComplete() && GShaderCompilingManager->IsShaderCompilationSkipped();
			if (bSkipCompilationForODSC)
			{
				// Force compilation off.
				PrecompileMode = EMaterialShaderPrecompileMode::None;
			}
			else if (!bCanIgnoreSynchronousRequirement && Material.RequiresSynchronousCompilation())
			{
				// Force sync compilation by material
				PrecompileMode = EMaterialShaderPrecompileMode::Synchronous;
			}
			else if (!GShaderCompilingManager->AllowAsynchronousShaderCompiling() && PrecompileMode != EMaterialShaderPrecompileMode::None)
			{
				// No support for background async compile
				PrecompileMode = EMaterialShaderPrecompileMode::Synchronous;
			}
			NewShaderMap->Compile(&Material, ShaderMapId, MaterialEnvironment, NewCompilationOutput, Material.GetShaderPlatform(), PrecompileMode);

			// early in the startup we can save some time by compiling all special/default materials asynchronously, even if normally they are synchronous
			if (PrecompileMode == EMaterialShaderPrecompileMode::Synchronous && !PoolSpecialMaterialsCompileJobs())
			{
				// If this is a synchronous compile, assign the compile result to the output
				check(NewShaderMap->GetCompilingId() == 0u);
				if (NewShaderMap->CompiledSuccessfully())
				{
					NewShaderMap->FinalizeContent();
					Material.SetGameThreadShaderMap(NewShaderMap);
				}
				else
				{
					Material.SetGameThreadShaderMap(nullptr);
				}
			}
			else if (PrecompileMode == EMaterialShaderPrecompileMode::None && bSkipCompilationForODSC)
			{
				// We didn't perform a compile so do ODSC specific cleanup here.
				Material.ReleaseGameThreadCompilingShaderMap();
				Material.ReleaseRenderThreadCompilingShaderMap();

				NewShaderMap->ReleaseCompilingId();
				check(NewShaderMap->GetCompilingId() == 0u);

				// Tell the map it was successful even though we didn't compile shaders into.
				// This ensures the map will be saved and cooked out.
				NewShaderMap->SetCompiledSuccessfully(true);

				// We didn't compile any shaders but still assign the result
				NewShaderMap->FinalizeContent();
				Material.SetGameThreadShaderMap(NewShaderMap);
			}
			else
			{
				Material.SetGameThreadShaderMap(NewShaderMap->AcquireFinalizedClone());
			}
		}

		INC_FLOAT_STAT_BY(STAT_ShaderCompiling_MaterialCompiling, (float)MaterialCompileTime);
		INC_FLOAT_STAT_BY(STAT_ShaderCompiling_MaterialShaders, (float)MaterialCompileTime);

		return bSuccess;
	}

	static void SubmitCompileJobs_GameThread(FMaterial& Material, EShaderCompileJobPriority Priority)
	{
		check(IsInGameThread());

		// A pending attempt the tracker owns has no compiling shader map yet; finishing it validates it and starts its compile. Other
		// pending attempts (full-map DDC loads) keep submitting nothing until they finish on their own, as before.
		if (Material.PendingCacheAttempt && FMaterialAsyncCacheTracker::Get().IsPending(Material) && !Material.FinishCacheShaders())
		{
			return;
		}

		if (Material.GameThreadCompilingShaderMapId != 0u && Material.GameThreadShaderMap)
		{
			const EShaderCompileJobPriority SubmittedPriority = Material.GameThreadShaderMapSubmittedPriority;

			// To avoid as much useless work as possible, we make sure to submit our compile jobs only once per priority upgrade.
			if (Material.GameThreadShaderMapSubmittedPriority == EShaderCompileJobPriority::None || Priority > SubmittedPriority)
			{
				check(Material.GameThreadPendingCompilerEnvironment.IsValid());

				Material.GameThreadShaderMapSubmittedPriority = Priority;
				Material.GameThreadShaderMap->SubmitCompileJobs(Material.GameThreadCompilingShaderMapId, &Material, Material.GameThreadPendingCompilerEnvironment, Priority);
			}
		}
	}

	static void SubmitCompileJobs_RenderThread(const FMaterial& Material, EShaderCompileJobPriority Priority)
	{
		check(IsInParallelRenderingThread());
		if (Material.RenderingThreadCompilingShaderMapId != 0u && Material.RenderingThreadShaderMap)
		{
			// std::atomic don't support enum class, so we have to make sure our cast assumptions are respected.
			static_assert((int8)EShaderCompileJobPriority::None == -1 && EShaderCompileJobPriority::Low < EShaderCompileJobPriority::ForceLocal, "Revise EShaderCompileJobPriority cast assumptions");
			EShaderCompileJobPriority SubmittedPriority = (EShaderCompileJobPriority)Material.RenderingThreadShaderMapSubmittedPriority.load(std::memory_order_relaxed);

			// To avoid as much useless work as possible, we make sure to submit our compile jobs only once per priority upgrade.
			if (SubmittedPriority == EShaderCompileJobPriority::None || Priority > SubmittedPriority)
			{
				Material.RenderingThreadShaderMapSubmittedPriority = (int8)Priority;
				Material.RenderingThreadShaderMap->SubmitCompileJobs(Material.RenderingThreadCompilingShaderMapId, &Material, Material.RenderingThreadPendingCompilerEnvironment, Priority);
			}
		}
	}

	static uint64 GetReferencedTexturesHash(const FMaterial& Material)
	{
		FXxHash64Builder HashState;

		const TArray<TObjectPtr<UObject>>& ReferencedTextures = Material.GetMatDefaultTextures();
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
		if (MaterialShaderQualitySettings->HasPlatformQualitySettings(Material.GetShaderPlatform(), Material.QualityLevel))
		{
			MaterialShaderQualitySettings->GetShaderPlatformQualitySettings(Material.GetShaderPlatform())->AppendToHashState(Material.QualityLevel, HashState);
		}

		return HashState.Finalize().Hash;
	}

	static uint64 GetExpressionIncludesHash(const FMaterial& Material)
	{
		FXxHash64Builder HashState;

		for (const FString& ExpressionIncludeFilePath : Material.GetCachedExpressionData().EditorOnlyData->ExpressionIncludeFilePaths)
		{
			checkf(!ExpressionIncludeFilePath.IsEmpty(), TEXT("Expression include path is empty but it should have been previously validated."));

			const FShaderHash& FileHash = GetShaderFileHash(*ExpressionIncludeFilePath, Material.GetShaderPlatform());
			HashState.Update(&FileHash.Hash, sizeof(FileHash.Hash));
		}

		return HashState.Finalize().Hash;
	}

	static bool GetMaterialExpressionSource(FMaterial& Material, FString& OutSource)
	{
		const ITargetPlatform* TargetPlatform = nullptr;

		FMaterialShaderMapId ShaderMapId;
		Material.BuildShaderMapId(ShaderMapId, TargetPlatform);
		FStaticParameterSet StaticParameterSet;
		Material.GetStaticParameterSet(StaticParameterSet);

		FMaterialCompilationOutput NewCompilationOutput;
		TRefCountPtr<FSharedShaderCompilerEnvironment> MaterialEnvironment;
		const bool bSuccess = Material.Translate(ShaderMapId, StaticParameterSet, TargetPlatform, NewCompilationOutput, MaterialEnvironment);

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
					LegacyParams.Material = &Material;
					LegacyParams.TargetPlatform = TargetPlatform;
					LegacyParams.FeatureLevel = ShaderMapId.FeatureLevel;
					LegacyParams.QualityLevel = Material.GetQualityLevel();
					LegacyParams.StaticParameters = &StaticParameterSet;
					LegacyParams.ShaderMapId = &ShaderMapId;
					LegacyParams.bAllowPixelDepthOffset = Material.AllowPixelDepthOffset();
					MaterialTranslation::TranslateMaterialToHLSL(LegacyParams, LegacyNewCompilationOutput, LegacyMaterialEnvironment);
				}

				if (CVarMaterialEdPreshaderDumpToHLSL.GetValueOnGameThread())
				{
					OutSource.AppendChar('\n');

					TMap<FString, uint32> ParameterReferences;
					FMaterialRenderContext MaterialContext(nullptr, Material, nullptr);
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
	}

	static void GetPreshaderStats(const FMaterial& Material, FPreshaderStats& OutStats)
	{
		OutStats = FPreshaderStats();

		const FMaterialShaderMap* ShaderMap = Material.GetGameThreadShaderMap();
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
			FMaterialRenderContext MaterialContext(nullptr, Material, nullptr);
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
	}

	static void UpdateEditorLoadedMaterialResources(EShaderPlatform InShaderPlatform)
	{
		for (TSet<FMaterial*>::TIterator It(FMaterial::EditorLoadedMaterialResources); It; ++It)
		{
			FMaterial* CurrentMaterial = *It;
			if (!CurrentMaterial->GetGameThreadShaderMap() || !CurrentMaterial->GetGameThreadShaderMap()->IsComplete(CurrentMaterial, true))
			{
				CurrentMaterial->CacheShaders();
			}
		}
	}

	static void PrepareDestroy_GameThread(FMaterial& Material)
	{
		FMaterialAsyncCacheTracker::Get().Remove(Material);
		Material.PendingCacheAttempt.Reset();
		if (Material.RunningCacheAttempt)
		{
			Material.RunningCacheAttempt->bRejected = true;
		}
	}

	static void AppendCompileStateDebugInfo(const FMaterial& Material, FStringBuilderBase& OutDebugInfo)
	{
		check(IsInGameThread());

		if (Material.PendingCacheAttempt && Material.PendingCacheAttempt->Pending && !Material.PendingCacheAttempt->Pending->IsReady())
		{
			OutDebugInfo << "Pending async DDC load\n";
		}
		else if (Material.GetGameThreadCompilingShaderMapId() != 0u)
		{
			FMaterialShaderMap* CompilingShaderMap = FMaterialShaderMap::FindCompilingShaderMap(Material.GetGameThreadCompilingShaderMapId());
			if (CompilingShaderMap)
			{
				CompilingShaderMap->AppendCompileStateDebugInfo(OutDebugInfo);
			}
		}
		else
		{
			FMaterialShaderMap* ShaderMap = Material.GetGameThreadShaderMap();
			OutDebugInfo << "Compilation not executing; shadermap is " << (!ShaderMap ? "null" : (ShaderMap->IsComplete(&Material, true) ? "complete" : "incomplete")) << "\n";
		}
	}

	static void SubmitOnDemandCompileJobs(
		const FMaterial& Material,
		TArray<TRefCountPtr<FShaderCommonCompileJob>>& CompileJobs,
		const FMaterialShaderMap& ShaderMap)
	{
		// These jobs bypass FMaterialShaderMap::SubmitCompileJobs, which normally reports debug paths, so also report them here.
		UE::MaterialDebug::ReportShaderDebugInfoPath(Material, Material.GetShaderPlatform());
		GShaderCompilingManager->SubmitJobs(CompileJobs, Material.GetBaseMaterialPathName(), ShaderMap.GetDebugDescription());
	}

	static EMaterialTranslateValidationFlags Resource_GetMaterialTranslateValidationFlags(const FMaterialResource& Resource)
	{
		return Resource.Material->GetPartial<FMaterialBuildData>().GetMaterialTranslateValidationFlags();
	}

	static bool Resource_CheckInValidStateForCompilation(const FMaterialResource& Resource, FMaterialCompiler* Compiler)
	{
		return Resource.Material && Resource.Material->GetPartial<FMaterialBuildData>().CheckInValidStateForCompilation(Compiler);
	}
};

void FMaterial_AddShaderMapIDsWithUnfinishedCompilationImpl(FMaterial& Material, TArray<int32>& ShaderMapIds)
{
	FMaterialSharedBuildAccess::AddShaderMapIDsWithUnfinishedCompilation(Material, ShaderMapIds);
}

bool FMaterial_IsCompilationFinishedImpl(const FMaterial& Material)
{
	return FMaterialSharedBuildAccess::IsCompilationFinished(Material);
}

void FMaterial_CancelSupersededPendingCacheImpl(FMaterial& Material)
{
	FMaterialSharedBuildAccess::CancelSupersededPendingCache(Material);
}

void FMaterial_CancelCompilationImpl(FMaterial& Material)
{
	FMaterialSharedBuildAccess::CancelCompilation(Material);
}

void FMaterial_FinishCompilationImpl(FMaterial& Material)
{
	FMaterialSharedBuildAccess::FinishCompilation(Material);
}

void FMaterial_FinishCompilationBatchImpl(const TCHAR* MaterialName, const TArray<FMaterial*>& MaterialsToCompile)
{
	FMaterialSharedBuildAccess::FinishCompilationBatch(MaterialName, MaterialsToCompile);
}

void FMaterial_SetCompilingShaderMapImpl(FMaterial& Material, FMaterialShaderMap* InMaterialShaderMap)
{
	FMaterialSharedBuildAccess::SetCompilingShaderMap(Material, InMaterialShaderMap);
}

bool FMaterial_ReleaseGameThreadCompilingShaderMapImpl(FMaterial& Material)
{
	return FMaterialSharedBuildAccess::ReleaseGameThreadCompilingShaderMap(Material);
}

bool FMaterial_TryMakeCookedShaderMapCompilableImpl(FMaterial& Material, FString& OutFailureReason)
{
	return FMaterialSharedBuildAccess::TryMakeCookedShaderMapCompilable(Material, OutFailureReason);
}

void FMaterial_SetupMaterialEnvironmentImpl(
	const FMaterial& Material,
	TConstArrayView<FShaderParametersMetadata*> InUniformBufferStructs,
	const FMaterialUniformView& InUniforms,
	FShaderCompilerEnvironment& OutEnvironment)
{
	FMaterialSharedBuildAccess::SetupMaterialEnvironment(Material, InUniformBufferStructs, InUniforms, OutEnvironment);
}

FString FMaterial_GetUniqueAssetNameImpl(const FMaterial& Material, const FMaterialShaderMapId& ShaderMapId)
{
	return FMaterialSharedBuildAccess::GetUniqueAssetName(Material, ShaderMapId);
}

void FMaterial_BeginCacheShadersImpl(
	FMaterial& Material,
	const FMaterialShaderMapId& ShaderMapId,
	EMaterialShaderPrecompileMode PrecompileMode,
	const ITargetPlatform* TargetPlatform,
	TUniqueFunction<void(bool bSuccess)>&& CompletionCallback)
{
	FMaterialSharedBuildAccess::BeginCacheShaders(Material, ShaderMapId, PrecompileMode, TargetPlatform, MoveTemp(CompletionCallback));
}

bool FMaterial_ValidateCacheAttemptImpl(const FMaterial& Material)
{
	return FMaterialSharedBuildAccess::ValidateCacheAttempt(Material);
}

bool FMaterial_FinishCacheShadersImpl(const FMaterial& Material)
{
	return FMaterialSharedBuildAccess::FinishCacheShaders(Material);
}

void FMaterial_CacheGivenTypesImpl(
	FMaterial& Material,
	const TArray<const FVertexFactoryType*>& VFTypes,
	const TArray<const FShaderPipelineType*>& PipelineTypes,
	const TArray<const FShaderType*>& ShaderTypes)
{
	FMaterialSharedBuildAccess::CacheGivenTypes(Material, VFTypes, PipelineTypes, ShaderTypes);
}

bool FMaterial_TranslateImpl(
	FMaterial& Material,
	const FMaterialShaderMapId& InShaderMapId,
	const FStaticParameterSet& InStaticParameters,
	const ITargetPlatform* InTargetPlatform,
	FMaterialCompilationOutput& OutCompilationOutput,
	TRefCountPtr<FSharedShaderCompilerEnvironment>& OutMaterialEnvironment)
{
	return FMaterialSharedBuildAccess::Translate(Material, InShaderMapId, InStaticParameters, InTargetPlatform, OutCompilationOutput, OutMaterialEnvironment);
}

bool FMaterial_BeginCompileShaderMapImpl(
	FMaterial& Material,
	const FMaterialShaderMapId& ShaderMapId,
	const FStaticParameterSet& StaticParameterSet,
	EMaterialShaderPrecompileMode PrecompileMode,
	const ITargetPlatform* TargetPlatform)
{
	return FMaterialSharedBuildAccess::BeginCompileShaderMap(Material, ShaderMapId, StaticParameterSet, PrecompileMode, TargetPlatform);
}

void FMaterial_SubmitCompileJobs_GameThreadImpl(FMaterial& Material, EShaderCompileJobPriority Priority)
{
	FMaterialSharedBuildAccess::SubmitCompileJobs_GameThread(Material, Priority);
}

void FMaterial_SubmitCompileJobs_RenderThreadImpl(const FMaterial& Material, EShaderCompileJobPriority Priority)
{
	FMaterialSharedBuildAccess::SubmitCompileJobs_RenderThread(Material, Priority);
}

uint64 FMaterial_GetReferencedTexturesHashImpl(const FMaterial& Material)
{
	return FMaterialSharedBuildAccess::GetReferencedTexturesHash(Material);
}

uint64 FMaterial_GetExpressionIncludesHashImpl(const FMaterial& Material)
{
	return FMaterialSharedBuildAccess::GetExpressionIncludesHash(Material);
}

bool FMaterial_GetMaterialExpressionSourceImpl(FMaterial& Material, FString& OutSource)
{
	return FMaterialSharedBuildAccess::GetMaterialExpressionSource(Material, OutSource);
}

void FMaterial_GetPreshaderStatsImpl(const FMaterial& Material, FPreshaderStats& OutStats)
{
	FMaterialSharedBuildAccess::GetPreshaderStats(Material, OutStats);
}

void FMaterial_UpdateEditorLoadedMaterialResourcesImpl(EShaderPlatform InShaderPlatform)
{
	FMaterialSharedBuildAccess::UpdateEditorLoadedMaterialResources(InShaderPlatform);
}

void FMaterial_PrepareDestroy_GameThreadImpl(FMaterial& Material)
{
	FMaterialSharedBuildAccess::PrepareDestroy_GameThread(Material);
}

void FMaterial_AppendCompileStateDebugInfoImpl(const FMaterial& Material, FStringBuilderBase& OutDebugInfo)
{
	FMaterialSharedBuildAccess::AppendCompileStateDebugInfo(Material, OutDebugInfo);
}

void FMaterial_SubmitOnDemandCompileJobsImpl(
	const FMaterial& Material,
	TArray<TRefCountPtr<FShaderCommonCompileJob>>& CompileJobs,
	const FMaterialShaderMap& ShaderMap)
{
	FMaterialSharedBuildAccess::SubmitOnDemandCompileJobs(Material, CompileJobs, ShaderMap);
}

EMaterialTranslateValidationFlags FMaterialResource_GetMaterialTranslateValidationFlagsImpl(const FMaterialResource& Resource)
{
	return FMaterialSharedBuildAccess::Resource_GetMaterialTranslateValidationFlags(Resource);
}

bool FMaterialResource_CheckInValidStateForCompilationImpl(const FMaterialResource& Resource, FMaterialCompiler* Compiler)
{
	return FMaterialSharedBuildAccess::Resource_CheckInValidStateForCompilation(Resource, Compiler);
}

int32 MaterialInterface_CompilePropertyImpl(UMaterialInterface& Material, FMaterialCompiler* Compiler, EMaterialProperty Property, uint32 ForceCastFlags)
{
	int32 Result = INDEX_NONE;

	if (Material.IsPropertyActive(Property))
	{
		Result = Material.CompilePropertyEx(Compiler, FMaterialAttributeDefinitionMap::GetID(Property));
	}
	else
	{
		Result = FMaterialAttributeDefinitionMap::CompileDefaultExpression(Compiler, Property);
	}

	if (Result == INDEX_NONE && Property == MP_FrontMaterial && Substrate::IsSubstrateEnabled())
	{
		Result = Compiler->SubstrateCreateAndRegisterNullMaterial();
	}

	if (Result != INDEX_NONE)
	{
		// Cast is always required to go between float and LWC
		const EMaterialValueType ResultType = Compiler->GetParameterType(Result);
		const EMaterialValueType PropertyType = FMaterialAttributeDefinitionMap::GetValueType(Property);
		if ((ForceCastFlags & MFCF_ForceCast) || IsLWCType(ResultType) != IsLWCType(PropertyType))
		{
			Result = Compiler->ForceCast(Result, PropertyType, ForceCastFlags);
		}
	}

	return Result;
}

void MaterialInterface_AnalyzeMaterialTranslationOutputImpl(
	UMaterialInterface& Material,
	FMaterialResource* MaterialResource,
	EShaderPlatform ShaderPlatform,
	bool ValidationMode,
	FMaterialAnalysisResult& OutResult)
{
	// The dispatch derives the platform from the resource, so a caller requesting a different one would silently analyze something else.
	// We could remove the ShaderPlatform parameter if we don't mind deprecating the API.
	if (!ensureMsgf(MaterialResource->GetShaderPlatform() == ShaderPlatform,
		TEXT("AnalyzeMaterialTranslationOutput called with a shader platform that does not match the resource.")))
	{
		// Leave an error string so consumers reading GetCompileErrors report the misuse rather than a bare translation failure.
		MaterialResource->SetCompileErrors({ TEXT("AnalyzeMaterialTranslationOutput called with a shader platform that does not match the resource.") });
		OutResult = {};
		return;
	}

	FStaticParameterSet StaticParamSet;
	MaterialResource->GetStaticParameterSet(StaticParamSet);

	FMaterialShaderMapId ShaderMapId;
	MaterialResource->BuildShaderMapId(ShaderMapId, nullptr);

	FMaterialCompilationOutput TempOutput;
	TRefCountPtr<FSharedShaderCompilerEnvironment> MaterialEnvironment;

	FTranslateMaterialParams Params;
	Params.Material = MaterialResource;
	Params.TargetPlatform = nullptr;
	Params.FeatureLevel = ShaderMapId.FeatureLevel;
	Params.QualityLevel = MaterialResource->GetQualityLevel();
	Params.StaticParameters = &StaticParamSet;
	Params.ShaderMapId = &ShaderMapId;
	Params.OutCompileErrors = &MaterialResource->GetCompileErrorsMutable();
	Params.OutErrorExpressions = &MaterialResource->GetErrorExpressionsMutable();
	Params.bValidationMode = ValidationMode;
	Params.bForceDisableTranslationDDC = true;
	Params.bForceLegacyCompatibilityValidation = true;

	OutResult.bTranslationSuccess = MaterialTranslation::TranslateMaterialToHLSL(Params, TempOutput, MaterialEnvironment);
	OutResult.EstimatedNumTextureSamplesVS = TempOutput.EstimatedNumTextureSamplesVS;
	OutResult.EstimatedNumTextureSamplesPS = TempOutput.EstimatedNumTextureSamplesPS;

	// This condition mirrors the dispatch inside TranslateMaterialToHLSL exactly, including the
	// restrictive mode override, so it agrees with the translator that actually ran.
	if (ShaderMapId.bUsingNewHLSLGenerator)
	{
		OutResult.SamplerEstimateBias = GetMIRSamplerEstimateBias();
	}
	else
	{
		OutResult.SamplerEstimateBias = 0;
	}
}

bool MaterialInterface_IsTextureReferencedByPropertyImpl(UMaterialInterface& Material, EMaterialProperty InProperty, const UTexture* InTexture)
{
	class FFindTextureVisitor : public IMaterialExpressionVisitor
	{
	public:
		explicit FFindTextureVisitor(const UTexture* InTexture) : Texture(InTexture), FoundTexture(false) {}

		virtual EMaterialExpressionVisitResult Visit(UMaterialExpression* InExpression) override
		{
			const UMaterialExpression::ReferencedTextureArray ReferencedTextures = InExpression->GetReferencedTextures();
			if (ReferencedTextures.Contains(Texture))
			{
				FoundTexture = true;
				return MVR_STOP;
			}
			return MVR_CONTINUE;
		}

		const UTexture* Texture;
		bool FoundTexture;
	};

	FMaterialResource* MaterialResource = Material.GetMaterialResource(GMaxRHIShaderPlatform);
	if (!MaterialResource)
	{
		return false;
	}

	FMaterialCompilationOutput TempOutput;
	FMaterialShaderMapId ShaderMapID;
	MaterialResource->BuildShaderMapId(ShaderMapID, nullptr);
	FStaticParameterSet StaticParamSet;
	MaterialResource->GetStaticParameterSet(StaticParamSet);
	FHLSLMaterialTranslator MaterialTranslator(MaterialResource, TempOutput, StaticParamSet, GMaxRHIShaderPlatform, MaterialResource->GetQualityLevel(), GMaxRHIFeatureLevel);

	FFindTextureVisitor Visitor(InTexture);
	MaterialTranslator.VisitExpressionsForProperty(InProperty, Visitor);
	return Visitor.FoundTexture;
}

#endif // WITH_EDITOR

} // namespace UE::Materials::Private

#if WITH_EDITOR

void RecordConservativeShaderParameters(FMaterialKeyGeneratorContext& Context, FConservativeShaderParameters& Parameters)
{
	Context.Record("MaterialShaderParametersBase", static_cast<FMaterialShaderParametersBase&>(Parameters));
	Context.Record("MaterialShaderTags", Parameters.MaterialShaderTags);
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
