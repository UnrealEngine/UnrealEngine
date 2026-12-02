// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialInstance.h"
#include "Materials/MaterialEditorOnlyData.h"
#if WITH_EDITORONLY_DATA
#include "Materials/MaterialBuildData.h"
#endif

#include "DataDrivenShaderPlatformInfo.h"
#include "FinalPostProcessSettings.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "Async/SharedLock.h"
#include "Async/UniqueLock.h"
#include "Stats/StatsMisc.h"
#include "EngineModule.h"
#include "Engine/Font.h"
#include "Engine/Texture.h"
#include "Engine/TextureCollection.h"
#include "Materials/Material.h"
#include "UObject/Package.h"
#include "Materials/MaterialExpressionStaticBoolParameter.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UObjectThreadContext.h"
#include "MeshUVChannelInfo.h"
#include "UObject/LinkerLoad.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "PipelineStateCache.h"
#include "UnrealEngine.h"
#include "MaterialDomain.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionDoubleVectorParameter.h"
#include "Materials/MaterialExpressionTextureCollectionParameter.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionTextureSampleParameter.h"
#include "Materials/MaterialExpressionFontSampleParameter.h"
#include "Materials/MaterialExpressionMaterialAttributeLayers.h"
#include "Materials/MaterialExpressionRuntimeVirtualTextureSampleParameter.h"
#include "Materials/MaterialExpressionSparseVolumeTextureSample.h"
#include "Materials/MaterialExpressionStaticComponentMaskParameter.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceUpdateParameterSet.h"
#include "Materials/MaterialInstanceSupport.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialSharedPrivate.h"
#include "Engine/SubsurfaceProfile.h"
#include "Engine/SpecularProfile.h"
#include "Engine/ToonProfile.h"
#include "MaterialCache/MaterialCacheField.h"
#include "Materials/MaterialExpressionMaterialCacheFieldParameter.h"
#include "ProfilingDebugging/CookStats.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "ProfilingDebugging/LoadTimeTracker.h"
#include "ObjectCacheEventSink.h"
#include "Components/PrimitiveComponent.h"
#include "Components/ComponentInterfaces.h"
#include "Engine/World.h"
#include "Interfaces/ITargetPlatform.h"
#include "AutoRTFM.h"
#include "Containers/Ticker.h"
#include "Materials/MaterialRenderProxyDependencies.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/LazySingleton.h"
#include "RenderUtils.h"
#include "Math/PerspectiveMatrix.h"
#include "SceneManagement.h"
#include "SceneProxies/DecalSceneProxy.h"
#include "ShaderCodeLibrary.h"
#include "Curves/CurveLinearColor.h"
#include "Curves/CurveLinearColorAtlas.h"
#include "EditorSupportDelegates.h"
#include "Misc/PathViews.h"
#include "Misc/ScopedSlowTask.h"
#include "RendererInterface.h"
#include "ShaderPlatformQualitySettings.h"
#include "MaterialShaderQualitySettings.h"
#include "Stats/StatsTrace.h"
#include "UObject/EditorObjectVersion.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/ReleaseObjectVersion.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "ShaderCompiler.h"
#include "MaterialCachedData.h"
#include "ComponentRecreateRenderStateContext.h"
#include "UObject/UE5ReleaseStreamObjectVersion.h"
#include "VT/RuntimeVirtualTexture.h"
#include "LocalVertexFactory.h"
#include "PSOPrecacheMaterial.h"

#if WITH_EDITORONLY_DATA
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialInstanceBuildData.h"
#endif

#if WITH_EDITOR
#include "Cooker/CookDependency.h"
#include "Cooker/CookEvents.h"
#include "Editor/IEditorEngineProvider.h"
#include "Materials/MaterialEditorBridge.h"
#include "Materials/MaterialInterfaceCookData.h"
#include "Materials/Translation/MaterialTranslator.h"
#include "Misc/DataValidation.h"
#include "Misc/PackageAccessTracking.h"
#include "Misc/TransactionObjectEvent.h"
#include "String/ParseTokens.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/ICookInfo.h"
#include "UObject/ObjectKey.h"
#include <atomic>
#endif

#if WITH_ODSC
#include "ODSC/ODSCManager.h"
#endif

#include "MaterialAsyncCacheTracker.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialInstance)

#if WITH_EDITORONLY_DATA
const UClass* UMaterialInstance::GetEditorOnlyDataClass() const
{
	return UMaterialInstanceEditorOnlyData::StaticClass();
}

UMaterialInstanceEditorOnlyData* UMaterialInstance::GetEditorOnlyData()
{
	return CastChecked<UMaterialInstanceEditorOnlyData>(Super::GetEditorOnlyData(), ECastCheckedType::NullAllowed);
}

const UMaterialInstanceEditorOnlyData* UMaterialInstance::GetEditorOnlyData() const
{
	return CastChecked<UMaterialInstanceEditorOnlyData>(Super::GetEditorOnlyData(), ECastCheckedType::NullAllowed);
}
#endif // WITH_EDITORONLY_DATA

// Per-frame counters for the proxy elision, meant to be read against r.Material.MIDRenderProxyCreationMode A/B captures.
CSV_DEFINE_CATEGORY_MODULE(ENGINE_API, MaterialInstance, true);

extern TAutoConsoleVariable<bool> CVarMaterialAutoEnableNaniteAssemblyUsage;

#if WITH_EDITOR
static bool GCleanupTextureOverrides = true;
static FAutoConsoleVariableRef CVarCleanupTextureOverrides(
	TEXT("r.Material.CleanupTextureOverrides"),
	GCleanupTextureOverrides,
	TEXT("If enabled, stale texture overrides whose parameter is unreachable (removed from the base material,"
		" or behind a disabled static switch branch) are removed on editor save.\n"));

static bool GShouldStripUnusedParameters = false;
static FAutoConsoleVariableRef CVarStripUnusedParameters(
	TEXT("r.Material.StripUnusedParameters"),
	GShouldStripUnusedParameters,
	TEXT("If enabled, unused parameters will be discarded at cook time.\n"),
	ECVF_ReadOnly);

static bool GRestoreStrippedParametersAfterCookSave = true;
static FAutoConsoleVariableRef CVarRestoreStrippedParametersAfterCookSave(
	TEXT("r.Material.RestoreStrippedParametersAfterCookSave"),
	GRestoreStrippedParametersAfterCookSave,
	TEXT("If enabled, the cook-time unused-parameter strip is reverted on the live instance after each save so repeated saves observe the same parameters. Disabling restores the legacy behavior where the strip persists across saves (a cook-determinism false-positive source).\n"),
	ECVF_ReadOnly);

static bool GMICParameterLookupCache = false;
static FAutoConsoleVariableRef CVarMICParameterLookupCache(
	TEXT("cook.MICParameterLookupCache"),
	GMICParameterLookupCache,
	TEXT("UMaterialInstance::UpdateParameters: hash the parent's cached parameter GUIDs for large parameter sets and, in the cook commandlet, ")
	TEXT("memoize the by-name expression search per base material and parameter type. Same results as the uncached search.\n"),
	ECVF_Default);

static int32 GMICParameterLookupCacheMinWork = 1024;
static FAutoConsoleVariableRef CVarMICParameterLookupCacheMinWork(
	TEXT("cook.MICParameterLookupCache.MinWork"),
	GMICParameterLookupCacheMinWork,
	TEXT("With cook.MICParameterLookupCache enabled, the minimum NumParameters * NumCachedParams product for which UMaterialInstance::UpdateParameters builds the cached parameter GUID hash index instead of using the linear scan.\n"),
	ECVF_Default);

namespace MaterialInstance_Private
{
	namespace ParameterLookupCache
	{
		struct FKey
		{
			FObjectKey Material;
			const UClass* ExpressionClass = nullptr;

			bool operator==(const FKey& Other) const
			{
				return Material == Other.Material && ExpressionClass == Other.ExpressionClass;
			}

			friend uint32 GetTypeHash(const FKey& Key)
			{
				return HashCombineFast(GetTypeHash(Key.Material), GetTypeHash(Key.ExpressionClass));
			}
		};

		static bool AffectsParameterLookup(const UObject* Object)
		{
			return Object && (Object->IsA<UMaterial>() || Object->IsA<UMaterialFunctionInterface>() || Object->IsA<UMaterialExpression>());
		}

		/**
		 * Memoized UpdateParameter_FullTraversal answers. Entries are read and written on the game thread only. An entry is only
		 * added once every object its traversal visited has finished loading; after that the graph changes only through editor
		 * operations, which broadcast the delegates below and drop the whole cache. Entries are keyed weakly and pruned after GC.
		 */
		class FCache
		{
		public:
			static FCache& Get()
			{
				// Leaked on purpose so the delegate bindings never outlive the cache during static destruction.
				static FCache* Instance = new FCache();
				return *Instance;
			}

			struct FEntry
			{
				TSharedRef<const FParameterGuidsByName> Guids;
				bool bHasLayersExpression = false;
			};

			TSharedPtr<const FParameterGuidsByName> Find(const FKey& Key, bool& bOutHasLayersExpression)
			{
				if (bInvalidatePending.exchange(false))
				{
					Entries.Reset();
				}
				const FEntry* Found = Entries.Find(Key);
				bOutHasLayersExpression = Found && Found->bHasLayersExpression;
				return Found ? TSharedPtr<const FParameterGuidsByName>(Found->Guids) : TSharedPtr<const FParameterGuidsByName>();
			}

			void Add(const FKey& Key, const TSharedRef<const FParameterGuidsByName>& Guids, bool bHasLayersExpression)
			{
				Entries.Add(Key, FEntry{ Guids, bHasLayersExpression });
			}

		private:
			FCache()
			{
				FCoreUObjectDelegates::GetPostGarbageCollect().AddRaw(this, &FCache::OnPostGarbageCollect);
				FCoreUObjectDelegates::OnObjectPropertyChanged.AddRaw(this, &FCache::OnObjectPropertyChanged);
				FCoreUObjectDelegates::OnObjectsReplaced.AddRaw(this, &FCache::OnObjectsReplaced);
				FCoreUObjectDelegates::OnPackageReloaded.AddRaw(this, &FCache::OnPackageReloaded);
			}

			void Invalidate()
			{
				// Resolvers hold shared references, so dropping entries never invalidates a lookup in progress.
				if (IsInGameThread())
				{
					Entries.Reset();
				}
				else
				{
					bInvalidatePending = true;
				}
			}

			void OnPostGarbageCollect()
			{
				for (TMap<FKey, FEntry>::TIterator It = Entries.CreateIterator(); It; ++It)
				{
					if (!It.Key().Material.ResolveObjectPtr())
					{
						It.RemoveCurrent();
					}
				}
			}

			void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent)
			{
				if (AffectsParameterLookup(Object))
				{
					Invalidate();
				}
			}

			void OnObjectsReplaced(const FCoreUObjectDelegates::FReplacementObjectMap& ReplacementMap)
			{
				for (const TPair<UObject*, UObject*>& Replacement : ReplacementMap)
				{
					if (AffectsParameterLookup(Replacement.Key))
					{
						Invalidate();
						return;
					}
				}
			}

			void OnPackageReloaded(EPackageReloadPhase Phase, FPackageReloadedEvent* Event)
			{
				Invalidate();
			}

			TMap<FKey, FEntry> Entries;
			std::atomic<bool> bInvalidatePending = false;
		};
	}

	bool IsParameterLookupCacheEnabled()
	{
		return GMICParameterLookupCache && IsRunningCookCommandlet() && IsInGameThread();
	}

	bool IsParameterGuidIndexEnabled()
	{
		return GMICParameterLookupCache;
	}

	bool FCachedParameterGuidIndex::IsWorthBuilding(int32 NumParameters, int32 NumCachedParams)
	{
		return int64(NumParameters) * int64(NumCachedParams) >= int64(GMICParameterLookupCacheMinWork);
	}

	TSharedPtr<const FParameterGuidsByName> FindCachedParameterGuidsByName(const UMaterial* Material, const UClass* ExpressionClass, bool& bOutHasLayersExpression)
	{
		check(IsInGameThread());
		return ParameterLookupCache::FCache::Get().Find(ParameterLookupCache::FKey{ FObjectKey(Material), ExpressionClass }, bOutHasLayersExpression);
	}

	void AddCachedParameterGuidsByName(const UMaterial* Material, const UClass* ExpressionClass, const TSharedRef<const FParameterGuidsByName>& Guids, bool bHasLayersExpression)
	{
		check(IsInGameThread());
		ParameterLookupCache::FCache::Get().Add(ParameterLookupCache::FKey{ FObjectKey(Material), ExpressionClass }, Guids, bHasLayersExpression);
	}
}
#endif

namespace UE::MaterialLOD
{
	/** Substitution happens at scene proxy creation, so any of these recreates all render state. */
	static bool GMaterialLODEnabled = false;
	static FAutoConsoleVariableRef CVarMaterialLODEnabled(
		TEXT("r.MaterialLOD.Enabled"),
		GMaterialLODEnabled,
		TEXT("When set, meshes render with their material's UMaterialInstance::LODMaterial once below\n")
		TEXT("r.MaterialLOD.ScreenSize on screen. Off by default and opted into per platform."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
		{
			FGlobalComponentRecreateRenderStateContext RecreateComponentsRenderState;
		}),
		ECVF_RenderThreadSafe);

#if !UE_BUILD_SHIPPING
	static int32 GMaterialLODDebugMode = (int32)EMaterialLODDebugMode::None;
	static FAutoConsoleVariableRef CVarMaterialLODDebugMode(
		TEXT("r.MaterialLOD.DebugMode"),
		GMaterialLODDebugMode,
		TEXT("Replaces the screen size substitution with a debug one. Ignored unless r.MaterialLOD.Enabled is set.\n")
		TEXT("Changing this recreates all render state, but does not recolour stand-ins already realised from the\n")
		TEXT("building table, so mode 3 has to be set before the level loads.\n")
		TEXT("0: off (default)\n")
		TEXT("1: render the LODs r.MaterialLOD.DebugLODIndex selects with the default (grey) material\n")
		TEXT("2: render the LODs r.MaterialLOD.DebugLODIndex selects with the material's UMaterialInstance::LODMaterial\n")
		TEXT("3: as 2, but generated building stand-ins render flat red, to show which surfaces have one"),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
		{
			FGlobalComponentRecreateRenderStateContext RecreateComponentsRenderState;
		}),
		ECVF_RenderThreadSafe);

	static int32 GMaterialLODDebugLODIndex = -1;
	static FAutoConsoleVariableRef CVarMaterialLODDebugLODIndex(
		TEXT("r.MaterialLOD.DebugLODIndex"),
		GMaterialLODDebugLODIndex,
		TEXT("Which LODs r.MaterialLOD.DebugMode applies to.\n")
		TEXT("-1: the last LOD only (default)\n")
		TEXT(">=0: that LOD index and every deeper LOD"),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
		{
			FGlobalComponentRecreateRenderStateContext RecreateComponentsRenderState;
		}),
		ECVF_RenderThreadSafe);
#endif

	static float GMaterialLODScreenSize = 0.023f;
	static FAutoConsoleVariableRef CVarMaterialLODScreenSize(
		TEXT("r.MaterialLOD.ScreenSize"),
		GMaterialLODScreenSize,
		TEXT("Screen size below which meshes render with their material's LODMaterial, in the same units as mesh LOD\n")
		TEXT("screen sizes (projected bounds diameter relative to the screen). 0.023 is roughly 25 pixels at 1080p."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
		{
			FGlobalComponentRecreateRenderStateContext RecreateComponentsRenderState;
		}),
		ECVF_RenderThreadSafe);

	static float GMaterialLODDistance = 0.0f;
	static FAutoConsoleVariableRef CVarMaterialLODDistance(
		TEXT("r.MaterialLOD.Distance"),
		GMaterialLODDistance,
		TEXT("When above 0, replaces r.MaterialLOD.ScreenSize: meshes swap to their LODMaterial once their bounds are this far away."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
		{
			FGlobalComponentRecreateRenderStateContext RecreateComponentsRenderState;
		}),
		ECVF_RenderThreadSafe);

	bool IsEnabled()
	{
		return GMaterialLODEnabled;
	}

#if !UE_BUILD_SHIPPING
	EMaterialLODDebugMode GetDebugMode()
	{
		if (!GMaterialLODEnabled)
		{
			return EMaterialLODDebugMode::None;
		}

		// Clamped rather than cast, so every value names an enumerator.
		return (EMaterialLODDebugMode)FMath::Clamp(GMaterialLODDebugMode,
			(int32)EMaterialLODDebugMode::None, (int32)EMaterialLODDebugMode::ForceLODMaterialDebugColor);
	}

	int32 GetDebugLODIndex()
	{
		return GMaterialLODDebugLODIndex;
	}
#endif

	float GetScreenSize()
	{
		return GMaterialLODScreenSize;
	}

	float GetDistance()
	{
		return FMath::Max(GMaterialLODDistance, 0.0f);
	}

	float GetScreenSizeForRadius(float SphereRadius)
	{
		if (GetDistance() <= 0.0f)
		{
			return GMaterialLODScreenSize;
		}

		// The reference view ALODActor and the HLOD utilities convert between screen size and distance with. Measured to
		// the nearest point of the bounding sphere, so no part of a large mesh swaps closer than the distance.
		static const FMatrix ReferenceProjection = FPerspectiveMatrix(90.0f * UE_PI / 360.0f, 1920.0f, 1080.0f, 0.01f);
		return ComputeBoundsScreenSize(FVector4::Zero(), SphereRadius, FVector4(GMaterialLODDistance + SphereRadius, 0.0f, 0.0f, 0.0f), ReferenceProjection);
	}

	UMaterialInterface* GetLODMaterial(UMaterialInterface* Material)
	{
		if (!GMaterialLODEnabled)
		{
			return nullptr;
		}

		constexpr int32 MaxParentDepth = 8;
		int32 Depth = 0;
		for (UMaterialInstance* Instance = Cast<UMaterialInstance>(Material);
			Instance != nullptr && Depth < MaxParentDepth;
			Instance = Cast<UMaterialInstance>(Instance->Parent), ++Depth)
		{
			// A stand-in never gets a stand-in of its own, at any level of the chain.
			if (Instance->bIsLODMaterial)
			{
				return nullptr;
			}
			if (Instance->LODMaterial)
			{
				return Instance->LODMaterial;
			}
		}
		return nullptr;
	}
}

DECLARE_CYCLE_STAT(TEXT("MaterialInstance CopyMatInstParams"), STAT_MaterialInstance_CopyMatInstParams, STATGROUP_Shaders);
DECLARE_CYCLE_STAT(TEXT("MaterialInstance Serialize"), STAT_MaterialInstance_Serialize, STATGROUP_Shaders);
DECLARE_CYCLE_STAT(TEXT("MaterialInstance CopyUniformParamsInternal"), STAT_MaterialInstance_CopyUniformParamsInternal, STATGROUP_Shaders);
DECLARE_CYCLE_STAT(TEXT("MaterialInstance CleanStaleTextureOverrides"), STAT_MaterialInstance_CleanStaleTextureOverrides, STATGROUP_Shaders);

// MaterialEditor flag that controls whether the material editor is in restrictive mode which entails:
//    - MaterialInstances that generate new shader permutations cannot have a cooked parent that is neither a base-material nor a material in the same module as the instance
//    - Force-disables the new experimental material translator
ENGINE_API bool bEnableRestrictiveMaterialMode = false;

const FMaterialInstanceCachedData FMaterialInstanceCachedData::EmptyData{};

void UMaterialInstance::StartCacheUniformExpressions() const
{
	bCachingUniformExpressions = true;
#if WITH_ODSC
	FODSCManager::RegisterMaterialInstance(this);
#endif
}

void UMaterialInstance::FinishCacheUniformExpressions() const
{
	bCachingUniformExpressions = false;
}

void FMaterialInstanceRenderProxy::StartCacheUniformExpressions() const
{
	Owner->StartCacheUniformExpressions();
}

void FMaterialInstanceRenderProxy::FinishCacheUniformExpressions() const
{
	Owner->FinishCacheUniformExpressions();
}

/**
 * Cache uniform expressions for the given material.
 * @param MaterialInstance - The material instance for which to cache uniform expressions.
 */
void CacheMaterialInstanceUniformExpressions(const UMaterialInstance* MaterialInstance, bool bRecreateUniformBuffer)
{
	if (FMaterialInstanceRenderProxy* InstanceRenderProxy = MaterialInstance->GetInstanceRenderProxy())
	{
		InstanceRenderProxy->CacheUniformExpressions_GameThread(bRecreateUniformBuffer);
	}
}

#if WITH_EDITOR
/**
 * Recaches uniform expressions for all material instances with a given parent.
 * WARNING: This function is a noop outside of the Editor!
 * @param ParentMaterial - The parent material to look for.
 */
void RecacheMaterialInstanceUniformExpressions(const UMaterialInterface* ParentMaterial, bool bRecreateUniformBuffer)
{
	if (GIsEditor && FApp::CanEverRender())
	{
		UE_LOGF(LogMaterial,Verbose,"Recaching MI Uniform Expressions for parent %ls", *ParentMaterial->GetFullName());
		TArray<FMICReentranceGuard> ReentranceGuards;
		for (TObjectIterator<UMaterialInstance> It(/*AdditionalExclusionFlags = */RF_ClassDefaultObject, /*InInternalExclusionFlags = */EInternalObjectFlags::Garbage); It; ++It)
		{
			UMaterialInstance* MaterialInstance = *It;
			do 
			{
				if (MaterialInstance->Parent == ParentMaterial)
				{
					UE_LOGF(LogMaterial,Verbose,"--> %ls", *MaterialInstance->GetFullName());
					CacheMaterialInstanceUniformExpressions(*It, bRecreateUniformBuffer);
					break;
				}
				new (ReentranceGuards) FMICReentranceGuard(MaterialInstance);
				MaterialInstance = Cast<UMaterialInstance>(MaterialInstance->Parent);
			} while (MaterialInstance && !MaterialInstance->GetReentrantFlag());
			ReentranceGuards.Reset();
		}
	}
}
#endif // #if WITH_EDITOR

FFontParameterValue::ValueType FFontParameterValue::GetValue(const FFontParameterValue& Parameter)
{
	ValueType Value = NULL;
	if (Parameter.FontValue && Parameter.FontValue->Textures.IsValidIndex(Parameter.FontPage))
	{
		// get the texture for the font page
		Value = Parameter.FontValue->Textures[Parameter.FontPage];
	}
	return Value;
}

FMaterialInstanceRenderProxy::FMaterialInstanceRenderProxy(UMaterialInstance* InOwner)
	: FMaterialRenderProxy(InOwner->GetName())
	, Parent(NULL)
	, Owner(InOwner)
	, GameThreadParent(NULL)
{
}

void FMaterialInstanceRenderProxy::GameThread_Destroy()
{
	FMaterialInstanceRenderProxy* RenderProxy = this;
	ENQUEUE_RENDER_COMMAND(FDestroyMaterialInstanceResourceCommand)(
		[RenderProxy](FRHICommandList& RHICmdList)
		{
			delete RenderProxy;
		});
}

const FMaterialRenderProxy* FMaterialInstanceRenderProxy::GetParentRenderProxy() const
{
	// Garbage collection runs BeginDestroy incrementally, so a parent can release its proxy before this child's own BeginDestroy command drops our
	// uniform buffer. Resolving past the parent would switch to another static permutation, whose layout no longer matches that buffer.
	if (const UMaterialInstance* ParentInstance = Cast<const UMaterialInstance>(Parent))
	{
		return ParentInstance->ResolveRenderProxy(/*bIncludeReleasedRenderThreadProxies*/ true);
	}
	return Parent->GetRenderProxy();
}

#if 0
const FMaterial& FMaterialInstanceResource::GetMaterialWithFallback(ERHIFeatureLevel::Type InFeatureLevel, const FMaterialRenderProxy*& OutFallbackMaterialRenderProxy) const
{
	checkSlow(IsInParallelRenderingThread());

	if (Parent)
	{
		if (Owner->bHasStaticPermutationResource)
		{
			const EMaterialQualityLevel::Type ActiveQualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;
			FMaterialResource* StaticPermutationResource = FindMaterialResource(Owner->StaticPermutationMaterialResources, GetFeatureLevelShaderPlatform_Checked(InFeatureLevel), ActiveQualityLevel, true);
			if (StaticPermutationResource)
			{
				if (StaticPermutationResource->IsRenderingThreadShaderMapComplete())
				{
					// Verify that compilation has been finalized, the rendering thread shouldn't be touching it otherwise
					checkSlow(StaticPermutationResource->GetRenderingThreadShaderMap()->IsCompilationFinalized());
					// The shader map reference should have been NULL'ed if it did not compile successfully
					checkSlow(StaticPermutationResource->GetRenderingThreadShaderMap()->CompiledSuccessfully());
					return *StaticPermutationResource;
				}
				else
				{
					EMaterialDomain Domain = (EMaterialDomain)StaticPermutationResource->GetMaterialDomain();
					UMaterial* FallbackMaterial = UMaterial::GetDefaultMaterial(Domain);
					//there was an error, use the default material's resource
					OutFallbackMaterialRenderProxy = FallbackMaterial->GetRenderProxy();
					return OutFallbackMaterialRenderProxy->GetMaterialWithFallback(InFeatureLevel, OutFallbackMaterialRenderProxy);
				}
			}
		}
		else
		{
			//use the parent's material resource
			return Parent->GetRenderProxy()->GetMaterialWithFallback(InFeatureLevel, OutFallbackMaterialRenderProxy);
		}
	}

	// No Parent, or no StaticPermutationResource. This seems to happen if the parent is in the process of using the default material since it's being recompiled or failed to do so.
	UMaterial* FallbackMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	OutFallbackMaterialRenderProxy = FallbackMaterial->GetRenderProxy();
	return OutFallbackMaterialRenderProxy->GetMaterialWithFallback(InFeatureLevel, OutFallbackMaterialRenderProxy);
}
#endif // 0

const FMaterialRenderProxy* FMaterialInstanceRenderProxy::GetFallback(ERHIFeatureLevel::Type InFeatureLevel) const
{
	if (Parent)
	{
		if (Owner->bHasStaticPermutationResource)
		{
			EMaterialQualityLevel::Type ActiveQualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;
			FMaterialResource* StaticPermutationResource = FindMaterialResource(Owner->StaticPermutationMaterialResources, GetFeatureLevelShaderPlatform_Checked(InFeatureLevel), ActiveQualityLevel, true);
			if (StaticPermutationResource)
			{
				EMaterialDomain Domain = (EMaterialDomain)StaticPermutationResource->GetMaterialDomain();
				UMaterial* FallbackMaterial = UMaterial::GetDefaultMaterial(Domain);
				//there was an error, use the default material's resource
				return FallbackMaterial->GetRenderProxy();
			}
		}
		else
		{
			//use the parent's material resource
			return GetParentRenderProxy()->GetFallback(InFeatureLevel);
		}
	}

	// No Parent, or no StaticPermutationResource. This seems to happen if the parent is in the process of using the default material since it's being recompiled or failed to do so.
	UMaterial* FallbackMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	return FallbackMaterial->GetRenderProxy();
}

const FMaterial* FMaterialInstanceRenderProxy::GetMaterialNoFallback(ERHIFeatureLevel::Type InFeatureLevel) const
{
	checkSlow(IsInParallelRenderingThread());

	if (Parent)
	{
		if (Owner->bHasStaticPermutationResource)
		{
			EMaterialQualityLevel::Type ActiveQualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;
			const FMaterialResource* StaticPermutationResource = FindMaterialResource(Owner->StaticPermutationMaterialResources, GetFeatureLevelShaderPlatform_Checked(InFeatureLevel), ActiveQualityLevel, true);
			if (StaticPermutationResource && StaticPermutationResource->GetRenderingThreadShaderMap())
			{
				return StaticPermutationResource;
			}
		}
		else
		{
			const FMaterialRenderProxy* ParentProxy = GetParentRenderProxy();
			if (ParentProxy)
			{
				return ParentProxy->GetMaterialNoFallback(InFeatureLevel);
			}
		}
	}
	return nullptr;
}

bool FMaterialInstanceRenderProxy::IsAwaitingRenderingThreadShaderMap(ERHIFeatureLevel::Type InFeatureLevel) const
{
	checkSlow(IsInParallelRenderingThread());

	if (Parent)
	{
		if (Owner->bHasStaticPermutationResource)
		{
			EMaterialQualityLevel::Type ActiveQualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;
			const FMaterialResource* StaticPermutationResource = FindMaterialResource(Owner->StaticPermutationMaterialResources, GetFeatureLevelShaderPlatform_Checked(InFeatureLevel), ActiveQualityLevel, true);
			return StaticPermutationResource && !StaticPermutationResource->IsRenderingThreadShaderMapAssigned();
		}

		const FMaterialRenderProxy* ParentProxy = GetParentRenderProxy();
		return ParentProxy && ParentProxy->IsAwaitingRenderingThreadShaderMap(InFeatureLevel);
	}
	return false;
}

UMaterialInterface* FMaterialInstanceRenderProxy::GetMaterialInterface() const
{
	return Owner;
}

bool FMaterialInstanceRenderProxy::GetParameterValue(EMaterialParameterType Type, const FHashedMaterialParameterInfo& ParameterInfo, FMaterialParameterValue& OutValue, const FMaterialRenderContext& Context) const
{
	checkSlow(IsInParallelRenderingThread());

	bool bResult = false;

	// Check for hard-coded parameters
	if (Type == EMaterialParameterType::Scalar && ParameterInfo.Name == SubsurfaceProfile::GetSubsurfaceProfileParameterName())
	{
		check(ParameterInfo.Association == EMaterialParameterAssociation::GlobalParameter);

		// When using Substrate with hidden conversion, this path can still be used. Since GetSubsurfaceProfileRT() won't be correct 
		// (it will retrieve the SSS profile override instead of the actual SSS Profile), we retrieve the SSS profile through the 
		// array version at index 0
		if (Substrate::IsSubstrateEnabled())
		{
			const USubsurfaceProfile* SSProfileOverrideRT = GetSubsurfaceProfileRT();
			const USubsurfaceProfile* SSProfileRT = NumSubsurfaceProfileRT() > 0 ? GetSubsurfaceProfileRT(0) : nullptr;
			// Set the root material Profile, or the profile overriden by any instances.
			OutValue = SubsurfaceProfile::GetSubsurfaceProfileId(SSProfileOverrideRT ? SSProfileOverrideRT : SSProfileRT);
			bResult = true;
		}
		else
		{
			const USubsurfaceProfile* MySubsurfaceProfileRT = GetSubsurfaceProfileRT();
			OutValue = SubsurfaceProfile::GetSubsurfaceProfileId(MySubsurfaceProfileRT);
			bResult = true;
		}
	}
	else if (Type == EMaterialParameterType::Scalar && NumSubsurfaceProfileRT() > 0)
	{
		const USubsurfaceProfile* SSProfileOverrideRT = GetSubsurfaceProfileRT();
		// Substrate general SubsurfaceProfile
		for (uint32 It = 0, Count = NumSubsurfaceProfileRT(); It < Count; ++It)
		{
			if (ParameterInfo.Name == GetSubsurfaceProfileParameterNameRT(It))
			{
				check(ParameterInfo.Association == EMaterialParameterAssociation::GlobalParameter);

				// Set the root material Profile, or the profile overriden by any instances.
				OutValue = SubsurfaceProfile::GetSubsurfaceProfileId(SSProfileOverrideRT ? SSProfileOverrideRT : GetSubsurfaceProfileRT(It));
				bResult = true;
				break;
			}
		}
	}
	else if (Type == EMaterialParameterType::Scalar && NumSpecularProfileRT() > 0)
	{
		const USpecularProfile* SPOverrideRT = GetSpecularProfileOverrideRT();
		for (uint32 It=0,Count=NumSpecularProfileRT();It<Count;++It)
		{
			if (ParameterInfo.Name == SpecularProfile::GetSpecularProfileParameterName(GetSpecularProfileRT(It)))
			{
				check(ParameterInfo.Association == EMaterialParameterAssociation::GlobalParameter);
				OutValue = SpecularProfile::GetSpecularProfileId(SPOverrideRT ? SPOverrideRT : GetSpecularProfileRT(It));
				bResult = true;
				break;
			}
		}
	}

	if (!bResult)
	{
		// Check for instances overrides
		switch (Type)
		{
			case EMaterialParameterType::StaticSwitch: bResult = RenderThread_GetParameterValue<bool>(ParameterInfo, OutValue); break;
			case EMaterialParameterType::Scalar: bResult = RenderThread_GetParameterValue<float>(ParameterInfo, OutValue); break;
			case EMaterialParameterType::Vector: bResult = RenderThread_GetParameterValue<FLinearColor>(ParameterInfo, OutValue); break;
			case EMaterialParameterType::DoubleVector: bResult = RenderThread_GetParameterValue<FVector4d>(ParameterInfo, OutValue); break;
			case EMaterialParameterType::Texture: bResult = RenderThread_GetParameterValue<const UTexture*>(ParameterInfo, OutValue); break;
			case EMaterialParameterType::TextureCollection: bResult = RenderThread_GetParameterValue<const UTextureCollection*>(ParameterInfo, OutValue); break;
			case EMaterialParameterType::RuntimeVirtualTexture: bResult = RenderThread_GetParameterValue<const URuntimeVirtualTexture*>(ParameterInfo, OutValue); break;
			case EMaterialParameterType::SparseVolumeTexture: bResult = RenderThread_GetParameterValue<const USparseVolumeTexture*>(ParameterInfo, OutValue); break;
			case EMaterialParameterType::ParameterCollection: bResult = RenderThread_GetParameterValue<const UMaterialParameterCollection*>(ParameterInfo, OutValue); break;
			case EMaterialParameterType::MaterialCacheField: bResult = RenderThread_GetParameterValue<const UMaterialCacheField*>(ParameterInfo, OutValue); break;
			case EMaterialParameterType::ToonProfile:
			{
				bResult = RenderThread_GetParameterValue<const UToonProfile*>(ParameterInfo, OutValue);
				if (bResult)
				{
					// We have found an override for this ParameterInfo, so we get the ID from the profile overriding the base one.
					UToonProfile* ToonProfile = OutValue.ToonProfile;
					OutValue = ToonProfile::GetToonProfileId(ToonProfile); 
				}
				// If bResult is false, we will recurse/check the parent material, or material instance, for an override using the GetParameterValue below.
				break;
			}
			default: ensure(false); break; // other parameter types are not expected on the render thread
		}
	}

	if (!bResult && Parent)
	{
		// Check parent
		FHashedMaterialParameterInfo ParentParameterInfo;
		if (ParameterInfo.RemapLayerIndex(ParentLayerIndexRemap, ParentParameterInfo))
		{
			bResult = GetParentRenderProxy()->GetParameterValue(Type, ParentParameterInfo, OutValue, Context);
		}
	}

	return bResult;
}

bool FMaterialInstanceRenderProxy::GetUserSceneTextureOverride(FName& InOutName) const
{
	checkSlow(IsInParallelRenderingThread());

	// Number of overrides possible is small (maximum 6, in most practical cases 1 or 2), and FName comparison cheap,
	// so the assumption is that an array search will be cheaper than the overhead of going through a hash lookup.
	// Plus an array takes half the space of THashedMaterialParameterMap, saving memory.
	for (const FUserSceneTextureOverride& Override : UserSceneTextureOverrides)
	{
		if (Override.Key == InOutName && Override.Value != NAME_None)
		{
			InOutName = Override.Value;
			return true;
		}
	}

	if (Parent)
	{
		return GetParentRenderProxy()->GetUserSceneTextureOverride(InOutName);
	}
	else
	{
		return false;
	}
}

EBlendableLocation FMaterialInstanceRenderProxy::GetBlendableLocation(const FMaterial* Base) const
{
	check(Base);
	checkSlow(IsInParallelRenderingThread());

	// Can't be overridden to BL_ReplacingTonemapper
	if (PostProcessBlendableOverrides.bOverrideBlendableLocation && PostProcessBlendableOverrides.BlendableLocationOverride != BL_ReplacingTonemapper)
	{
		// Can't be overridden from BL_ReplacingTonemapper 
		if ((EBlendableLocation)Base->GetBlendableLocation() == BL_ReplacingTonemapper)
		{
			return BL_ReplacingTonemapper;
		}

		return PostProcessBlendableOverrides.BlendableLocationOverride;
	}
	else if (Parent)
	{
		return GetParentRenderProxy()->GetBlendableLocation(Base);
	}
	else
	{
		return (EBlendableLocation)Base->GetBlendableLocation();
	}
}

int32 FMaterialInstanceRenderProxy::GetBlendablePriority(const FMaterial* Base) const
{
	check(Base);
	checkSlow(IsInParallelRenderingThread());

	if (PostProcessBlendableOverrides.bOverrideBlendablePriority)
	{
		return PostProcessBlendableOverrides.BlendablePriorityOverride;
	}
	else if (Parent)
	{
		return GetParentRenderProxy()->GetBlendablePriority(Base);
	}
	else
	{
		return Base->GetBlendablePriority();
	}
}

void UMaterialInstance::PropagateDataToMaterialProxy()
{
	if (FMaterialInstanceRenderProxy* LocalRenderProxy = GetInstanceRenderProxy())
	{
		MaterialInstanceToonProfiles.Empty();
		if (Parent)
		{
			// For toon profiles, we need to cache the overridden profiles on the instance proxy, or the parent profiles if not overriden.
			const uint32 NumProfileParameters = Parent->NumToonProfile_Internal();
			MaterialInstanceToonProfiles.Reserve(NumProfileParameters);
			for (uint32 Index = 0; Index < NumProfileParameters; ++Index)
			{
				const FDefaultToonProfileEntry* ParentEntry = Parent->GetToonProfileEntry_Internal(Index);
				if (ParentEntry)
				{
					FDefaultToonProfileEntry& NewEntry = MaterialInstanceToonProfiles.AddDefaulted_GetRef();

					UToonProfile* OverrideProfile = nullptr;
					if (GetToonProfileParameterValue(FHashedMaterialParameterInfo(ParentEntry->ParameterName), OverrideProfile)
						&& OverrideProfile != nullptr)
					{
						NewEntry.ToonProfile = OverrideProfile;
						NewEntry.ParameterName = ParentEntry->ParameterName;
					}
					else
					{
						NewEntry = *ParentEntry;
					}
				}
			}
		}

		UpdateMaterialRenderProxy(*LocalRenderProxy);
	}
}

void FMaterialInstanceRenderProxy::GameThread_SetParent(UMaterialInterface* ParentMaterialInterface)
{
	// @todo loadtimes: this is no longer valid because of the ParallelFor calling AddPrimitive in UnrealEngine.cpp
	// check(IsInGameThread() || IsAsyncLoading());

	if (GameThreadParent != ParentMaterialInterface)
	{
		// Set the game thread accessible parent.
		UMaterialInterface* OldParent = GameThreadParent;
		GameThreadParent = ParentMaterialInterface;

		// Set the rendering thread's parent and instance pointers.
		check(ParentMaterialInterface != NULL);
		FMaterialInstanceRenderProxy* RenderProxy = this;
		ENQUEUE_RENDER_COMMAND(InitMaterialInstanceResource)(
			[RenderProxy, ParentMaterialInterface](FRHICommandListImmediate& RHICmdList)
			{
				RenderProxy->Parent = ParentMaterialInterface;
				RenderProxy->InvalidateUniformExpressionCache(true);
			});

		if (OldParent)
		{
			// make sure that the old parent sticks around until we've set the new parent on FMaterialInstanceResource
			OldParent->ParentRefFence.BeginFence();
		}
	}
}

void FMaterialInstanceRenderProxy::GameThread_UpdateCachedData(const FMaterialInstanceCachedData& CachedData)
{
	ENQUEUE_RENDER_COMMAND(MaterialInstanceResource_UpdateCachedData)(
		[RenderProxy = this, ParentLayerIndexRemap = CachedData.ParentLayerIndexRemap](FRHICommandListImmediate& RHICmdList) mutable
		{
			RenderProxy->ParentLayerIndexRemap = MoveTemp(ParentLayerIndexRemap);
		});
}

// Matches GetTypeHash for FMemoryImageMaterialParameterInfo
static uint32 GetTypeHashLegacy(const FHashedMaterialParameterInfoPacked& Value)
{
	return HashCombine(HashCombine(GetTypeHash(Value.Name), (int32)Value.Index), (uint32)Value.Association);
}

template <typename TInstanceType>
static bool SortMaterialInstanceParametersPredicate(
	const typename THashedMaterialParameterMap<TInstanceType>::TNamedParameter& Left,
	const typename THashedMaterialParameterMap<TInstanceType>::TNamedParameter& Right)
{
	// To keep the array sort the same as it has been historically, sort by the legacy type hash, not THashedMaterialParameterMap::TypeHash.
	// This only matters for duplicate items, where earlier duplicates take precedence over later ones.  Duplicates are exceedingly rare, and
	// possibly due to bugs, but we want to err on the side of preserving existing behavior.
	return GetTypeHashLegacy(Left.Info) < GetTypeHashLegacy(Right.Info);
}

void FMaterialInstanceRenderProxy::InitMIParameters(FMaterialInstanceParameterSet& ParameterSet)
{
	InvalidateUniformExpressionCache(false);

	// Sort the parameters.  Originally this was done so a binary lookup could be used.  We now have a hash table, but we're trying to preserve
	// the sort order logic to maintain consistent behavior where duplicate items occur.
	ParameterSet.ScalarParameters.Sort(SortMaterialInstanceParametersPredicate<float>);
	ParameterSet.VectorParameters.Sort(SortMaterialInstanceParametersPredicate<FLinearColor>);
	ParameterSet.DoubleVectorParameters.Sort(SortMaterialInstanceParametersPredicate<FVector4d>);
	ParameterSet.TextureParameters.Sort(SortMaterialInstanceParametersPredicate<const UTexture*>);
	ParameterSet.TextureCollectionParameters.Sort(SortMaterialInstanceParametersPredicate<const UTextureCollection*>);
	ParameterSet.RuntimeVirtualTextureParameters.Sort(SortMaterialInstanceParametersPredicate<const URuntimeVirtualTexture*>);
	ParameterSet.SparseVolumeTextureParameters.Sort(SortMaterialInstanceParametersPredicate<const USparseVolumeTexture*>);
	ParameterSet.ParameterCollectionParameters.Sort(SortMaterialInstanceParametersPredicate<const UMaterialParameterCollection*>);
	ParameterSet.ToonProfileParameters.Sort(SortMaterialInstanceParametersPredicate<const UToonProfile*>);
	ParameterSet.MaterialCacheFieldParameters.Sort(SortMaterialInstanceParametersPredicate<const UMaterialCacheField*>);

	StaticSwitchParameterArray.Array = MoveTemp(ParameterSet.StaticSwitchParameters);
	ScalarParameterArray.Array = MoveTemp(ParameterSet.ScalarParameters);
	VectorParameterArray.Array = MoveTemp(ParameterSet.VectorParameters);
	DoubleVectorParameterArray.Array = MoveTemp(ParameterSet.DoubleVectorParameters);
	TextureParameterArray.Array = MoveTemp(ParameterSet.TextureParameters);
	TextureCollectionParameterArray.Array = MoveTemp(ParameterSet.TextureCollectionParameters);
	RuntimeVirtualTextureParameterArray.Array = MoveTemp(ParameterSet.RuntimeVirtualTextureParameters);
	SparseVolumeTextureParameterArray.Array = MoveTemp(ParameterSet.SparseVolumeTextureParameters);
	ParameterCollectionParameterArray.Array = MoveTemp(ParameterSet.ParameterCollectionParameters);
	ToonProfileParameterArray.Array = MoveTemp(ParameterSet.ToonProfileParameters);
	MaterialCacheFieldParameterArray.Array = MoveTemp(ParameterSet.MaterialCacheFieldParameters);
	UserSceneTextureOverrides = MoveTemp(ParameterSet.UserSceneTextureOverrides);
	PostProcessBlendableOverrides = ParameterSet.PostProcessBlendableOverrides;

	// Build hash tables.
	StaticSwitchParameterArray.HashAddAllItems();
	ScalarParameterArray.HashAddAllItems();
	VectorParameterArray.HashAddAllItems();
	DoubleVectorParameterArray.HashAddAllItems();
	TextureParameterArray.HashAddAllItems();
	TextureCollectionParameterArray.HashAddAllItems();
	RuntimeVirtualTextureParameterArray.HashAddAllItems();
	SparseVolumeTextureParameterArray.HashAddAllItems();
	ParameterCollectionParameterArray.HashAddAllItems();
	ToonProfileParameterArray.HashAddAllItems();
	MaterialCacheFieldParameterArray.HashAddAllItems();
}

void FMaterialInstanceRenderProxy::EvaluateParameterCollections(FRHICommandListBase& RHICmdList, FUniformExpressionCache& OutUniformExpressionCache, const FMaterialRenderContext& Context, FUniformExpressionCacheAsyncUpdater* Updater) const
{
	FMaterialRenderProxy::EvaluateParameterCollections(RHICmdList, OutUniformExpressionCache, Context, Updater);

	for (FGuid& CollectionStateId : OutUniformExpressionCache.ParameterCollections)
	{
		for (auto&& Entry : ParameterCollectionParameterArray.Array)
		{
			if (Entry.Value && Entry.Value->IsInstanceOf(CollectionStateId))
			{
				CollectionStateId = Entry.Value->StateId;
				break;
			}
		}
	}
}

bool UMaterialParameterCollection::IsInstanceOf(const FGuid& CollectionStateId) const
{
	for (const UMaterialParameterCollection* BaseCollection = this; BaseCollection; BaseCollection = BaseCollection->Base)
	{
		if (BaseCollection->StateId == CollectionStateId)
		{
			return true;
		}
	}

	return false;
}

// Cheap pre-check before the full AreParameterOverridesValueRedundant() scan: the parameter just set is the one most likely to differ.
static bool IsSingleOverrideRedundant(const UMaterialInterface* Parent, const FScalarParameterValue& Param)
{
	if (!Parent || Param.ParameterInfo.Association != EMaterialParameterAssociation::GlobalParameter)
	{
		return false;
	}
	float ParentValue = 0.0f;
	return Parent->GetScalarParameterValue(Param.ParameterInfo, ParentValue) && ParentValue == Param.ParameterValue;
}

static bool IsSingleOverrideRedundant(const UMaterialInterface* Parent, const FVectorParameterValue& Param)
{
	if (!Parent || Param.ParameterInfo.Association != EMaterialParameterAssociation::GlobalParameter)
	{
		return false;
	}
	FLinearColor ParentValue(ForceInit);
	return Parent->GetVectorParameterValue(Param.ParameterInfo, ParentValue) && ParentValue == Param.ParameterValue;
}

static bool IsSingleOverrideRedundant(const UMaterialInterface* Parent, const FTextureParameterValue& Param)
{
	if (!Parent || Param.ParameterInfo.Association != EMaterialParameterAssociation::GlobalParameter)
	{
		return false;
	}
	UTexture* ParentValue = nullptr;
	return Parent->GetTextureParameterValue(Param.ParameterInfo, ParentValue) && ParentValue == Param.ParameterValue;
}

static bool IsSingleOverrideRedundant(const UMaterialInterface* Parent, const FFontParameterValue& Param)
{
	if (!Parent || Param.ParameterInfo.Association != EMaterialParameterAssociation::GlobalParameter)
	{
		return false;
	}
	UFont* ParentFont = nullptr;
	int32 ParentPage = 0;
	return Parent->GetFontParameterValue(Param.ParameterInfo, ParentFont, ParentPage)
		&& ParentFont == Param.FontValue
		&& ParentPage == Param.FontPage;
}

template <typename ParameterType>
static bool IsSingleOverrideRedundant(const UMaterialInterface* /*Parent*/, const ParameterType& /*Param*/)
{
	// Types the redundancy scan doesn't compare are treated as non-redundant, so setting one creates the proxy.
	return false;
}

/**
* Updates a parameter on the material instance from the game thread.
*/
template <typename ParameterType>
void GameThread_UpdateMIParameter(UMaterialInstance* Instance, const ParameterType& Parameter)
{
	if (!FApp::CanEverRender())
	{
		return;
	}

	const UMaterial* Material = Instance->GetMaterial_Concurrent();
	if (Material != nullptr)
	{
		EMaterialDomain Domain = Material->MaterialDomain;
		// check if this material has any relevance to path tracing
		if (Domain != MD_PostProcess && Domain != MD_UI && !Instance->GetUsageByFlag(MATUSAGE_EditorCompositing))
		{
			GetRendererModule().InvalidatePathTracedOutput(PathTracing::EInvalidateReason::UpdateMaterialParameter);
		}
	}

	FMaterialInstanceRenderProxy* RenderProxy = Instance->GetInstanceRenderProxy();
	if (!RenderProxy)
	{
		if (!Instance->Parent)
		{
			// No parent: keep using the default material proxy.
			return;
		}

		// Elide only with an immutable parent (!GIsEditor, never a MID) and on the game thread (parent expression data lookup).
		const bool bEligibleForElision =
			UE::MaterialInstance::GetMIDRenderProxyCreationMode() == UE::MaterialInstance::EMIDRenderProxyCreationMode::ElideWhileRedundant
			&& !GIsEditor && IsInGameThread() && !Instance->Parent->IsA<UMaterialInstanceDynamic>();
		if (bEligibleForElision)
		{
			// Check the just-set parameter first; the remaining overrides are re-verified by AreRemainingOverridesValueRedundant.
			const bool bRedundant = IsSingleOverrideRedundant(Instance->Parent, Parameter) && Instance->AreRemainingOverridesValueRedundant();
			if (bRedundant)
			{
				CSV_CUSTOM_STAT(MaterialInstance, ElidedParameterSets, 1, ECsvCustomStatOp::Accumulate);
				// No proxy created: callers must not assume GetInstanceRenderProxy() is valid after a parameter set.
				return;
			}
		}

		const bool bPublished = Instance->InitializeRenderProxy(UMaterialInstance::ERenderProxyInitMode::Immediate);
		if (Instance->HasAnyFlags(RF_BeginDestroyed))
		{
			// A push landing after the BeginDestroy release command would recache uniform expressions on a proxy already marked for collection, which FMaterialRenderProxy::CacheUniformExpressions treats as fatal.
			return;
		}
		if (bPublished && IsInGameThread())
		{
			// Immediate mode ran InitResources here, which pushed the full parameter set including this one.
			return;
		}
		// Off the game thread the frame-start drain pushes the full set, and a lost publication race means another creator is wiring the proxy; push this value now either way so it is not a frame late.
		RenderProxy = Instance->GetInstanceRenderProxy();
	}

	//Only refresh/update material render data if we have the resources that require it.
	if (RenderProxy)
	{
		const FMaterialParameterInfo& ParameterInfo = Parameter.ParameterInfo;
		typename ParameterType::ValueType Value = ParameterType::GetValue(Parameter);
		ENQUEUE_RENDER_COMMAND(SetMIParameterValue)(
			[RenderProxy, ParameterInfo, Value](FRHICommandListImmediate& RHICmdList)
			{
				RenderProxy->RenderThread_UpdateParameter(ParameterInfo, Value);
				RenderProxy->CacheUniformExpressions(RHICmdList, false);
			});
	}
}

bool UMaterialInstance::AreParameterOverridesValueRedundant() const
{
	// Conservative by design: uncompared parameter types and non-global (layer/blend) associations return false, and comparisons use exact equality on purpose.
	if (!Parent)
	{
		return false;
	}

	// Uncompared parameter types always veto; keep this list in sync with the array checks in HasAnyParameterOverride().
	if (DoubleVectorParameterValues.Num() > 0
		|| TextureCollectionParameterValues.Num() > 0
		|| ParameterCollectionParameterValues.Num() > 0
		|| RuntimeVirtualTextureParameterValues.Num() > 0
		|| SparseVolumeTextureParameterValues.Num() > 0
		|| ToonProfileParameterValues.Num() > 0
		|| UserSceneTextureOverrides.Num() > 0)
	{
		return false;
	}

	bool bHasAnyOverride = false;

	for (const FScalarParameterValue& Param : ScalarParameterValues)
	{
		if (Param.ParameterInfo.Association != EMaterialParameterAssociation::GlobalParameter)
		{
			return false;
		}
		bHasAnyOverride = true;
		float ParentValue = 0.0f;
		if (!Parent->GetScalarParameterValue(Param.ParameterInfo, ParentValue) || ParentValue != Param.ParameterValue)
		{
			return false;
		}
	}

	for (const FVectorParameterValue& Param : VectorParameterValues)
	{
		if (Param.ParameterInfo.Association != EMaterialParameterAssociation::GlobalParameter)
		{
			return false;
		}
		bHasAnyOverride = true;
		FLinearColor ParentValue(ForceInit);
		if (!Parent->GetVectorParameterValue(Param.ParameterInfo, ParentValue) || ParentValue != Param.ParameterValue)
		{
			return false;
		}
	}

	for (const FTextureParameterValue& Param : TextureParameterValues)
	{
		if (Param.ParameterInfo.Association != EMaterialParameterAssociation::GlobalParameter)
		{
			return false;
		}
		bHasAnyOverride = true;
		UTexture* ParentValue = nullptr;
		if (!Parent->GetTextureParameterValue(Param.ParameterInfo, ParentValue) || ParentValue != Param.ParameterValue)
		{
			return false;
		}
	}

	for (const FFontParameterValue& Param : FontParameterValues)
	{
		if (Param.ParameterInfo.Association != EMaterialParameterAssociation::GlobalParameter)
		{
			return false;
		}
		bHasAnyOverride = true;
		UFont* ParentFont = nullptr;
		int32 ParentPage = 0;
		if (!Parent->GetFontParameterValue(Param.ParameterInfo, ParentFont, ParentPage)
			|| ParentFont != Param.FontValue
			|| ParentPage != Param.FontPage)
		{
			return false;
		}
	}

	// An instance with no comparable overrides at all is not "redundant" here.
	return bHasAnyOverride;
}

bool UMaterialInstance::AreRemainingOverridesValueRedundant()
{
	// Render-relevant non-parameter overrides (blendable location/priority, profiles, base properties, Nanite) are publicly mutable without a setter, so they are re-verified on every set.
	if (!AreRenderRelevantNonParameterOverridesRedundant())
	{
		return false;
	}

	// The parameter arrays only change through setters (each verified on its own set) or through materializing bulk copies, so their scan runs once per arming.
	if (!bPendingFullRedundancyCheck)
	{
		return true;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(MaterialInstance_ElideRedundantProxyCheck);
	const bool bRedundant = AreParameterOverridesValueRedundant();
	if (bRedundant)
	{
		// Nothing re-arms the flag on failure, so a failed scan stays pending: materialization is expected to follow but is not guaranteed by this call.
		bPendingFullRedundancyCheck = false;
	}
	return bRedundant;
}

#if WITH_EDITOR
template<typename ParameterType>
static void RemapLayerParameterIndicesArray(TArray<ParameterType>& Parameters, const TArray<int32>& RemapLayerIndices)
{
	int32 ParameterIndex = 0;
	while (ParameterIndex < Parameters.Num())
	{
		ParameterType& Parameter = Parameters[ParameterIndex];
		bool bRemovedParameter = false;
		if (Parameter.ParameterInfo.Association == LayerParameter)
		{
			const int32 NewIndex = RemapLayerIndices.IsValidIndex(Parameter.ParameterInfo.Index) ? RemapLayerIndices[Parameter.ParameterInfo.Index] : INDEX_NONE;
			if (NewIndex != INDEX_NONE)
			{
				Parameter.ParameterInfo.Index = NewIndex;
			}
			else
			{
				bRemovedParameter = true;
			}
		}
		else if (Parameter.ParameterInfo.Association == BlendParameter)
		{
			const int32 NewIndex = RemapLayerIndices.IsValidIndex(Parameter.ParameterInfo.Index + 1) ? RemapLayerIndices[Parameter.ParameterInfo.Index + 1] : INDEX_NONE;
			if (NewIndex != INDEX_NONE)
			{
				Parameter.ParameterInfo.Index = NewIndex - 1;
			}
			else
			{
				bRemovedParameter = true;
			}
		}
		if (bRemovedParameter)
		{
			Parameters.RemoveAt(ParameterIndex);
		}
		else
		{
			++ParameterIndex;
		}
	}
}

template<typename ParameterType>
static void SwapLayerParameterIndicesArray(TArray<ParameterType>& Parameters, int32 OriginalIndex, int32 NewIndex)
{
	check(OriginalIndex > 0);
	check(NewIndex > 0);

	for (ParameterType& Parameter : Parameters)
	{
		if (Parameter.ParameterInfo.Association == LayerParameter)
		{
			if(Parameter.ParameterInfo.Index == OriginalIndex) Parameter.ParameterInfo.Index = NewIndex;
			else if (Parameter.ParameterInfo.Index == NewIndex) Parameter.ParameterInfo.Index = OriginalIndex;
		}
		else if (Parameter.ParameterInfo.Association == BlendParameter)
		{
			if (Parameter.ParameterInfo.Index == OriginalIndex - 1) Parameter.ParameterInfo.Index = NewIndex - 1;
			else if (Parameter.ParameterInfo.Index == NewIndex - 1) Parameter.ParameterInfo.Index = OriginalIndex - 1;
		}
	}
}

template<typename ParameterType>
static void RemoveLayerParameterIndicesArray(TArray<ParameterType>& Parameters, int32 RemoveIndex)
{
	int32 ParameterIndex = 0;
	while (ParameterIndex < Parameters.Num())
	{
		ParameterType& Parameter = Parameters[ParameterIndex];
		bool bRemovedParameter = false;
		if (Parameter.ParameterInfo.Association == LayerParameter)
		{
			const int32 Index = Parameter.ParameterInfo.Index;
			if (Index == RemoveIndex)
			{
				bRemovedParameter = true;
			}
			else if (Index > RemoveIndex)
			{
				Parameter.ParameterInfo.Index--;
			}
		}
		else if (Parameter.ParameterInfo.Association == BlendParameter)
		{
			const int32 Index = Parameter.ParameterInfo.Index + 1;
			if (Index == RemoveIndex)
			{
				bRemovedParameter = true;
			}
			else if (Index > RemoveIndex)
			{
				Parameter.ParameterInfo.Index--;
			}
		}
		if (bRemovedParameter)
		{
			Parameters.RemoveAt(ParameterIndex);
		}
		else
		{
			++ParameterIndex;
		}
	}
}

void UMaterialInstance::SwapLayerParameterIndices(int32 OriginalIndex, int32 NewIndex)
{
	if (OriginalIndex != NewIndex)
	{
		UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData();
		SwapLayerParameterIndicesArray(ScalarParameterValues, OriginalIndex, NewIndex);
		SwapLayerParameterIndicesArray(VectorParameterValues, OriginalIndex, NewIndex);
		SwapLayerParameterIndicesArray(DoubleVectorParameterValues, OriginalIndex, NewIndex);
		SwapLayerParameterIndicesArray(TextureParameterValues, OriginalIndex, NewIndex);
		SwapLayerParameterIndicesArray(TextureCollectionParameterValues, OriginalIndex, NewIndex);
		SwapLayerParameterIndicesArray(ParameterCollectionParameterValues, OriginalIndex, NewIndex);
		SwapLayerParameterIndicesArray(RuntimeVirtualTextureParameterValues, OriginalIndex, NewIndex);
		SwapLayerParameterIndicesArray(SparseVolumeTextureParameterValues, OriginalIndex, NewIndex);
		SwapLayerParameterIndicesArray(ToonProfileParameterValues, OriginalIndex, NewIndex);
		SwapLayerParameterIndicesArray(MaterialCacheFieldParameterValues, OriginalIndex, NewIndex);
		SwapLayerParameterIndicesArray(FontParameterValues, OriginalIndex, NewIndex);
		SwapLayerParameterIndicesArray(StaticParametersRuntime.StaticSwitchParameters, OriginalIndex, NewIndex);
		if (EditorOnly)
		{
			SwapLayerParameterIndicesArray(EditorOnly->StaticParameters.StaticComponentMaskParameters, OriginalIndex, NewIndex);
		}
	}
}

void UMaterialInstance::RemoveLayerParameterIndex(int32 Index)
{
	UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData();
	RemoveLayerParameterIndicesArray(ScalarParameterValues, Index);
	RemoveLayerParameterIndicesArray(VectorParameterValues, Index);
	RemoveLayerParameterIndicesArray(DoubleVectorParameterValues, Index);
	RemoveLayerParameterIndicesArray(TextureParameterValues, Index);
	RemoveLayerParameterIndicesArray(TextureCollectionParameterValues, Index);
	RemoveLayerParameterIndicesArray(ParameterCollectionParameterValues, Index);
	RemoveLayerParameterIndicesArray(RuntimeVirtualTextureParameterValues, Index);
	RemoveLayerParameterIndicesArray(SparseVolumeTextureParameterValues, Index);
	RemoveLayerParameterIndicesArray(ToonProfileParameterValues, Index);
	RemoveLayerParameterIndicesArray(MaterialCacheFieldParameterValues, Index);
	RemoveLayerParameterIndicesArray(FontParameterValues, Index);
	RemoveLayerParameterIndicesArray(StaticParametersRuntime.StaticSwitchParameters, Index);
	if (EditorOnly)
	{
		RemoveLayerParameterIndicesArray(EditorOnly->StaticParameters.StaticComponentMaskParameters, Index);
	}
}

void UMaterialInstance::RemapLayerParameterIndices(TArray<int32> const& InRemapLayerIndices)
{
	UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData();
	RemapLayerParameterIndicesArray(ScalarParameterValues, InRemapLayerIndices);
	RemapLayerParameterIndicesArray(VectorParameterValues, InRemapLayerIndices);
	RemapLayerParameterIndicesArray(DoubleVectorParameterValues, InRemapLayerIndices);
	RemapLayerParameterIndicesArray(TextureParameterValues, InRemapLayerIndices);
	RemapLayerParameterIndicesArray(TextureCollectionParameterValues, InRemapLayerIndices);
	RemapLayerParameterIndicesArray(ParameterCollectionParameterValues, InRemapLayerIndices);
	RemapLayerParameterIndicesArray(RuntimeVirtualTextureParameterValues, InRemapLayerIndices);
	RemapLayerParameterIndicesArray(SparseVolumeTextureParameterValues, InRemapLayerIndices);
	RemapLayerParameterIndicesArray(ToonProfileParameterValues, InRemapLayerIndices);
	RemapLayerParameterIndicesArray(MaterialCacheFieldParameterValues, InRemapLayerIndices);
	RemapLayerParameterIndicesArray(FontParameterValues, InRemapLayerIndices);
	RemapLayerParameterIndicesArray(StaticParametersRuntime.StaticSwitchParameters, InRemapLayerIndices);
	if (EditorOnly)
	{
		RemapLayerParameterIndicesArray(EditorOnly->StaticParameters.StaticComponentMaskParameters, InRemapLayerIndices);
	}
}
#endif // WITH_EDITOR

bool UMaterialInstance::UpdateParameters()
{
	bool bDirty = false;

#if WITH_EDITOR
	UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData();
	if(IsTemplate(RF_ClassDefaultObject)==false && EditorOnly)
	{
		// Get a pointer to the parent material.
		UMaterial* ParentMaterial = NULL;
		UMaterialInstance* ParentInst = this;
		while(ParentInst && ParentInst->Parent)
		{
			if(ParentInst->Parent->IsA(UMaterial::StaticClass()))
			{
				ParentMaterial = Cast<UMaterial>(ParentInst->Parent);
				break;
			}
			else
			{
				ParentInst = Cast<UMaterialInstance>(ParentInst->Parent);
			}
		}

		if(ParentMaterial)
		{
			// Scalar parameters
			bDirty = UpdateParameterSet<FScalarParameterValue, UMaterialExpressionScalarParameter>(ScalarParameterValues, ParentMaterial) || bDirty;

			// Vector parameters	
			bDirty = UpdateParameterSet<FVectorParameterValue, UMaterialExpressionVectorParameter>(VectorParameterValues, ParentMaterial) || bDirty;

			// Vector parameters	
			bDirty = UpdateParameterSet<FDoubleVectorParameterValue, UMaterialExpressionDoubleVectorParameter>(DoubleVectorParameterValues, ParentMaterial) || bDirty;

			// Texture parameters
			bDirty = UpdateParameterSet<FTextureParameterValue, UMaterialExpressionTextureSampleParameter>(TextureParameterValues, ParentMaterial) || bDirty;

			// Texture Collection parameters
			bDirty = UpdateParameterSet<FTextureCollectionParameterValue, UMaterialExpressionTextureCollectionParameter>(TextureCollectionParameterValues, ParentMaterial) || bDirty;

			// Parameter Collection parameters
			bDirty = UpdateParameterSet<FParameterCollectionParameterValue, UMaterialExpressionCollectionParameter>(ParameterCollectionParameterValues, ParentMaterial) || bDirty;

			// Runtime Virtual Texture parameters
			bDirty = UpdateParameterSet<FRuntimeVirtualTextureParameterValue, UMaterialExpressionRuntimeVirtualTextureSampleParameter>(RuntimeVirtualTextureParameterValues, ParentMaterial) || bDirty;

			// Sparse Volume Texture parameters
			bDirty = UpdateParameterSet<FSparseVolumeTextureParameterValue, UMaterialExpressionSparseVolumeTextureSampleParameter>(SparseVolumeTextureParameterValues, ParentMaterial) || bDirty;

			// Toon Profile parameters
			bDirty = UpdateParameterSet<FToonProfileParameterValue, UMaterialExpressionSubstrateToonProfileParameter>(ToonProfileParameterValues, ParentMaterial) || bDirty;

			// Material cache field parameters
			bDirty = UpdateParameterSet<FMaterialCacheFieldParameterValue, UMaterialExpressionMaterialCacheFieldParameter>(MaterialCacheFieldParameterValues, ParentMaterial) || bDirty;

			// Font parameters
			bDirty = UpdateParameterSet<FFontParameterValue, UMaterialExpressionFontSampleParameter>(FontParameterValues, ParentMaterial) || bDirty;

			// Static switch parameters
			bDirty = UpdateParameterSet<FStaticSwitchParameter, UMaterialExpressionStaticBoolParameter>(StaticParametersRuntime.StaticSwitchParameters, ParentMaterial) || bDirty;

			// Static component mask parameters
			bDirty = UpdateParameterSet<FStaticComponentMaskParameter, UMaterialExpressionStaticComponentMaskParameter>(EditorOnly->StaticParameters.StaticComponentMaskParameters, ParentMaterial) || bDirty;
		}

		if (StaticParametersRuntime.bHasMaterialLayers && Parent)
		{
			FMaterialLayersFunctions ParentLayers;
			if (Parent->GetMaterialLayers(ParentLayers))
			{
				TArray<int32> RemapLayerIndices;
				if (FMaterialLayersFunctions::ResolveParent(ParentLayers,
					ParentLayers.EditorOnly,
					StaticParametersRuntime.MaterialLayers,
					EditorOnly->StaticParameters.MaterialLayers,
					RemapLayerIndices))
				{
					RemapLayerParameterIndices(RemapLayerIndices);
					bDirty = true;
				}
			}
		}

		if (bDirty)
		{
			FObjectCacheEventSink::NotifyMaterialChanged_Concurrent(this);
		}
	}
#endif // WITH_EDITOR

	return bDirty;
}

#if WITH_EDITOR
namespace MaterialInstanceReentrance
{
	/**
	 * Material instances whose reentrant flag is set on the current thread. Detects cycles in the material instance graph,
	 * which can only be created at content creation time where the hierarchy can be changed.
	 */
	thread_local TArray<const UMaterialInstance*, TInlineAllocator<8>> ReentrantInstancesOnThread;
}

bool UMaterialInstance::GetReentrantFlagForCurrentThread() const
{
	return MaterialInstanceReentrance::ReentrantInstancesOnThread.Contains(this);
}

void UMaterialInstance::SetReentrantFlagForCurrentThread(bool bValue)
{
	if (bValue)
	{
		MaterialInstanceReentrance::ReentrantInstancesOnThread.Add(this);
	}
	else
	{
		MaterialInstanceReentrance::ReentrantInstancesOnThread.RemoveSingleSwap(this);
	}
}
#endif // WITH_EDITOR

UMaterialInstance::UMaterialInstance(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bHasStaticPermutationResource = false;
	bLoadedCachedData = false;
	ShadingModels = MSM_Unlit;
	PhysMaterial = nullptr;
	for (TObjectPtr<UPhysicalMaterial>& PhysMat : PhysicalMaterialMap)
	{
		PhysMat = nullptr;
	}
}

void UMaterialInstance::PostInitProperties()	
{
	LLM_SCOPE(ELLMTag::MaterialInstance);
	Super::PostInitProperties();
}

// The render proxy must never be wired to a circularly-dependent or MID parent, substitute the default material.
static UMaterialInterface* GetSafeRenderProxyParent(UMaterialInstance* Instance)
{
	UMaterialInterface* SafeParent = Instance->Parent;
	if (SafeParent && (SafeParent->IsDependent_Concurrent(Instance) || SafeParent->IsA<UMaterialInstanceDynamic>()))
	{
		SafeParent = nullptr;
	}
	return SafeParent ? SafeParent : UMaterial::GetDefaultMaterial(MD_Surface);
}

// Tracks the two places a fallback proxy pointer outlives the fetch: scene-proxy construction (per component) and the static-mesh
// DrawStaticElements bake (per FPrimitiveSceneInfo, component-agnostic, so FastGeo/Mass/StateStream are covered). Untrackable bakes
// (non-UPrimitiveComponent proxies, owner-constructed proxies, light functions, Slate material resources) force-materialize instead.
// Not tracked (re-resolve every frame, or assumed to never use runtime-elided MIDs): RVT pages, Lumen captures,
// and the proxy-owned ray-tracing material caches of niche dynamic primitives (Cable, TextRender, LidarPointCloud); field remedy is the mode CVar.
// Accessors expose per-thread state to scene-proxy construction, including inside closed AutoRTFM transactions.
static UE::MaterialInstance::FRenderProxyDependencyContext& GetMutableRenderProxyDependencyContext()
{
	static thread_local UE::MaterialInstance::FRenderProxyDependencyContext Context;
	return Context;
}

#if UE_TEST_MATERIAL_PROXY_ELISION
static uint32& GetMutableUntrackedFallbackRenderProxyFetchCount()
{
	static thread_local uint32 Count;
	return Count;
}
#endif

namespace UE::MaterialInstance
{
	FScopedRenderProxyDependent::FScopedRenderProxyDependent(const IPrimitiveComponent* InConstructingComponent)
		: PreviousContext(GetMutableRenderProxyDependencyContext())
	{
		GetMutableRenderProxyDependencyContext() = FRenderProxyDependencyContext{ .ConstructingComponent = InConstructingComponent };
	}

	FScopedRenderProxyDependent::FScopedRenderProxyDependent(FSceneInterface* InBakingScene, FPrimitiveSceneInfo* InBakingPrimitive)
		: PreviousContext(GetMutableRenderProxyDependencyContext())
	{
		GetMutableRenderProxyDependencyContext() = FRenderProxyDependencyContext{ .BakingScene = InBakingScene, .BakingPrimitive = InBakingPrimitive };
	}

	FScopedRenderProxyDependent::FScopedRenderProxyDependent(EForceMaterializeRenderProxies)
		: PreviousContext(GetMutableRenderProxyDependencyContext())
	{
		GetMutableRenderProxyDependencyContext() = FRenderProxyDependencyContext{ .bForceMaterialize = true };
	}

	FScopedRenderProxyDependent::~FScopedRenderProxyDependent()
	{
		GetMutableRenderProxyDependencyContext() = PreviousContext;
	}

	const FRenderProxyDependencyContext& GetRenderProxyDependencyContext()
	{
		return GetMutableRenderProxyDependencyContext();
	}

#if UE_TEST_MATERIAL_PROXY_ELISION
	uint32 GetUntrackedFallbackRenderProxyFetchCount()
	{
		return GetMutableUntrackedFallbackRenderProxyFetchCount();
	}
#endif
}

// Components that baked a fallback proxy while a used instance was still proxy-less; consumed to dirty exactly them when that instance materializes.
struct FFallbackProxyDependents
{
	struct FDependentSet
	{
		TSet<TWeakObjectPtr<UPrimitiveComponent>> Components;
		int32 AddsSinceCompaction = 0;
	};

	/** Adds between compaction sweeps of a dependent set's stale weak pointers. */
	static constexpr int32 DependentCompactionInterval = 64;

	/** Transactionally safe: registration and the flush run on the game thread inside Verse transactions. The instance mutex nests inside this one. */
	UE::FTransactionallySafeMutex Mutex;
	TMap<TWeakObjectPtr<const UMaterialInstance>, FDependentSet> Map;
};

// Materializations and dependent marks that arrived while marking render state dirty was illegal; drained at the next frame start.
struct FPendingRenderProxyWork
{
	UE::FTransactionallySafeMutex Mutex;
	TArray<TWeakObjectPtr<UMaterialInstance>> PendingInitResources;
	TArray<TWeakObjectPtr<UMaterialInstance>> PendingDependentFlushes;
	TArray<TWeakObjectPtr<UPrimitiveComponent>> PendingDirtyDependents;
};

// Constructed in the open: the first use can be a closed transaction, and programs that stop before EndOfEngineInit skip the priming below.
static FFallbackProxyDependents& GetFallbackProxyDependents()
{
	FFallbackProxyDependents* Dependents = nullptr;
	UE_AUTORTFM_OPEN
	{
		Dependents = &TLazySingleton<FFallbackProxyDependents>::Get();
	};
	return *Dependents;
}

static FPendingRenderProxyWork& GetPendingRenderProxyWork()
{
	FPendingRenderProxyWork* Work = nullptr;
	UE_AUTORTFM_OPEN
	{
		Work = &TLazySingleton<FPendingRenderProxyWork>::Get();
	};
	return *Work;
}

static void DrainPendingRenderProxyWork()
{
	FPendingRenderProxyWork& Work = GetPendingRenderProxyWork();

	TArray<TWeakObjectPtr<UMaterialInstance>> PendingInitResources;
	TArray<TWeakObjectPtr<UMaterialInstance>> PendingDependentFlushes;
	TArray<TWeakObjectPtr<UPrimitiveComponent>> PendingDirtyDependents;
	{
		UE::TUniqueLock Lock(Work.Mutex);
		if (Work.PendingInitResources.IsEmpty() && Work.PendingDependentFlushes.IsEmpty() && Work.PendingDirtyDependents.IsEmpty())
		{
			return;
		}
		PendingInitResources = MoveTemp(Work.PendingInitResources);
		PendingDependentFlushes = MoveTemp(Work.PendingDependentFlushes);
		PendingDirtyDependents = MoveTemp(Work.PendingDirtyDependents);
	}

	for (const TWeakObjectPtr<UMaterialInstance>& WeakInstance : PendingInitResources)
	{
		if (UMaterialInstance* Instance = WeakInstance.Get())
		{
			Instance->FinishDeferredRenderProxyInitialization();
		}
	}

	for (const TWeakObjectPtr<UMaterialInstance>& WeakInstance : PendingDependentFlushes)
	{
		if (UMaterialInstance* Instance = WeakInstance.Get())
		{
			Instance->FlushFallbackProxyDependents();
		}
	}

	// Frame start: SendAllEndOfFrameUpdates is not running, so marking is always legal.
	for (const TWeakObjectPtr<UPrimitiveComponent>& WeakComponent : PendingDirtyDependents)
	{
		if (UPrimitiveComponent* Component = WeakComponent.Get())
		{
			CSV_CUSTOM_STAT(MaterialInstance, DependentsDirtied, 1, ECsvCustomStatOp::Accumulate);
			Component->MarkRenderStateDirty();
		}
	}
}

static FDelayedAutoRegisterHelper GPendingRenderProxyWorkDrainRegistration(EDelayedRegisterRunPhase::EndOfEngineInit, []
{
	// Constructed up front so no first use pays for it mid-frame.
	GetFallbackProxyDependents();
	GetPendingRenderProxyWork();

	FCoreDelegates::OnBeginFrame.AddStatic(&DrainPendingRenderProxyWork);
	// Commandlets never broadcast OnBeginFrame but do pump the core ticker; draining twice a frame is cheap because it early-outs on empty queues.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
	{
		DrainPendingRenderProxyWork();
		return true;
	}));
});

// Queues the game-thread completion (InitResources plus the dependent flush) of a proxy created off the game thread for the frame-start drain.
static void QueueDeferredRenderProxyInitialization(UMaterialInstance* Instance)
{
	FPendingRenderProxyWork& Work = GetPendingRenderProxyWork();
	UE::TUniqueLock Lock(Work.Mutex);
	Work.PendingInitResources.Add(Instance);
}

// Queues only the dependent flush for an instance whose proxy was already wired off the game thread.
static void QueueDeferredFallbackDependentFlush(UMaterialInstance* Instance)
{
	FPendingRenderProxyWork& Work = GetPendingRenderProxyWork();
	UE::TUniqueLock Lock(Work.Mutex);
	Work.PendingDependentFlushes.Add(Instance);
}

// Registers the current baking context as a dependent of a proxy-less link handed out by a fallback fetch; the caller already raised the fallback flags under the instance mutex.
static void RegisterFallbackProxyDependent(const UE::MaterialInstance::FRenderProxyDependencyContext& Context, UPrimitiveComponent* DependentComponent, const UMaterialInstance* Instance)
{
	if (DependentComponent)
	{
		FFallbackProxyDependents& Dependents = GetFallbackProxyDependents();
		{
			UE::TUniqueLock Lock(Dependents.Mutex);
			// A destroyed instance never materializes, so an entry inserted after its purge would never be consumed.
			if (Instance->HasAnyFlags(RF_BeginDestroyed))
			{
				return;
			}
			// Materialization publishes under the instance mutex before the flush takes this lock, so a null re-read here (instance mutex nested inside)
			// guarantees the flush consumes this entry; a non-null one means it may already have run, so dirty the component through the drain instead.
			if (!Instance->GetInstanceRenderProxy())
			{
				FFallbackProxyDependents::FDependentSet& DependentSet = Dependents.Map.FindOrAdd(Instance);
				// Amortized compaction so instances that never materialize do not accumulate dead component entries.
				if (++DependentSet.AddsSinceCompaction >= FFallbackProxyDependents::DependentCompactionInterval)
				{
					DependentSet.AddsSinceCompaction = 0;
					for (auto It = DependentSet.Components.CreateIterator(); It; ++It)
					{
						if (!It->IsValid())
						{
							It.RemoveCurrent();
						}
					}
				}
				DependentSet.Components.Add(DependentComponent);
				CSV_CUSTOM_STAT(MaterialInstance, FallbackRegistrations, 1, ECsvCustomStatOp::Accumulate);
				return;
			}
		}

		FPendingRenderProxyWork& Work = GetPendingRenderProxyWork();
		UE::TUniqueLock Lock(Work.Mutex);
		Work.PendingDirtyDependents.Add(DependentComponent);
	}
	else
	{
		CSV_CUSTOM_STAT(MaterialInstance, FallbackRegistrations, 1, ECsvCustomStatOp::Accumulate);
		Context.BakingScene->AddMaterialFallbackProxyDependency(Instance, Context.BakingPrimitive);
	}
}

void UMaterialInstance::FinishDeferredRenderProxyInitialization()
{
	// A BeginDestroy that ran between the off-thread publication and this drain has already enqueued the proxy's clearing command; wiring after it
	// would recache uniform expressions on a proxy marked for collection, which FMaterialRenderProxy::CacheUniformExpressions treats as fatal.
	if (HasAnyFlags(RF_BeginDestroyed))
	{
		return;
	}

	InitResources();
	FlushFallbackProxyDependents();
}

void UMaterialInstance::FlushFallbackProxyDependents()
{
	check(IsInGameThread());
	TRACE_CPUPROFILER_EVENT_SCOPE(MaterialInstance_FlushFallbackProxyDependents);

	FFallbackProxyDependents& Dependents = GetFallbackProxyDependents();
	FFallbackProxyDependents::FDependentSet DependentSet;
	{
		UE::TUniqueLock Lock(Dependents.Mutex);
		Dependents.Map.RemoveAndCopyValue(this, DependentSet);
	}

	TArray<TWeakObjectPtr<UPrimitiveComponent>, TInlineAllocator<8>> DeferredComponents;
	for (const TWeakObjectPtr<UPrimitiveComponent>& WeakComponent : DependentSet.Components)
	{
		if (UPrimitiveComponent* Component = WeakComponent.Get())
		{
			// Marking is illegal during the world's SendAllEndOfFrameUpdates and, with async render thread
			// updates, while the component's early update task is still in flight (bPostTickComponentUpdate
			// is already false then but marking would trip the race-condition Fatal); defer those to the
			// frame-start drain.
			UWorld* World = Component->GetWorld();
			if ((!World || !World->bPostTickComponentUpdate) && !Component->IsRenderStateUpdating())
			{
				CSV_CUSTOM_STAT(MaterialInstance, DependentsDirtied, 1, ECsvCustomStatOp::Accumulate);
				Component->MarkRenderStateDirty();
			}
			else
			{
				DeferredComponents.Add(Component);
			}
		}
	}
	if (DeferredComponents.Num() > 0)
	{
		FPendingRenderProxyWork& Work = GetPendingRenderProxyWork();
		UE::TUniqueLock Lock(Work.Mutex);
		Work.PendingDirtyDependents.Append(DeferredComponents);
	}

	// Static-mesh bakes are tracked per primitive on the scenes. Read under the instance mutex after publication, raised there by the bake before its re-read, so no registration is missed.
	bool bNotifyScenes = false;
	{
		UE::TUniqueLock Lock(RenderProxyMutex);
		bNotifyScenes = bRegisteredSceneFallbackDependency;
	}
	if (bNotifyScenes)
	{
		// The scene dependents lock is a plain critical section shared with the render-thread bake, so a closed transaction defers this to commit, after the
		// mutex unlocks registered above (handlers run FIFO).
		UE_AUTORTFM_ONCOMMIT(this)
		{
			const UMaterialInterface* Instances[] = { this };
			GetRendererModule().NotifyMaterialFallbackProxiesMaterialized(Instances, /*bInvalidateDependents*/ true);
		};
	}
}

void UMaterialInstance::InitResourcesAfterOverrideCopy()
{
	// Bulk copies bypass the lazily-creating setters: allocate first so InitResources wires the proxy once, then refresh whatever baked the fallback.
	// IsRenderRedundant reads game-thread profile state, so off the game thread materialize conservatively.
	bool bMaterialized = false;
	if (!GetInstanceRenderProxy() && Parent && (!IsInGameThread() || !IsRenderRedundant()))
	{
		bMaterialized = InitializeRenderProxy(ERenderProxyInitMode::Deferred);
	}

	// A BeginDestroy that raced the materialization has already enqueued the proxy's clearing command; wiring after it would recache
	// uniform expressions on a proxy marked for collection, which FMaterialRenderProxy::CacheUniformExpressions treats as fatal.
	if (HasAnyFlags(RF_BeginDestroyed))
	{
		return;
	}

	InitResources();

	if (bMaterialized)
	{
		if (IsInGameThread())
		{
			FlushFallbackProxyDependents();
		}
		else
		{
			QueueDeferredFallbackDependentFlush(this);
		}
	}
}

bool UMaterialInstance::InitializeRenderProxy(ERenderProxyInitMode InitMode)
{
	LLM_SCOPE(ELLMTag::MaterialInstance);
	TRACE_CPUPROFILER_EVENT_SCOPE(MaterialInstance_InitializeRenderProxy);

	// Post-BeginDestroy, a published proxy would miss BeginDestroy's release.
	if (GetInstanceRenderProxy()
		|| HasAnyFlags(RF_ClassDefaultObject | RF_BeginDestroyed)
		|| !FApp::CanEverRenderOrProduceRenderData())
	{
		return false;
	}

	FMaterialInstanceRenderProxy* NewProxy = new FMaterialInstanceRenderProxy(this);

	// Wire the parent before publication so a render-thread fetch never sees a half-wired proxy. Skipped without a parent: the proxy
	// already degrades to the default material on its own, and MIC construction must not pull in UMaterial::GetDefaultMaterial.
	if (Parent)
	{
		NewProxy->InitParentBeforePublish(GetSafeRenderProxyParent(this));
	}

	// The mutex serializes creators (ParallelFor CreateSceneProxy) and BeginDestroy, which snapshots the proxy after RF_BeginDestroyed is set: a
	// publication either precedes that snapshot and gets a clearing command, or sees the flag and gives up. Only the publisher may set
	// bResourceCreated, or a loser could re-set it after the clear and wedge IsReadyForFinishDestroy. In a closed transaction all of this rolls back.
	bool bPublished = false;
	{
		UE::TUniqueLock Lock(RenderProxyMutex);
		if (!RenderProxy && !HasAnyFlags(RF_BeginDestroyed))
		{
			RenderProxy = NewProxy;
			bResourceCreated = true;
			bPublished = true;
		}
	}
	if (!bPublished)
	{
		// Never escaped this scope, so a plain delete is enough.
		delete NewProxy;
		return false;
	}
	CSV_CUSTOM_STAT(MaterialInstance, ProxyMaterializations, 1, ECsvCustomStatOp::Accumulate);

	// Immediate mode (lazy creation from a parameter set) gets no later InitResources, so run the full canonical wiring now.
	// Also without a parent: InitResources substitutes the default material, and a proxy that never reaches it has no uniform buffer to bind.
	if (InitMode == ERenderProxyInitMode::Immediate)
	{
		if (!IsInGameThread())
		{
			// InitResources is game-thread-only: wire what a bake made right here needs now and leave the rest to the frame-start drain. The cache
			// request matters because Nanite shading bins bind the material uniform buffer without the collectors' lazy re-check.
			if (!Parent)
			{
				NewProxy->GameThread_SetParent(GetSafeRenderProxyParent(this));
			}
			NewProxy->GameThread_UpdateCachedData(GetCachedInstanceData());
			NewProxy->CacheUniformExpressions_GameThread(/*bRecreateUniformBuffer*/ false);
			QueueDeferredRenderProxyInitialization(this);
			return true;
		}

		InitResources();

		// Unconditional: a pre-publish fetch can set the fallback flag concurrently, and the flush only touches registered dependents.
		FlushFallbackProxyDependents();
	}
	return true;
}

/**
 * Initializes MI parameters from the game thread.
 */
void GameThread_InitMIParameters(const UMaterialInstance& Instance)
{
	if (Instance.HasAnyFlags(RF_ClassDefaultObject) || !FApp::CanEverRender())
	{
		return;
	}

	FMaterialInstanceRenderProxy* RenderProxy = Instance.GetInstanceRenderProxy();
	if (!RenderProxy)
	{
		return;
	}

	FMaterialInstanceParameterSet ParameterSet;

	// Scalar parameters
	ParameterSet.ScalarParameters.Reserve(Instance.ScalarParameterValues.Num());
	for (const FScalarParameterValue& Parameter : Instance.ScalarParameterValues)
	{
		auto& ParamRef = ParameterSet.ScalarParameters.AddDefaulted_GetRef();
		ParamRef.Info = Parameter.ParameterInfo;
		ParamRef.Value = FScalarParameterValue::GetValue(Parameter);
	}

	// Vector parameters
	ParameterSet.VectorParameters.Reserve(Instance.VectorParameterValues.Num());
	for (const FVectorParameterValue& Parameter : Instance.VectorParameterValues)
	{
		auto& ParamRef = ParameterSet.VectorParameters.AddDefaulted_GetRef();
		ParamRef.Info = Parameter.ParameterInfo;
		ParamRef.Value = FVectorParameterValue::GetValue(Parameter);
	}

	// Double Vector parameters
	ParameterSet.DoubleVectorParameters.Reserve(Instance.DoubleVectorParameterValues.Num());
	for (const FDoubleVectorParameterValue& Parameter : Instance.DoubleVectorParameterValues)
	{
		auto& ParamRef = ParameterSet.DoubleVectorParameters.AddDefaulted_GetRef();
		ParamRef.Info = Parameter.ParameterInfo;
		ParamRef.Value = FDoubleVectorParameterValue::GetValue(Parameter);
	}

	// Texture + Fonts parameters
	ParameterSet.TextureParameters.Reserve(Instance.TextureParameterValues.Num() + Instance.FontParameterValues.Num());
	for (const FTextureParameterValue& Parameter : Instance.TextureParameterValues)
	{
		auto& ParamRef = ParameterSet.TextureParameters.AddDefaulted_GetRef();
		ParamRef.Info = Parameter.ParameterInfo;
		ParamRef.Value = FTextureParameterValue::GetValue(Parameter);
	}
	for (const FFontParameterValue& Parameter : Instance.FontParameterValues)
	{
		auto& ParamRef = ParameterSet.TextureParameters.AddDefaulted_GetRef();
		ParamRef.Info = Parameter.ParameterInfo;
		ParamRef.Value = FFontParameterValue::GetValue(Parameter);
	}

	ParameterSet.TextureCollectionParameters.Reserve(Instance.TextureCollectionParameterValues.Num());
	for (const FTextureCollectionParameterValue& Parameter : Instance.TextureCollectionParameterValues)
	{
		auto& ParamRef = ParameterSet.TextureCollectionParameters.AddDefaulted_GetRef();
		ParamRef.Info = Parameter.ParameterInfo;
		ParamRef.Value = FTextureCollectionParameterValue::GetValue(Parameter);
	}

	ParameterSet.ParameterCollectionParameters.Reserve(Instance.ParameterCollectionParameterValues.Num());
	for (const FParameterCollectionParameterValue& Parameter : Instance.ParameterCollectionParameterValues)
	{
		auto& ParamRef = ParameterSet.ParameterCollectionParameters.AddDefaulted_GetRef();
		ParamRef.Info = Parameter.ParameterInfo;
		ParamRef.Value = FParameterCollectionParameterValue::GetValue(Parameter);
	}

	// RuntimeVirtualTexture parameters
	ParameterSet.RuntimeVirtualTextureParameters.Reserve(Instance.RuntimeVirtualTextureParameterValues.Num());
	for (const FRuntimeVirtualTextureParameterValue& Parameter : Instance.RuntimeVirtualTextureParameterValues)
	{
		auto& ParamRef = ParameterSet.RuntimeVirtualTextureParameters.AddDefaulted_GetRef();
		ParamRef.Info = Parameter.ParameterInfo;
		ParamRef.Value = FRuntimeVirtualTextureParameterValue::GetValue(Parameter);
	}

	// SparseVolumeTexture parameters
	ParameterSet.SparseVolumeTextureParameters.Reserve(Instance.SparseVolumeTextureParameterValues.Num());
	for (const FSparseVolumeTextureParameterValue& Parameter : Instance.SparseVolumeTextureParameterValues)
	{
		auto& ParamRef = ParameterSet.SparseVolumeTextureParameters.AddDefaulted_GetRef();
		ParamRef.Info = Parameter.ParameterInfo;
		ParamRef.Value = FSparseVolumeTextureParameterValue::GetValue(Parameter);
	}

	// ToonProfile parameters
	ParameterSet.ToonProfileParameters.Reserve(Instance.ToonProfileParameterValues.Num());
	for (const FToonProfileParameterValue& Parameter : Instance.ToonProfileParameterValues)
	{
		auto& ParamRef = ParameterSet.ToonProfileParameters.AddDefaulted_GetRef();
		ParamRef.Info = Parameter.ParameterInfo;
		ParamRef.Value = FToonProfileParameterValue::GetValue(Parameter);
	}

	// Material cache field parameters
	ParameterSet.MaterialCacheFieldParameters.Reserve(Instance.MaterialCacheFieldParameterValues.Num());
	for (const FMaterialCacheFieldParameterValue& Parameter : Instance.MaterialCacheFieldParameterValues)
	{
		auto& ParamRef = ParameterSet.MaterialCacheFieldParameters.AddDefaulted_GetRef();
		ParamRef.Info = Parameter.ParameterInfo;
		ParamRef.Value = FMaterialCacheFieldParameterValue::GetValue(Parameter);
	}

	FStaticParameterSet StaticParamSet = Instance.GetStaticParameters();
	ParameterSet.StaticSwitchParameters.Reserve(StaticParamSet.StaticSwitchParameters.Num());
	for(const FStaticSwitchParameter& Param : StaticParamSet.StaticSwitchParameters)
	{
		if(Param.IsOverride())
		{
			FMaterialParameterMetadata Result;
			Param.GetValue(Result);
			auto& ParamRef = ParameterSet.StaticSwitchParameters.AddDefaulted_GetRef();
			ParamRef.Info = FHashedMaterialParameterInfo(Param.ParameterInfo);
			ParamRef.Value = Result.Value.AsStaticSwitch();
		}
	}

	ParameterSet.UserSceneTextureOverrides = Instance.UserSceneTextureOverrides;
	ParameterSet.PostProcessBlendableOverrides.bOverrideBlendableLocation = Instance.bOverrideBlendableLocation;
	ParameterSet.PostProcessBlendableOverrides.bOverrideBlendablePriority = Instance.bOverrideBlendablePriority;
	ParameterSet.PostProcessBlendableOverrides.BlendableLocationOverride = Instance.BlendableLocationOverride;
	ParameterSet.PostProcessBlendableOverrides.BlendablePriorityOverride = Instance.BlendablePriorityOverride;

	ENQUEUE_RENDER_COMMAND(InitMIParameters)(
		[RenderProxy, Parameters = MoveTemp(ParameterSet)](FRHICommandListImmediate& RHICmdList) mutable
		{
			RenderProxy->InitMIParameters(Parameters);
		});
}

void UMaterialInstance::InitResources()
{
	// TODO - should merge all of render commands sent to initialize resource into a single command
	// Set the material instance's parent on its resources.
	FMaterialInstanceRenderProxy* LocalRenderProxy = GetInstanceRenderProxy();
	if (LocalRenderProxy)
	{
		UMaterialInterface* SafeParent = GetSafeRenderProxyParent(this);
		LocalRenderProxy->GameThread_SetParent(SafeParent);
		LocalRenderProxy->GameThread_UpdateCachedData(GetCachedInstanceData());
	}

	GameThread_InitMIParameters(*this);
	PropagateDataToMaterialProxy();

	CacheMaterialInstanceUniformExpressions(this);

	// Scene rendering flushes pending uniform-expression cache requests before any fetch, and the request above is queued first, so untracked
	// fetches never bind an unevaluated proxy. Skipped once BeginDestroy ran: the clear IsReadyForFinishDestroy queues must stay the last write into
	// the instance.
	if (LocalRenderProxy && !HasAnyFlags(RF_BeginDestroyed))
	{
		ENQUEUE_RENDER_COMMAND(MarkMaterialInstanceProxyReady)([this, LocalRenderProxy](FRHICommandListImmediate&)
		{
			RenderThreadRenderProxy = LocalRenderProxy;
		});
	}
}

UMaterialInstance::~UMaterialInstance()
{
}

const UMaterial* UMaterialInstance::GetMaterial() const
{
	check(IsInGameThread() || IsInParallelGameThread() || IsAsyncLoading());
	if(GetReentrantFlag())
	{
		return UMaterial::GetDefaultMaterial(MD_Surface);
	}

	FMICReentranceGuard	Guard(this);
	if(Parent)
	{
		return Parent->GetMaterial();
	}
	else
	{
		return UMaterial::GetDefaultMaterial(MD_Surface);
	}
}

const UMaterial* UMaterialInstance::GetMaterial_Concurrent(TMicRecursionGuard RecursionGuard) const
{
	if(!Parent || RecursionGuard.Contains(this))
	{
		return UMaterial::GetDefaultMaterial(MD_Surface);
	}

	RecursionGuard.Set(this);
	return Parent->GetMaterial_Concurrent(RecursionGuard);
}

UMaterial* UMaterialInstance::GetMaterial()
{
	if(GetReentrantFlag())
	{
		return UMaterial::GetDefaultMaterial(MD_Surface);
	}

	FMICReentranceGuard	Guard(this);
	if(Parent)
	{
		return Parent->GetMaterial();
	}
	else
	{
		return UMaterial::GetDefaultMaterial(MD_Surface);
	}
}

void UMaterialInstance::GetMaterialInheritanceChain(FMaterialInheritanceChain& OutChain) const
{
	if (!OutChain.MaterialInstances.Contains(this))
	{
		OutChain.MaterialInstances.Add(this);
		if (!OutChain.CachedExpressionData)
		{
			OutChain.CachedExpressionData = CachedExpressionData.Get();
		}

		if (Parent)
		{
			return Parent->GetMaterialInheritanceChain(OutChain);
		}
	}

	UMaterial::GetDefaultMaterial(MD_Surface)->GetMaterialInheritanceChain(OutChain);
}

const FMaterialCachedExpressionData& UMaterialInstance::GetCachedExpressionData(TMicRecursionGuard RecursionGuard) const
{
	const FMaterialCachedExpressionData* LocalData = CachedExpressionData.Get();
	if (LocalData)
	{
		return *LocalData;
	}

	if (Parent && !RecursionGuard.Contains(this))
	{
		RecursionGuard.Set(this);
		return Parent->GetCachedExpressionData(RecursionGuard);
	}

	return UMaterial::GetDefaultMaterial(MD_Surface)->GetCachedExpressionData();
}

bool UMaterialInstance::GetParameterOverrideValue(EMaterialParameterType Type, const FMemoryImageMaterialParameterInfo& ParameterInfo, FMaterialParameterMetadata& OutResult) const
{
	bool bResult = false;
	switch (Type)
	{
	case EMaterialParameterType::Scalar: bResult = GameThread_GetParameterValue(ScalarParameterValues, ParameterInfo, OutResult); break;
	case EMaterialParameterType::Vector: bResult = GameThread_GetParameterValue(VectorParameterValues, ParameterInfo, OutResult); break;
	case EMaterialParameterType::DoubleVector: bResult = GameThread_GetParameterValue(DoubleVectorParameterValues, ParameterInfo, OutResult); break;
	case EMaterialParameterType::Texture: bResult = GameThread_GetParameterValue(TextureParameterValues, ParameterInfo, OutResult); break;
	case EMaterialParameterType::TextureCollection: bResult = GameThread_GetParameterValue(TextureCollectionParameterValues, ParameterInfo, OutResult); break;
	case EMaterialParameterType::ParameterCollection: bResult = GameThread_GetParameterValue(ParameterCollectionParameterValues, ParameterInfo, OutResult); break;
	case EMaterialParameterType::RuntimeVirtualTexture: bResult = GameThread_GetParameterValue(RuntimeVirtualTextureParameterValues, ParameterInfo, OutResult); break;
	case EMaterialParameterType::SparseVolumeTexture: bResult = GameThread_GetParameterValue(SparseVolumeTextureParameterValues, ParameterInfo, OutResult); break;
	case EMaterialParameterType::Font: bResult = GameThread_GetParameterValue(FontParameterValues, ParameterInfo, OutResult); break;
	case EMaterialParameterType::ToonProfile: bResult = GameThread_GetParameterValue(ToonProfileParameterValues, ParameterInfo, OutResult); break;
	case EMaterialParameterType::MaterialCacheField: bResult = GameThread_GetParameterValue(MaterialCacheFieldParameterValues, ParameterInfo, OutResult); break;
	case EMaterialParameterType::StaticSwitch: bResult = GameThread_GetParameterValue(StaticParametersRuntime.StaticSwitchParameters, ParameterInfo, OutResult); break;
#if WITH_EDITORONLY_DATA
	case EMaterialParameterType::StaticComponentMask:
		bResult = GameThread_GetParameterValue(GetEditorOnlyData()->StaticParameters.StaticComponentMaskParameters, ParameterInfo, OutResult);
		break;
#endif // WITH_EDITORONLY_DATA
	default: checkNoEntry(); break;
	}
	return bResult;
}

bool UMaterialInstance::GetParameterValue(EMaterialParameterType Type, const FMemoryImageMaterialParameterInfo& ParameterInfo, FMaterialParameterMetadata& OutResult, EMaterialGetParameterValueFlags Flags) const
{
	FMaterialInheritanceChain InstanceChain;
	GetMaterialInheritanceChain(InstanceChain);

	bool bResult = false;
	int32 ParamIndex = INDEX_NONE;

	// We always look through Base Material Values for properties, even if overriden
	if (EnumHasAnyFlags(Flags, EMaterialGetParameterValueFlags::CheckNonOverrides))
	{
		const FMaterialCachedExpressionData& UsedExpressionData = InstanceChain.GetCachedExpressionData();
		ParamIndex = UsedExpressionData.FindParameterIndex(Type, ParameterInfo);
		if (ParamIndex != INDEX_NONE)
		{
			UsedExpressionData.FillParameterPropertiesByIndex(Type, ParamIndex, OutResult);
		}
	}

	const bool bCheckInstanceOverrides = EnumHasAnyFlags(Flags, EMaterialGetParameterValueFlags::CheckInstanceOverrides);
	FMemoryImageMaterialParameterInfo CurrentParameterInfo = ParameterInfo;
	bool bHasValidParameter = true;

	// Check instance chain for overriden values
	int32 ParentIndex = 0;
	while (bHasValidParameter && ParentIndex < InstanceChain.MaterialInstances.Num())
	{
		const UMaterialInstance* Instance = InstanceChain.MaterialInstances[ParentIndex];

		// Don't check overrides for Index0, unless CheckInstanceOverrides is set
		if (ParentIndex > 0 || bCheckInstanceOverrides)
		{
			if (Instance->GetParameterOverrideValue(Type, CurrentParameterInfo, OutResult))
			{
#if WITH_EDITORONLY_DATA
				if (ParentIndex == 0)
				{
					// If value was set on this instance, set the override flag
					OutResult.bOverride = true;
				}
#endif
				bResult = true;
				break;
			}
		}

		bHasValidParameter = CurrentParameterInfo.RemapLayerIndex(MakeArrayView(Instance->GetCachedInstanceData().ParentLayerIndexRemap), CurrentParameterInfo);
		ParentIndex++;
	}

	if (!bResult && EnumHasAnyFlags(Flags, EMaterialGetParameterValueFlags::CheckNonOverrides) && ParamIndex != INDEX_NONE)
	{
		// We already have properties. Get value.
		const FMaterialCachedExpressionData& UsedExpressionData = InstanceChain.GetCachedExpressionData();
		UsedExpressionData.FillParameterValueByIndex(Type, ParamIndex, OutResult);
		bResult = true;
	}

	return bResult;
}

static FName NAME_RefractionDepthBias("RefractionDepthBias");
static FName NAME_RefractionBias("RefractionBias");
bool UMaterialInstance::GetRefractionSettings(float& OutBiasValue) const
{
	bool bFoundAValue = false;

	FMaterialParameterInfo ParamInfo;
	if( GetLinkerUEVersion() >= VER_UE4_REFRACTION_BIAS_TO_REFRACTION_DEPTH_BIAS )
	{
		ParamInfo.Name = NAME_RefractionDepthBias;
	}
	else
	{
		ParamInfo.Name = NAME_RefractionBias;
	}

	const FScalarParameterValue* BiasParameterValue = GameThread_FindParameterByName(ScalarParameterValues, ParamInfo);
	if (BiasParameterValue)
	{
		OutBiasValue = BiasParameterValue->ParameterValue;
		return true;
	}
	else if(Parent)
	{
		return Parent->GetRefractionSettings(OutBiasValue);
	}
	else
	{
		return false;
	}
}

bool UMaterialInstance::GetUserSceneTextureOverride(FName& InOutName) const
{
	// Number of overrides possible is small (maximum 6, in most practical cases 1 or 2), and FName comparison cheap,
	// so the assumption is that an array search will be cheaper than the overhead of going through a hash lookup.
	// Plus an array takes half the space of THashedMaterialParameterMap, saving memory.
	for (const FUserSceneTextureOverride& Override : UserSceneTextureOverrides)
	{
		if (Override.Key == InOutName)
		{
			InOutName = Override.Value;
			return true;
		}
	}

	if (Parent)
	{
		return Parent->GetUserSceneTextureOverride(InOutName);
	}
	else
	{
		return false;
	}
}

EBlendableLocation UMaterialInstance::GetBlendableLocation(const UMaterial* Base) const
{
	check(Base);

	// Replacing Tonemapper can't be overridden from
	if (Base->BlendableLocation == BL_ReplacingTonemapper)
	{
		return BL_ReplacingTonemapper;
	}

	// Replacing Tonemapper can't be overridden to
	if (bOverrideBlendableLocation && BlendableLocationOverride != BL_ReplacingTonemapper)
	{
		return BlendableLocationOverride;
	}
	else if (Parent)
	{
		return Parent->GetBlendableLocation(Base);
	}
	else
	{
		return Base->BlendableLocation;
	}
}

int32 UMaterialInstance::GetBlendablePriority(const UMaterial* Base) const
{
	check(Base);
	if (bOverrideBlendablePriority)
	{
		return BlendablePriorityOverride;
	}
	else if (Parent)
	{
		return Parent->GetBlendablePriority(Base);
	}
	else
	{
		return Base->BlendablePriority;
	}
}

void UMaterialInstance::GetTextureExpressionValues(const FMaterialResource* MaterialResource, TArray<UTexture*>& OutTextures, TArray<TArray<int32>>* OutIndices, bool bIncludeTextureCollections, bool bAllowOverrides) const
{
	Super::GetTextureExpressionValues(MaterialResource, OutTextures, OutIndices, bIncludeTextureCollections, bAllowOverrides);

#if WITH_EDITOR
	for (int32 i = 0; i < TransientTextureParameterOverrides.Num(); ++i)
	{
		OutTextures.AddUnique(TransientTextureParameterOverrides[i].OverrideTexture);
		OutTextures.AddUnique(TransientTextureParameterOverrides[i].PreviousTexture);
	}
#endif
}

void UMaterialInstance::GetTextureCollectionExpressionValues(const FMaterialResource* MaterialResource, TArray<UTextureCollection*>& OutTextureCollections) const
{
	check(MaterialResource);
	const FMaterialUniformView UniformExpressions = MaterialResource->GetUniforms();

	for (int32 TextureCollectionIndex = 0; TextureCollectionIndex < UniformExpressions.GetNumTextureCollections(); TextureCollectionIndex++)
	{
		UTextureCollection* TextureCollection = nullptr;
		UniformExpressions.GetGameThreadTextureCollectionValue(TextureCollectionIndex, this, *MaterialResource, TextureCollection);

		if (TextureCollection)
		{
			OutTextureCollections.AddUnique(TextureCollection);
		}
	}
}

void UMaterialInstance::GetUsedTextures(TArray<UTexture*>& OutTextures, TOptional<EMaterialQualityLevel::Type> InSpecificQualityLevel, TOptional<EShaderPlatform> InSpecificShaderPlatform) const
{
	FinishPendingShaderMaps();

	OutTextures.Empty();

	// Do not care if we're running dedicated server
	if (!FPlatformProperties::IsServerOnly())
	{
		const FInt32Range QualityLevelRange = BuildQualityLevelRange(InSpecificQualityLevel);
		const FInt32Range ShaderPlatformRange = BuildShaderPlatformRange(InSpecificShaderPlatform);

		const UMaterial* BaseMaterial = GetMaterial();
		const UMaterialInstance* MaterialInstanceToUse = this;

		if (BaseMaterial && !BaseMaterial->IsDefaultMaterial())
		{
			// Walk up the material instance chain to the first parent that has static parameters
			while (MaterialInstanceToUse && !MaterialInstanceToUse->bHasStaticPermutationResource)
			{
				MaterialInstanceToUse = Cast<const UMaterialInstance>(MaterialInstanceToUse->Parent);
			}

			// Use the uniform expressions from the lowest material instance with static parameters in the chain, if one exists
			const UMaterialInterface* MaterialToUse = (MaterialInstanceToUse && MaterialInstanceToUse->bHasStaticPermutationResource) ? (const UMaterialInterface*)MaterialInstanceToUse : (const UMaterialInterface*)BaseMaterial;

			TArray<const FMaterialResource*, TInlineAllocator<4>> MatchedResources = GetMaterialResources(MaterialToUse, QualityLevelRange, ShaderPlatformRange);

			for (const FMaterialResource* CurrentResource : MatchedResources)
			{
				constexpr bool bIncludeTextureCollections = true;
				constexpr bool bAllowOverrides = true;
				GetTextureExpressionValues(CurrentResource, OutTextures, nullptr, bIncludeTextureCollections, bAllowOverrides);
			}
		}
		else
		{
			// If the material instance has no material, use the default material.
			UMaterial::GetDefaultMaterial(MD_Surface)->GetUsedTextures(OutTextures, InSpecificQualityLevel, InSpecificShaderPlatform);
		}
	}
}

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
void UMaterialInstance::LogMaterialsAndTextures(FOutputDevice& Ar, int32 Indent) const
{
	auto World = GetWorld();
	const EMaterialQualityLevel::Type QualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;
	const ERHIFeatureLevel::Type FeatureLevel = World ? World->GetFeatureLevel() : GMaxRHIFeatureLevel;

	Ar.Logf(TEXT("%sMaterialInstance: %s"), FCString::Tab(Indent), *GetName());

	if (FPlatformProperties::IsServerOnly())
	{
		Ar.Logf(TEXT("%sNo Textures: IsServerOnly"), FCString::Tab(Indent + 1));
	}
	else
	{
		const UMaterialInstance* MaterialInstanceToUse = nullptr;
		const UMaterial* MaterialToUse = nullptr;

		const UMaterialInterface* CurrentMaterialInterface = this;
		{
			TSet<const UMaterialInterface*> MaterialParents;

			// Walk up the parent chain to the materials to use.
			while (CurrentMaterialInterface && !MaterialParents.Contains(CurrentMaterialInterface))
			{
				MaterialParents.Add(CurrentMaterialInterface);

				const UMaterialInstance* CurrentMaterialInstance = Cast<const UMaterialInstance>(CurrentMaterialInterface);
				const UMaterial* CurrentMaterial = Cast<const UMaterial>(CurrentMaterialInterface);

				// The parent material is the first parent of this class.
				if (!MaterialToUse && CurrentMaterial)
				{
					MaterialToUse = CurrentMaterial;
				}

				if (!MaterialInstanceToUse && CurrentMaterialInstance && CurrentMaterialInstance->bHasStaticPermutationResource)
				{
					MaterialInstanceToUse = CurrentMaterialInstance;
				}

				CurrentMaterialInterface = CurrentMaterialInstance ? ToRawPtr(CurrentMaterialInstance->Parent) : nullptr;
			}
		}

		if (CurrentMaterialInterface)
		{
			Ar.Logf(TEXT("%sNo Textures : Cycling Parent Loop"), FCString::Tab(Indent + 1));
		}
		else if (MaterialInstanceToUse)
		{
			const FMaterialResource* MaterialResource = FindMaterialResource(MaterialInstanceToUse->StaticPermutationMaterialResources, GetFeatureLevelShaderPlatform_Checked(FeatureLevel), QualityLevel, true);
			if (MaterialResource)
			{
				if (MaterialResource->HasValidGameThreadShaderMap())
				{
					TArray<UTexture*> Textures;
					constexpr bool bIncludeTextureCollections = false;
					constexpr bool bAllowOverrides = true;
					GetTextureExpressionValues(MaterialResource, Textures, nullptr, bIncludeTextureCollections, bAllowOverrides);

					for (UTexture* Texture : Textures)
					{
						if (Texture)
						{
							Ar.Logf(TEXT("%s%s"), FCString::Tab(Indent + 1), *Texture->GetName());
						}
					}
				}
				else
				{
					Ar.Logf(TEXT("%sNo Textures : Invalid GameThread ShaderMap"), FCString::Tab(Indent + 1));
				}
			}
			else
			{
				Ar.Logf(TEXT("%sNo Textures : Invalid MaterialResource"), FCString::Tab(Indent + 1));
			}
		}
		else if (MaterialToUse)
		{
			MaterialToUse->LogMaterialsAndTextures(Ar, Indent + 1);
		}
		else
		{
			Ar.Logf(TEXT("%sNo Textures : No Material Found"), FCString::Tab(Indent + 1));
		}
	}
}
#endif // !(UE_BUILD_SHIPPING || UE_BUILD_TEST)

// Deprecated in 5.7
void UMaterialInstance::ValidateTextureOverrides(ERHIFeatureLevel::Type InFeatureLevel) const
{
	return ValidateTextureOverrides(GetFeatureLevelShaderPlatform_Checked(InFeatureLevel));
}

void UMaterialInstance::ValidateTextureOverrides(EShaderPlatform InShaderPlatform) const
{
	if (!(IsInGameThread() || IsAsyncLoading() || UE::IsSavingPackage()))
	{
		// Fatal to call getmaterial in a non-game thread or async loading
		return;
	}

	const UMaterial* Material = GetMaterial_Concurrent();
	const FMaterialResource* CurrentResource = Material->GetMaterialResource(InShaderPlatform);
	const bool bShouldValidateVTUsage = UseVirtualTexturing(GMaxRHIShaderPlatform);

	if (!CurrentResource)
	{
		return;
	}

	FString MaterialName;
	GetName(MaterialName);

	for (uint32 TypeIndex = 0; TypeIndex < NumMaterialTextureParameterTypes; ++TypeIndex)
	{
		const EMaterialTextureParameterType ParameterType = (EMaterialTextureParameterType)TypeIndex;
		
		// SVT currently do not derive from UTexture and checking for GetMaterialType() validity is not necessary here because SVT are always MCT_SparseVolumeTexture.
		if (ParameterType == EMaterialTextureParameterType::SparseVolume)
		{
			continue;
		}

		for (const FMaterialTextureParameterInfo& TextureInfo : CurrentResource->GetUniformTextureExpressions(ParameterType))
		{
			UTexture* Texture = nullptr;
			TextureInfo.GetGameThreadTextureValue(this, *CurrentResource, Texture);
			if (Texture)
			{
				const EMaterialValueType TextureType = Texture->GetMaterialType();
				switch (ParameterType)
				{
				case EMaterialTextureParameterType::Standard2D:
					if (!(TextureType & (MCT_Texture2D | MCT_TextureExternal | MCT_TextureVirtual)))
					{
						UE_LOGF(LogMaterial, Error, "MaterialInstance \"%ls\" parameter '%ls' assigned texture \"%ls\" has invalid type, required 2D texture", *MaterialName, *TextureInfo.GetParameterName().ToString(), *Texture->GetName());
					}
					else if (bShouldValidateVTUsage && (TextureType & MCT_TextureVirtual))
					{
						UE_LOGF(LogMaterial, Error, "MaterialInstance \"%ls\" parameter '%ls' assigned texture \"%ls\" requires non-virtual texture", *MaterialName, *TextureInfo.GetParameterName().ToString(), *Texture->GetName());
					}
					break;
				case EMaterialTextureParameterType::Cube:
					if (!(TextureType & MCT_TextureCube))
					{
						UE_LOGF(LogMaterial, Error, "MaterialInstance \"%ls\" parameter '%ls' assigned texture \"%ls\" has invalid type, required Cube texture", *MaterialName, *TextureInfo.GetParameterName().ToString(), *Texture->GetName());
					}
					break;
				case EMaterialTextureParameterType::Array2D:
					if (!(TextureType & MCT_Texture2DArray))
					{
						UE_LOGF(LogMaterial, Error, "MaterialInstance \"%ls\" parameter '%ls' assigned texture \"%ls\" has invalid type, required texture array", *MaterialName, *TextureInfo.GetParameterName().ToString(), *Texture->GetName());
					}
					break;
				case EMaterialTextureParameterType::ArrayCube:
					if (!(TextureType & MCT_TextureCubeArray))
					{
						UE_LOGF(LogMaterial, Error, "MaterialInstance \"%ls\" parameter '%ls' assigned texture \"%ls\" has invalid type, required texture cube array", *MaterialName, *TextureInfo.GetParameterName().ToString(), *Texture->GetName());
					}
					break;
				case EMaterialTextureParameterType::Volume:
					if (!(TextureType & MCT_VolumeTexture))
					{
						UE_LOGF(LogMaterial, Error, "MaterialInstance \"%ls\" parameter '%ls' assigned texture \"%ls\" has invalid type, required Volume texture", *MaterialName, *TextureInfo.GetParameterName().ToString(), *Texture->GetName());
					}
					break;
				case EMaterialTextureParameterType::Virtual:
					if (!(TextureType & (MCT_Texture2D | MCT_TextureExternal | MCT_TextureVirtual)))
					{
						UE_LOGF(LogMaterial, Error, "MaterialInstance \"%ls\" parameter '%ls' assigned texture \"%ls\" has invalid type, required 2D texture", *MaterialName, *TextureInfo.GetParameterName().ToString(), *Texture->GetName());
					}
					else if (bShouldValidateVTUsage && !(TextureType & MCT_TextureVirtual))
					{
						UE_LOGF(LogMaterial, Error, "MaterialInstance \"%ls\" parameter '%ls' assigned texture \"%ls\" requires virtual texture", *MaterialName, *TextureInfo.GetParameterName().ToString(), *Texture->GetName());
					}
					break;
				default:
					checkNoEntry();
					break;
				}
			}
		}
	}
}

void UMaterialInstance::GetUsedTexturesAndIndices(TArray<UTexture*>& OutTextures, TArray< TArray<int32> >& OutIndices, EMaterialQualityLevel::Type QualityLevel, EShaderPlatform InShaderPlatform) const
{
	FinishPendingShaderMaps();

	OutTextures.Empty();
	OutIndices.Empty();

	if (!FPlatformProperties::IsServerOnly())
	{
		const UMaterialInstance* MaterialInstanceToUse = this;
		// Walk up the material instance chain to the first parent that has static parameters
		while (MaterialInstanceToUse && !MaterialInstanceToUse->bHasStaticPermutationResource)
		{
			MaterialInstanceToUse = Cast<const UMaterialInstance>(MaterialInstanceToUse->Parent);
		}

		if (MaterialInstanceToUse && MaterialInstanceToUse->bHasStaticPermutationResource)
		{
			const FMaterialResource* CurrentResource = FindMaterialResource(MaterialInstanceToUse->StaticPermutationMaterialResources, InShaderPlatform, QualityLevel, true);
			if (CurrentResource)
			{
				constexpr bool bIncludeTextureCollections = false;
				constexpr bool bAllowOverrides = true;
				GetTextureExpressionValues(CurrentResource, OutTextures, &OutIndices, bIncludeTextureCollections, bAllowOverrides);
			}
		}
		else // Use the uniform expressions from the base material
		{ 
			const UMaterial* Material = GetMaterial();
			if (Material)
			{
				const FMaterialResource* MaterialResource = Material->GetMaterialResource(InShaderPlatform, QualityLevel);
				if( MaterialResource )
				{
					constexpr bool bIncludeTextureCollections = false;
					constexpr bool bAllowOverrides = true;
					GetTextureExpressionValues(MaterialResource, OutTextures, &OutIndices, bIncludeTextureCollections, bAllowOverrides);
				}
			}
			else // If the material instance has no material, use the default material.
			{
				UMaterial::GetDefaultMaterial(MD_Surface)->GetUsedTexturesAndIndices(OutTextures, OutIndices, QualityLevel, InShaderPlatform);
			}
		}
	}
}

void UMaterialInstance::OverrideTexture(const UTexture* InTextureToOverride, UTexture* OverrideTexture, ERHIFeatureLevel::Type InFeatureLevel)
{
#if WITH_EDITOR
	FinishPendingShaderMaps();

	FMaterialResource* SourceMaterialResource = nullptr;
	if (bHasStaticPermutationResource)
	{
		SourceMaterialResource = GetMaterialResource(GetFeatureLevelShaderPlatform_Checked(InFeatureLevel));
	}
	else
	{
		//@todo - this isn't handling chained MIC's correctly, where a parent in the chain has static parameters
		UMaterial* Material = GetMaterial();
		SourceMaterialResource = Material->GetMaterialResource(GetFeatureLevelShaderPlatform_Checked(InFeatureLevel));
	}

	if (SourceMaterialResource)
	{
		bool bShouldRecacheMaterialExpressions = false;
		for (int32 TypeIndex = 0; TypeIndex < NumMaterialTextureParameterTypes; TypeIndex++)
		{
			const TArrayView<const FMaterialTextureParameterInfo> Parameters = SourceMaterialResource->GetUniformTextureExpressions((EMaterialTextureParameterType)TypeIndex);
			// Iterate over each of the material's texture expressions.
			for (int32 i = 0; i < Parameters.Num(); ++i)
			{
				const FMaterialTextureParameterInfo& Parameter = Parameters[i];

				// Evaluate the expression in terms of this material instance.
				UTexture* Texture = NULL;
				Parameter.GetGameThreadTextureValue(this, *SourceMaterialResource, Texture);
				if (Texture != NULL && Texture == InTextureToOverride)
				{
					// Override this texture!
					SourceMaterialResource->TransientOverrides.SetTextureOverride((EMaterialTextureParameterType)TypeIndex, Parameter, OverrideTexture);
					bShouldRecacheMaterialExpressions = true;
				}
			}
		}

		if (bShouldRecacheMaterialExpressions)
		{
			RecacheUniformExpressions(false);
		}
	}

	// Override texture parameters as well
	OverrideTextureParameterValue(InTextureToOverride, OverrideTexture);
#endif // #if WITH_EDITOR
}

extern bool ShouldRecacheMaterialExpressions(const FMaterialResource* Resource, const FHashedMaterialParameterInfo& ParameterInfo);

void UMaterialInstance::SetNumericParameterDefault(EMaterialParameterType Type, const FHashedMaterialParameterInfo& ParameterInfo, const UE::Shader::FValue& Value, EShaderPlatform InShaderPlatform)
{
#if WITH_EDITOR
	if (bHasStaticPermutationResource)
	{
		FMaterialResource* SourceMaterialResource = GetMaterialResource(InShaderPlatform);
		if (SourceMaterialResource)
		{
			SourceMaterialResource->TransientOverrides.SetNumericOverride(Type, ParameterInfo, Value);
			if (ShouldRecacheMaterialExpressions(SourceMaterialResource, ParameterInfo))
			{
				RecacheUniformExpressions(false);
			}
		}
	}
#endif // #if WITH_EDITOR
}

void UMaterialInstance::ClearNumericParameterDefault(EMaterialParameterType Type, const FHashedMaterialParameterInfo& ParameterInfo, EShaderPlatform InShaderPlatform)
{
#if WITH_EDITOR
	if (bHasStaticPermutationResource)
	{
		FMaterialResource* SourceMaterialResource = GetMaterialResource(InShaderPlatform);
		if (SourceMaterialResource)
		{
			SourceMaterialResource->TransientOverrides.ClearNumericOverride(Type, ParameterInfo);
			if (ShouldRecacheMaterialExpressions(SourceMaterialResource, ParameterInfo))
			{
				RecacheUniformExpressions(false);
			}
		}
	}
#endif // #if WITH_EDITOR
}

uint32 UMaterialInstance::GetUsageFlags() const
{
	return UsageFlags;
}

bool UMaterialInstance::GetUsageByFlag(EMaterialUsage Usage) const
{
	return (UsageFlags & (1u << Usage)) != 0;
}

void UMaterialInstance::SetUsageByFlag(EMaterialUsage Usage, bool NewValue)
{
	BasePropertyOverrides.bOverride_UsageFlags |= 1u << Usage;

	if (NewValue)
	{
		BasePropertyOverrides.UsageFlags |= 1u << Usage;
		UsageFlags |= 1u << Usage;
	}
	else
	{
		BasePropertyOverrides.UsageFlags &= ~(1u << Usage);
		UsageFlags &= ~(1u << Usage);
	}
}

bool UMaterialInstance::SetMaterialUsage(EMaterialUsage Usage)
{
	UMaterial* Material = GetMaterial();
	if (Material == nullptr)
	{
		return false;
	}

	// Material usage is only relevant for materials that can be applied onto a mesh / use with different vertex factories.
	const EMaterialDomain MaterialDomain = Material->MaterialDomain;
	if (MaterialDomain != MD_Surface && MaterialDomain != MD_DeferredDecal && MaterialDomain != MD_Volume)
	{
		return false;
	}

	// Check that the material has been flagged for use with the given usage flag.
	if (!GetUsageByFlag(Usage))
	{
		// For materials which do not have their UsageFlags set the DefaultMaterial<type> should be used in game
		// Leaving this GIsEditor ensures that in game on PC will not look different than on the Consoles as we will not be compiling shaders on the fly
		// Using FApp::IsGame is not enough, during UWorld::SendAllEndOfFrameUpdates() it returns false even it PIE is running.
		// Ideally, FApp::IsGame should be revisited, but to avoid causing regressions, we also check IsPlayingSessionInEditor.
		bool bIsGame = FApp::IsGame();
#if WITH_EDITOR
		{
			IEditorEngineProvider* EditorEngine = GetEditorEngineProvider();
			bIsGame = bIsGame || (EditorEngine && EditorEngine->IsPlayingSessionInEditor());
		}
#endif
		// Usage flag overrides are not allowed below a final ancestor, so the flag goes on the outermost final ancestor and
		// this instance inherits it. A final instance with no final above it sets its own. A cooked final ancestor, in a
		// cooked editor, can't be saved with the flag, so the instance takes the missing flag path as it would in game.
		UMaterialInstance* UsageTarget = const_cast<UMaterialInstance*>(GetStaticParameterSource());
		const bool bCanSetUsageOnTarget = UsageTarget == this || !UsageTarget->GetPackage()->HasAnyPackageFlags(PKG_Cooked);

		if (GIsEditor && !bIsGame && Material->bAutomaticallySetUsageInEditor && bCanSetUsageOnTarget)
		{
			check(IsInGameThread());
			//Do not warn the user during automation testing
			if (!GIsAutomationTesting)
			{
				UE_LOGF(LogMaterial, Display, "Material %ls needed to set usage flag %ls", *GetPathName(), *GetUsageName(Usage));
			}

			// Open a material update context so this material can be modified safely.
			{
				FMaterialUpdateContext UpdateContext(
					// We need to sync with the rendering thread but don't reregister components
					// because SetMaterialUsage may be called during registration!
					FMaterialUpdateContext::EOptions::SyncWithRenderingThread
				);
				UpdateContext.AddMaterialInstance(UsageTarget);

				// If the flag is missing in the editor, set it, and recompile shaders.
				UsageTarget->SetUsageByFlag(Usage, true);

				// Compile and force the Id to be regenerated, since we changed the material in a way that changes compilation
				UsageTarget->CacheResourceShadersForRendering(EMaterialShaderPrecompileMode::None);
			}

			// Mark the package dirty so that hopefully it will be saved with the new usage flag.
			UsageTarget->MarkPackageDirty();

#if WITH_EDITOR
			// Rebuild any open material instance editors.
			if (FMaterialEditorBridge::RebuildMaterialInstanceEditors)
			{
				FMaterialEditorBridge::RebuildMaterialInstanceEditors(GetMaterial());
			}
#endif
		}
		else
		{
			const uint32 UsageFlagBit = (1u << Usage);
			if ((UsageFlagWarnings & UsageFlagBit) == 0)
			{
				UE_LOGF(LogMaterial, Warning, "Material %ls missing usage flag %ls! Default Material will be used in game.", *GetPathName(), *GetUsageName(Usage));

				if (!bCanSetUsageOnTarget)
				{
					UE_LOGF(LogMaterial, Warning, "     Its usage flags come from final '%ls', which is cooked and can't be changed.", *UsageTarget->GetPathName());
				}
				else if (Material->bAutomaticallySetUsageInEditor)
				{
					UE_LOGF(LogMaterial, Warning, "     The material instance will recompile every editor launch until resaved.");
				}

				UsageFlagWarnings |= UsageFlagBit;
			}

			// Return failure if the flag is missing in game, since compiling shaders in game is not supported on some platforms.
			return false;
		}
	}
	return true;
}

void UMaterialInstance::GetDependencies(TSet<UMaterialInterface*>& Dependencies)
{
	if (GetReentrantFlag())
	{
		return;
	}

	Dependencies.Add(this);
	
	if (Parent)
	{
		FMICReentranceGuard	Guard(this);
		Parent->GetDependencies(Dependencies);
	}
}

bool UMaterialInstance::IsDependent(UMaterialInterface* TestDependency)
{
	if(TestDependency == this)
	{
		return true;
	}
	else if(Parent)
	{
		if(GetReentrantFlag())
		{
			return true;
		}

		FMICReentranceGuard	Guard(this);
		return Parent->IsDependent(TestDependency);
	}
	else
	{
		return false;
	}
}

bool UMaterialInstance::IsDependent_Concurrent(UMaterialInterface* TestDependency, TMicRecursionGuard RecursionGuard)
{
	if (TestDependency == this)
	{
		return true;
	}
	else if (Parent)
	{
		if (RecursionGuard.Contains(this))
		{
			return true;
		}

		RecursionGuard.Set(this);
		return Parent->IsDependent_Concurrent(TestDependency, RecursionGuard);
	}
	else
	{
		return false;
	}
}

// Deprecated in 5.7
void UMaterialInstanceDynamic::CopyScalarAndVectorParameters(const UMaterialInterface& SourceMaterialToCopyFrom, ERHIFeatureLevel::Type FeatureLevel)
{
	return CopyScalarAndVectorParameters(SourceMaterialToCopyFrom, GetFeatureLevelShaderPlatform_Checked(FeatureLevel));
}

void UMaterialInstanceDynamic::CopyScalarAndVectorParameters(const UMaterialInterface& SourceMaterialToCopyFrom, EShaderPlatform ShaderPlatform)
{
	check(IsInGameThread());

	FinishPendingShaderMaps();

	// We get the parameter list form the input material, this might be different from the base material
	// because static (bool) parameters can cause some parameters to be hidden
	FMaterialResource* MaterialResource = GetMaterialResource(ShaderPlatform);

	if (MaterialResource)
	{
		// first, clear out all the parameter values
		ClearParameterValuesInternal(EMaterialInstanceClearParameterFlag::Numeric);

		TArrayView<const FMaterialNumericParameterInfo> Array = MaterialResource->GetUniformNumericParameterExpressions();
		for (int32 i = 0, Count = Array.Num(); i < Count; ++i)
		{
			const FMaterialNumericParameterInfo& Parameter = Array[i];

			const UMaterialInterface* CheckMaterial = &SourceMaterialToCopyFrom;
			FMaterialParameterMetadata ParameterValue;
			bool bFoundValue = false;
			while (CheckMaterial)
			{
				const UMaterialInstance* CheckMaterialInstance = Cast<UMaterialInstance>(CheckMaterial);
				if (CheckMaterialInstance)
				{
					if (CheckMaterialInstance->GetParameterOverrideValue(Parameter.ParameterType, Parameter.ParameterInfo, ParameterValue))
					{
						bFoundValue = true;
						break;
					}
					CheckMaterial = CheckMaterialInstance->Parent;
				}
				else
				{
					break;
				}
			}

			if (!bFoundValue)
			{
				const UE::Shader::FValue DefaultValue = MaterialResource->GetUniforms().GetDefaultParameterValue(Parameter.ParameterType, Parameter.DefaultValueOffset);
				ParameterValue.Value = FMaterialParameterValue(Parameter.ParameterType, DefaultValue);
			}

			AddParameterValueInternal(FMaterialParameterInfo(Parameter.ParameterInfo), ParameterValue);
		}

		InitResourcesAfterOverrideCopy();
	}
}

void UMaterialInstanceDynamic::SetNaniteOverride(UMaterialInterface* InMaterial)
{
	NaniteOverrideMaterial.SetOverrideMaterial(InMaterial, true);
}

float UMaterialInstanceDynamic::GetOpacityMaskClipValue() const
{
	return Parent ? Parent->GetOpacityMaskClipValue() : 0.0f;
}

bool UMaterialInstanceDynamic::GetCastDynamicShadowAsMasked() const
{
	return Parent ? Parent->GetCastDynamicShadowAsMasked() : false;
}

EBlendMode UMaterialInstanceDynamic::GetBlendMode() const
{
	return Parent ? Parent->GetBlendMode() : BLEND_Opaque;
}

bool UMaterialInstanceDynamic::IsTwoSided() const
{
	return Parent ? Parent->IsTwoSided() : false;
}

bool UMaterialInstanceDynamic::IsThinSurface() const
{
	return Parent ? Parent->IsThinSurface() : false;
}

bool UMaterialInstanceDynamic::IsTranslucencyWritingVelocity() const
{
	return Parent ? Parent->IsTranslucencyWritingVelocity() : false;
}

bool UMaterialInstanceDynamic::IsDitheredLODTransition() const
{
	return Parent ? Parent->IsDitheredLODTransition() : false;
}

bool UMaterialInstanceDynamic::IsMasked() const
{
	return Parent ? Parent->IsMasked() : false;
}

uint32 UMaterialInstanceDynamic::GetUsageFlags() const
{
	return Parent ? Parent->GetUsageFlags() : 0;
}

bool UMaterialInstanceDynamic::GetUsageByFlag(EMaterialUsage Usage) const
{
	return Parent ? Parent->GetUsageByFlag(Usage) : false;
}

bool UMaterialInstanceDynamic::SetMaterialUsage(EMaterialUsage Usage)
{
	return Parent ? Parent->SetMaterialUsage(Usage) : false;
}

FDisplacementScaling UMaterialInstanceDynamic::GetDisplacementScaling() const
{
	return Parent ? Parent->GetDisplacementScaling() : FDisplacementScaling();
}

bool UMaterialInstanceDynamic::IsDisplacementFadeEnabled() const
{
	return Parent ? Parent->IsDisplacementFadeEnabled() : false;
}

FDisplacementFadeRange UMaterialInstanceDynamic::GetDisplacementFadeRange() const
{
	return Parent ? Parent->GetDisplacementFadeRange() : FDisplacementFadeRange();
}

float UMaterialInstanceDynamic::GetMaxWorldPositionOffsetDisplacement() const
{
	return Parent ? Parent->GetMaxWorldPositionOffsetDisplacement() : 0.0f;
}

bool UMaterialInstanceDynamic::HasPixelAnimation() const
{
	return Parent ? Parent->HasPixelAnimation() : false;
}

FMaterialShadingModelField UMaterialInstanceDynamic::GetShadingModels() const
{
	return Parent ? Parent->GetShadingModels() : MSM_DefaultLit;
}

ETranslucencyLightingMode UMaterialInstanceDynamic::GetTranslucencyLightingMode() const
{
	return Parent ? Parent->GetTranslucencyLightingMode() : TLM_VolumetricNonDirectional;
}

bool UMaterialInstanceDynamic::IsShadingModelFromMaterialExpression() const
{
	return Parent ? Parent->IsShadingModelFromMaterialExpression() : false;
}

void UMaterialInstance::CopyMaterialInstanceParameters(UMaterialInterface* Source)
{
	LLM_SCOPE(ELLMTag::MaterialInstance);
	SCOPE_CYCLE_COUNTER(STAT_MaterialInstance_CopyMatInstParams);

	if ((Source != nullptr) && (Source != this))
	{
		// First, clear out all the parameter values
		ClearParameterValuesInternal();

		//setup some arrays to use
		TArray<FMaterialParameterInfo> OutParameterInfo;
		TArray<FGuid> Guids;

		for (int32 ParameterTypeIndex = 0; ParameterTypeIndex < NumMaterialParameterTypes; ++ParameterTypeIndex)
		{
			const EMaterialParameterType ParameterType = (EMaterialParameterType)ParameterTypeIndex;
			if (!IsStaticMaterialParameter(ParameterType))
			{
				GetAllParameterInfoOfType(ParameterType, OutParameterInfo, Guids);
				ReserveParameterValuesInternal(ParameterType, OutParameterInfo.Num());
				for (const FMaterialParameterInfo& ParameterInfo : OutParameterInfo)
				{
					FMaterialParameterMetadata SourceValue;
					if (Source->GetParameterValue(ParameterType, ParameterInfo, SourceValue))
					{
						AddParameterValueInternal(ParameterInfo, SourceValue, EMaterialSetParameterValueFlags::SetCurveAtlas);
					}
				}
			}
		}
		
		InitResourcesAfterOverrideCopy();

#if WITH_EDITOR
		FObjectCacheEventSink::NotifyMaterialChanged_Concurrent(this);
#endif
	}
}

FMaterialResource* UMaterialInstance::GetMaterialResource(EShaderPlatform InShaderPlatform, EMaterialQualityLevel::Type QualityLevel)
{
	if (bHasStaticPermutationResource)
	{
		if (QualityLevel == EMaterialQualityLevel::Num)
		{
			QualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;
		}
		return FindMaterialResource(StaticPermutationMaterialResources, InShaderPlatform, QualityLevel, true);
	}

	//there was no static permutation resource
	return Parent ? Parent->GetMaterialResource(InShaderPlatform, QualityLevel) : nullptr;
}

bool UMaterialInstance::HasVertexInterpolator() const
{
	return Parent ? Parent->HasVertexInterpolator() : false;
}

bool UMaterialInstance::HasCustomizedUVs() const
{
	return Parent ? Parent->HasCustomizedUVs() : false;
}

bool UMaterialInstance::WritesToRuntimeVirtualTexture() const
{
	return Parent ? Parent->WritesToRuntimeVirtualTexture() : false;
}

bool UMaterialInstance::HasMeshPaintTexture() const
{
	return Parent ? Parent->HasMeshPaintTexture() : false;
}

bool UMaterialInstance::HasCustomPrimitiveData() const
{
	return Parent ? Parent->HasCustomPrimitiveData() : false;
}

const FMaterialResource* UMaterialInstance::GetMaterialResource(EShaderPlatform InShaderPlatform, EMaterialQualityLevel::Type QualityLevel) const
{
	return const_cast<UMaterialInstance*>(this)->GetMaterialResource(InShaderPlatform, QualityLevel);
}

FMaterialRenderProxy* UMaterialInstance::GetRenderProxy() const
{
	return ResolveRenderProxy(/*bIncludeReleasedRenderThreadProxies*/ false);
}

FMaterialRenderProxy* UMaterialInstance::ResolveRenderProxy(bool bIncludeReleasedRenderThreadProxies) const
{
	// BeginDestroy's render command marks the proxy for garbage collection as it releases it; untracked fetches fall back to the parent chain from
	// there instead of binding the released proxy.
	auto GetBindableRenderThreadRenderProxy = [bIncludeReleasedRenderThreadProxies](const UMaterialInstance* Instance) -> FMaterialInstanceRenderProxy*
	{
		FMaterialInstanceRenderProxy* Proxy = Instance->RenderThreadRenderProxy;
		return Proxy && (bIncludeReleasedRenderThreadProxies || !Proxy->IsMarkedForGarbageCollection()) ? Proxy : nullptr;
	};

	const UE::MaterialInstance::FRenderProxyDependencyContext& DependencyContext = UE::MaterialInstance::GetRenderProxyDependencyContext();
	const bool bScoped = DependencyContext.ConstructingComponent || DependencyContext.BakingScene || DependencyContext.bForceMaterialize;
	const bool bGameSide = bScoped || IsInGameThread() || IsInParallelGameThread() || IsInAsyncLoadingThread();
	if (bGameSide)
	{
		if (FMaterialInstanceRenderProxy* Proxy = GetInstanceRenderProxy())
		{
			return Proxy;
		}
	}
	else
	{
		// Untracked render-side fetches (skeletal meshes, ray tracing, Slate) bind without evaluating uniform expressions, so they read only the
		// render-thread-owned copy and never take the mutex a game-thread transaction may hold.
		if (FMaterialInstanceRenderProxy* Proxy = GetBindableRenderThreadRenderProxy(this))
		{
			return Proxy;
		}
	}

	// A baking scope means the returned pointer will be cached: register each proxy-less link so materialization can refresh exactly the affected state.
	UPrimitiveComponent* DependentComponent = nullptr;
	bool bForceMaterialize = DependencyContext.bForceMaterialize;
	if (DependencyContext.ConstructingComponent)
	{
		// Registration needs the mutable component for the later MarkRenderStateDirty.
		DependentComponent = const_cast<UPrimitiveComponent*>(DependencyContext.ConstructingComponent->GetUObject<UPrimitiveComponent>());
		if (!DependentComponent)
		{
			// Untrackable non-UObject primitive (FastGeo): materialize instead of handing out a fallback that could go stale.
			bForceMaterialize = true;
		}
	}
	if (bForceMaterialize)
	{
		const_cast<UMaterialInstance*>(this)->InitializeRenderProxy(ERenderProxyInitMode::Immediate);
		if (FMaterialRenderProxy* Proxy = GetInstanceRenderProxy())
		{
			return Proxy;
		}
		// CDO or a never-rendering process: fall through to the untracked fallback walk.
	}
	const bool bTrackDependents = DependentComponent || DependencyContext.BakingScene;

#if UE_TEST_MATERIAL_PROXY_ELISION
	if (!bTrackDependents)
	{
		// Lets FScene::AddPrimitive flag an owner-constructed scene proxy that baked this fallback during its construction.
		++GetMutableUntrackedFallbackRenderProxyFetchCount();
	}
#endif

	// Only tracked hand-outs raise the flags, so per-frame dynamic fetches skip the BeginDestroy purge and the reparent flush. Raised under the
	// instance mutex and released before the registration re-reads the proxy under the dependents lock (see MaterialRenderProxyDependencies.h).
	auto RegisterDependent = [&DependencyContext, DependentComponent](const UMaterialInstance* ProxylessInstance)
	{
		{
			UE::TUniqueLock Lock(ProxylessInstance->RenderProxyMutex);
			ProxylessInstance->bProvidedFallbackRenderProxy = true;
			if (DependencyContext.BakingScene)
			{
				ProxylessInstance->bRegisteredSceneFallbackDependency = true;
			}
		}
		RegisterFallbackProxyDependent(DependencyContext, DependentComponent, ProxylessInstance);
	};

	if (bTrackDependents)
	{
		RegisterDependent(this);
	}

	// A MID parent is never wired as a proxy parent (GetSafeRenderProxyParent substitutes the default material), so render the default material
	// here too or materialization would visibly flip the surface. Registered above like any other fallback so a later reparent refreshes the bakes.
	if (Parent && Parent->IsA<UMaterialInstanceDynamic>())
	{
		return UMaterial::GetDefaultMaterial(MD_Surface)->GetRenderProxy();
	}

	// Iterative, depth-capped: reachable from the render thread, so a cyclic parent chain must degrade to the default material, not overflow.
	const UMaterialInterface* Ancestor = Parent;
	for (int32 Depth = 0; Ancestor && Depth < UE::MaterialInstance::MaxParentChainDepth; ++Depth)
	{
		const UMaterialInstance* AncestorInstance = Cast<const UMaterialInstance>(Ancestor);
		if (!AncestorInstance)
		{
			return Ancestor->GetRenderProxy();
		}
		// Untracked render-side callers stay on the render-thread-owned copies for the same reason as above.
		if (FMaterialRenderProxy* AncestorProxy = bGameSide ? AncestorInstance->GetInstanceRenderProxy() : GetBindableRenderThreadRenderProxy(AncestorInstance))
		{
			return AncestorProxy;
		}
		if (bTrackDependents)
		{
			RegisterDependent(AncestorInstance);
		}
		Ancestor = AncestorInstance->Parent;
	}

	return UMaterial::GetDefaultMaterial(MD_Surface)->GetRenderProxy();
}

UPhysicalMaterial* UMaterialInstance::GetPhysicalMaterial() const
{
	if(GetReentrantFlag())
	{
		return UMaterial::GetDefaultMaterial(MD_Surface)->GetPhysicalMaterial();
	}

	FMICReentranceGuard	Guard(const_cast<UMaterialInstance*>(this));  // should not need this to determine loop

	if (bOverridePhysMaterial)
	{
		if (PhysMaterial)
		{
			return PhysMaterial;
		}
		else
		{
			UPhysicalMaterial* DefaultPhysMaterial = GEngine->GetDefaultPhysMaterial();
			check(DefaultPhysMaterial != nullptr);
			return DefaultPhysMaterial;
		}
	}
	else if (Parent)
	{
		// If no physical material has been associated with this instance, simply use the parent's physical material.
		return Parent->GetPhysicalMaterial();
	}
	else
	{
		// no material specified and no parent, fall back to default physical material
		UPhysicalMaterial* DefaultPhysMaterial = GEngine->GetDefaultPhysMaterial();
		check(DefaultPhysMaterial != nullptr);
		return DefaultPhysMaterial;
	}
}

UPhysicalMaterialMask* UMaterialInstance::GetPhysicalMaterialMask() const
{
	return nullptr;
}

UPhysicalMaterial* UMaterialInstance::GetPhysicalMaterialFromMap(int32 Index) const
{
	if (Index < 0 || Index >= EPhysicalMaterialMaskColor::MAX)
	{
		return nullptr;
	}
	return PhysicalMaterialMap[Index];
}

UMaterialInterface* UMaterialInstance::GetNaniteOverride(TMicRecursionGuard RecursionGuard) const
{
	if (NaniteOverrideMaterial.bEnableOverride)
	{
		return NaniteOverrideMaterial.GetOverrideMaterial();
	}
	else if (Parent && !RecursionGuard.Contains(this))
	{
		RecursionGuard.Set(this);
		return Parent->GetNaniteOverride(RecursionGuard);
	}
	else
	{
		return nullptr;
	}
}

#if WITH_EDITORONLY_DATA

void UMaterialInstance::SetStaticSwitchParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, bool Value)
{
	check(GIsEditor || IsRunningCommandlet());

	// A final ancestor does not allow this override. Refused here, like the editor's rows, so no reader sees it before the next permutation update drops it.
	if (!bIsStaticMeshUsagePreview && FindFinalAncestor())
	{
		return;
	}

#if WITH_EDITOR
	// Changes the shader map ids of this instance and of the instances inheriting from it, see FMaterialAsyncCacheTracker::CancelForEdit.
	FMaterialAsyncCacheTracker::Get().CancelForEdit(*this);
#endif

	UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData();
	check(EditorOnly);

	for (FStaticSwitchParameter& StaticSwitches : StaticParametersRuntime.StaticSwitchParameters)
	{
		if (StaticSwitches.ParameterInfo == ParameterInfo)
		{
			StaticSwitches.bOverride = true;
			StaticSwitches.Value = Value;
			return;
		}
	}

	new(StaticParametersRuntime.StaticSwitchParameters) FStaticSwitchParameter(ParameterInfo, Value, true, FGuid());
}

void UMaterialInstance::SetStaticComponentMaskParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, FStaticComponentMaskValue Value)
{
	check(GIsEditor || IsRunningCommandlet());

	// A final ancestor does not allow this override. Refused here, like the editor's rows, so no reader sees it before the next permutation update drops it.
	if (!bIsStaticMeshUsagePreview && FindFinalAncestor())
	{
		return;
	}

#if WITH_EDITOR
	// Changes the shader map ids of this instance and of the instances inheriting from it, see FMaterialAsyncCacheTracker::CancelForEdit.
	FMaterialAsyncCacheTracker::Get().CancelForEdit(*this);
#endif

	UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData();
	check(EditorOnly);

	for (FStaticComponentMaskParameter& Parameter : EditorOnly->StaticParameters.StaticComponentMaskParameters)
	{
		if (Parameter.ParameterInfo == ParameterInfo)
		{
			Parameter.bOverride = true;
			Parameter.R = Value.R;
			Parameter.G = Value.G;
			Parameter.B = Value.B;
			Parameter.A = Value.A;
			return;
		}
	}

	new(EditorOnly->StaticParameters.StaticComponentMaskParameters) FStaticComponentMaskParameter(ParameterInfo, Value.R, Value.G, Value.B, Value.A, true, FGuid());
}

void UMaterialInterface::GetStaticParameterValues(FStaticParameterSet& OutStaticParameters)
{
	check(IsInGameThread());

	if ((AllowCachingStaticParameterValuesCounter > 0) && CachedStaticParameterValues.IsSet())
	{
		OutStaticParameters = CachedStaticParameterValues.GetValue();
		return;
	}

	TMap<FMaterialParameterInfo, FMaterialParameterMetadata> ParameterValues;
	for (int32 ParameterTypeIndex = 0; ParameterTypeIndex < NumMaterialParameterTypes; ++ParameterTypeIndex)
	{
		const EMaterialParameterType ParameterType = (EMaterialParameterType)ParameterTypeIndex;
		if (IsStaticMaterialParameter(ParameterType))
		{
			ParameterValues.Reset();
			GetAllParametersOfType(ParameterType, ParameterValues);
			OutStaticParameters.AddParametersOfType(ParameterType, ParameterValues);
		}
	}

	if(UMaterialInstance* MaterialInstance = Cast<UMaterialInstance>(this))
	{
		if (UMaterialInstanceEditorOnlyData* EditorOnly = MaterialInstance->GetEditorOnlyData())
		{
			OutStaticParameters.EditorOnly.TerrainLayerWeightParameters = EditorOnly->StaticParameters.TerrainLayerWeightParameters;
		}
	}

	FMaterialLayersFunctions MaterialLayers;
	OutStaticParameters.bHasMaterialLayers = GetMaterialLayers(MaterialLayers);
	if (OutStaticParameters.bHasMaterialLayers)
	{
		OutStaticParameters.MaterialLayers = MoveTemp(MaterialLayers.GetRuntime());
		OutStaticParameters.EditorOnly.MaterialLayers = MoveTemp(MaterialLayers.EditorOnly);
	}

	OutStaticParameters.Validate();

	if (AllowCachingStaticParameterValuesCounter > 0)
	{
		CachedStaticParameterValues = OutStaticParameters;
	}
}
#endif // WITH_EDITORONLY_DATA

void UMaterialInstance::GetAllParametersOfType(EMaterialParameterType Type, TMap<FMaterialParameterInfo, FMaterialParameterMetadata>& OutParameters) const
{
	FMaterialInheritanceChain InstanceChain;
	GetMaterialInheritanceChain(InstanceChain);

	OutParameters.Reset();
	InstanceChain.GetCachedExpressionData().GetAllParametersOfType(Type, OutParameters);

	TArray<int32, TInlineAllocator<16>> LayerIndexRemap;
	LayerIndexRemap.Empty(GetCachedInstanceData().ParentLayerIndexRemap.Num());
	for (int32 LayerIndex = 0; LayerIndex < GetCachedInstanceData().ParentLayerIndexRemap.Num(); ++LayerIndex)
	{
		LayerIndexRemap.Add(LayerIndex);
	}

	// We walk the inheritance hierarchy backwards to the root, so we keep track of overrides that are set, to avoid setting them again from less-derived instances
	// Alternately could walk the hierarchy starting from the root, but then we'd need an alternate way to track layer index remapping
	TSet<FMaterialParameterInfo, DefaultKeyFuncs<FMaterialParameterInfo>, TInlineSetAllocator<32>> OverridenParameters;

	for (int32 Index = 0; Index < InstanceChain.MaterialInstances.Num(); ++Index)
	{
		const UMaterialInstance* Instance = InstanceChain.MaterialInstances[Index];
		const bool bSetOverride = (Index == 0); // Only set the override flag for parameters overriden by the current material (always at slot0)
		switch (Type)
		{
		case EMaterialParameterType::Scalar: GameThread_ApplyParameterOverrides(Instance->ScalarParameterValues, LayerIndexRemap, bSetOverride, OverridenParameters, OutParameters); break;
		case EMaterialParameterType::Vector: GameThread_ApplyParameterOverrides(Instance->VectorParameterValues, LayerIndexRemap, bSetOverride, OverridenParameters, OutParameters); break;
		case EMaterialParameterType::DoubleVector: GameThread_ApplyParameterOverrides(Instance->DoubleVectorParameterValues, LayerIndexRemap, bSetOverride, OverridenParameters, OutParameters); break;
		case EMaterialParameterType::Texture: GameThread_ApplyParameterOverrides(Instance->TextureParameterValues, LayerIndexRemap, bSetOverride, OverridenParameters, OutParameters); break;
		case EMaterialParameterType::TextureCollection: GameThread_ApplyParameterOverrides(Instance->TextureCollectionParameterValues, LayerIndexRemap, bSetOverride, OverridenParameters, OutParameters); break;
		case EMaterialParameterType::RuntimeVirtualTexture: GameThread_ApplyParameterOverrides(Instance->RuntimeVirtualTextureParameterValues, LayerIndexRemap, bSetOverride, OverridenParameters, OutParameters); break;
		case EMaterialParameterType::SparseVolumeTexture: GameThread_ApplyParameterOverrides(Instance->SparseVolumeTextureParameterValues, LayerIndexRemap, bSetOverride, OverridenParameters, OutParameters); break;
		case EMaterialParameterType::Font: GameThread_ApplyParameterOverrides(Instance->FontParameterValues, LayerIndexRemap, bSetOverride, OverridenParameters, OutParameters); break;
		case EMaterialParameterType::StaticSwitch: GameThread_ApplyParameterOverrides(Instance->StaticParametersRuntime.StaticSwitchParameters, LayerIndexRemap, bSetOverride, OverridenParameters, OutParameters); break;
		case EMaterialParameterType::ParameterCollection: GameThread_ApplyParameterOverrides(Instance->ParameterCollectionParameterValues, LayerIndexRemap, bSetOverride, OverridenParameters, OutParameters); break;
		case EMaterialParameterType::ToonProfile: GameThread_ApplyParameterOverrides(Instance->ToonProfileParameterValues, LayerIndexRemap, bSetOverride, OverridenParameters, OutParameters); break;
		case EMaterialParameterType::MaterialCacheField: GameThread_ApplyParameterOverrides(Instance->MaterialCacheFieldParameterValues, LayerIndexRemap, bSetOverride, OverridenParameters, OutParameters); break;
#if WITH_EDITORONLY_DATA
		case EMaterialParameterType::StaticComponentMask:
			GameThread_ApplyParameterOverrides(Instance->GetEditorOnlyData()->StaticParameters.StaticComponentMaskParameters, LayerIndexRemap, bSetOverride, OverridenParameters, OutParameters);
			break;
#endif // WITH_EDITORONLY_DATA
		default: checkNoEntry();
		}

		if (Index + 1 < InstanceChain.MaterialInstances.Num())
		{
			const UMaterialInstance* ParentInstance = InstanceChain.MaterialInstances[Index + 1];
			RemapLayersForParent(LayerIndexRemap, ParentInstance->GetCachedInstanceData().ParentLayerIndexRemap.Num(), Instance->GetCachedInstanceData().ParentLayerIndexRemap);
		}
	}
}

#if WITH_EDITORONLY_DATA
bool UMaterialInstance::IterateDependentFunctions(TFunctionRef<bool(UMaterialFunctionInterface*)> Predicate) const
{
	// Important that local function references are listed first so that traversing for a parameter
	// value we always hit the highest material in the hierarchy that can give us a valid value
	if (StaticParametersRuntime.bHasMaterialLayers)
	{
		for (UMaterialFunctionInterface* Layer : StaticParametersRuntime.MaterialLayers.Layers)
		{
			if (Layer)
			{
				if (!Layer->IterateDependentFunctions(Predicate))
				{
					return false;
				}
				if (!Predicate(Layer))
				{
					return false;
				}
			}
		}

		for (UMaterialFunctionInterface* Blend : StaticParametersRuntime.MaterialLayers.Blends)
		{
			if (Blend)
			{
				if (!Blend->IterateDependentFunctions(Predicate))
				{
					return false;
				}
				if (!Predicate(Blend))
				{
					return false;
				}
			}
		}
	}

	return Parent ? Parent->IterateDependentFunctions(Predicate) : true;
}

void UMaterialInstance::GetDependentFunctions(TArray<UMaterialFunctionInterface*>& DependentFunctions) const
{
	IterateDependentFunctions([&DependentFunctions](UMaterialFunctionInterface* MaterialFunction) -> bool
		{
			DependentFunctions.AddUnique(MaterialFunction);
			return true;
		});
}
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
/**
 * Cancels the caches of Resources still pending after PostLoad, before the inputs they were begun with change. They are superseded,
 * or unused once the instance has no static permutation, and finishing them would translate the new inputs under their old id.
 */
static void CancelPendingStaticPermutationCaches(TConstArrayView<FMaterialResource*> Resources)
{
	for (FMaterialResource* Resource : Resources)
	{
		if (Resource)
		{
			Resource->CancelSupersededPendingCache();
		}
	}
}

void UMaterialInstance::ForceRecompileForRendering(EMaterialShaderPrecompileMode CompileMode)
{
	FMaterialAsyncCacheTracker::FResourceCacheScope ResourceCacheScope(*this);
	FMaterialAsyncCacheTracker::Get().PrepareForResourceCache(*this);
	CancelPendingStaticPermutationCaches(StaticPermutationMaterialResources);
	UpdateCachedData();
	CacheResourceShadersForRendering(CompileMode);
}
#endif // WITH_EDITOR

void UMaterialInstance::InitStaticPermutation(EMaterialShaderPrecompileMode PrecompileMode)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UMaterialInstance::InitStaticPermutation);

#if WITH_EDITOR
	FMaterialAsyncCacheTracker::FResourceCacheScope ResourceCacheScope(*this);
	FMaterialAsyncCacheTracker::Get().PrepareForResourceCache(*this);
	// bHasStaticPermutationResource can turn off below, in which case no new cache supersedes the pending ones.
	CancelPendingStaticPermutationCaches(StaticPermutationMaterialResources);

	// The permutation state below is derived from the stored overrides, so the final rule must hold on them whatever path wrote them
	EnforceFinal();
#endif

	UpdateOverridableBaseProperties();

#if WITH_EDITORONLY_DATA
	if (!GetPackage()->HasAnyPackageFlags(PKG_FilterEditorOnly))
	{
		bHasStaticPermutationResource = Parent && (HasStaticParameters() || HasOverridenBaseProperties());
		ValidateStaticPermutationAllowed();
	}
#else
	// Discard the MI's cooked shadermap - it was compiled against a parent that is no longer available, so its uniform buffer layout is incompatible with WorldGridMaterial's shaders.
	// Even though we already set BlendMode to BLEND_Opaque, GetMaterialResource() would still serve up the MIC's own StaticPermutationMaterialResources (compiled against the missing parent) 
	// while the render proxy uses WorldGridMaterial's uniform buffers.
	// This produces at draw-time a 'FOpaqueBasePassUniformParameters vs TranslucentBasePass' check failure because the two were compiled against different parents. 
	// Clearing the flag makes GetMaterialResource() delegate entirely to Parent (WorldGridMaterial), so shadermap and uniform buffers come from the same source and stay consistent.
	if (!Parent && bHasStaticPermutationResource)
	{
		UE_LOGF(LogMaterial, Error, "MaterialInstance [%ls] clearing bHasStaticPermutationResource to avoid shadermap/blendmode mismatch with default material.", *GetName());
		bHasStaticPermutationResource = false;
	}
#endif // WITH_EDITORONLY_DATA

	FMaterialResourceDeferredDeletionArray ResourcesToFree;

	if ( FApp::CanEverRender() ) 
	{
		// Cache shaders for the current platform to be used for rendering
		CacheResourceShadersForRendering(PrecompileMode, ResourcesToFree);
	}

	FMaterial::DeferredDeleteArray(ResourcesToFree);
}

EBlendMode ConvertLegacyBlendMode(EBlendMode InBlendMode, FMaterialShadingModelField InShadingModels);

static void SanitizeBlendMode(TEnumAsByte<EBlendMode>& InBlendMode)
{
	if (InBlendMode == BLEND_TranslucentColoredTransmittance)
	{
		InBlendMode = BLEND_Translucent;
	}
}

void UMaterialInstance::UpdateOverridableBaseProperties()
{
	//Parents base property overrides have to be cached by now.
	//This should be done on PostLoad()
	//Or via an FMaterialUpdateContext when editing.

	if (!Parent)
	{
		OpacityMaskClipValue = 0.0f;
		BlendMode = BLEND_Opaque;
		ShadingModels = MSM_DefaultLit;
		TranslucencyLightingMode = TLM_VolumetricNonDirectional;
		TwoSided = 0;
		bIsThinSurface = false;
		DitheredLODTransition = 0;
		bIsShadingModelFromMaterialExpression = 0;
		bOutputTranslucentVelocity = false;
		bHasPixelAnimation = false;
		bEnableTessellation = false;
		DisplacementScaling = FDisplacementScaling();
		bEnableDisplacementFade = false;
		DisplacementFadeRange = FDisplacementFadeRange();
		MaxWorldPositionOffsetDisplacement = 0.0f;
		bCompatibleWithLumenCardSharing = false;
		UsageFlags = 0;
		return;
	}

	if (BasePropertyOverrides.bOverride_OpacityMaskClipValue)
	{
		OpacityMaskClipValue = BasePropertyOverrides.OpacityMaskClipValue;
	}
	else
	{
		OpacityMaskClipValue = Parent->GetOpacityMaskClipValue();
		BasePropertyOverrides.OpacityMaskClipValue = OpacityMaskClipValue;
	}

	if ( BasePropertyOverrides.bOverride_CastDynamicShadowAsMasked )
	{
		bCastDynamicShadowAsMasked = BasePropertyOverrides.bCastDynamicShadowAsMasked;
	}
	else
	{
		bCastDynamicShadowAsMasked = Parent->GetCastDynamicShadowAsMasked();
		BasePropertyOverrides.bCastDynamicShadowAsMasked = bCastDynamicShadowAsMasked;
	}

	if(BasePropertyOverrides.bOverride_OutputTranslucentVelocity)
	{
		bOutputTranslucentVelocity = BasePropertyOverrides.bOutputTranslucentVelocity;
	}
	else
	{
		bOutputTranslucentVelocity = Parent->IsTranslucencyWritingVelocity();
		BasePropertyOverrides.bOutputTranslucentVelocity = bOutputTranslucentVelocity;
	}

	if (BasePropertyOverrides.bOverride_bHasPixelAnimation)
	{
		bHasPixelAnimation = BasePropertyOverrides.bHasPixelAnimation;
	}
	else
	{
		bHasPixelAnimation = Parent->HasPixelAnimation();
		BasePropertyOverrides.bHasPixelAnimation = bHasPixelAnimation;
	}

	if (BasePropertyOverrides.bOverride_bEnableTessellation)
	{
		bEnableTessellation = BasePropertyOverrides.bEnableTessellation;
	}
	else
	{
		bEnableTessellation = Parent->IsTessellationEnabled();
		BasePropertyOverrides.bEnableTessellation = bEnableTessellation;
	}

	if (BasePropertyOverrides.bOverride_ShadingModel)
	{
		if (BasePropertyOverrides.ShadingModel == MSM_FromMaterialExpression)
		{
			// Can't override using MSM_FromMaterialExpression, simply fall back to parent
			ShadingModels = Parent->GetShadingModels();
			bIsShadingModelFromMaterialExpression = Parent->IsShadingModelFromMaterialExpression();
		}
		else
		{
			// It's only possible to override using a single shading model
			ShadingModels = FMaterialShadingModelField(BasePropertyOverrides.ShadingModel);
			bIsShadingModelFromMaterialExpression = 0;
		}
	}
	else
	{
		ShadingModels = Parent->GetShadingModels();
		bIsShadingModelFromMaterialExpression = Parent->IsShadingModelFromMaterialExpression();

		if (bIsShadingModelFromMaterialExpression)
		{
			BasePropertyOverrides.ShadingModel = MSM_FromMaterialExpression; 
		}
		else
		{
			// When Substrate is enabled, there can be more than one shading model, e.g. Toon tagging Strat and other BSDFs.
			ensure(ShadingModels.CountShadingModels() == 1 || (Substrate::IsSubstrateEnabled() && ShadingModels.HasShadingModel(MSM_Strata)));
			BasePropertyOverrides.ShadingModel = ShadingModels.GetFirstShadingModel(); 
		}
	}

	if (Substrate::IsSubstrateEnabled())
	{
		BasePropertyOverrides.BlendMode = ConvertLegacyBlendMode(BasePropertyOverrides.BlendMode, ShadingModels);
		BlendMode = ConvertLegacyBlendMode(Parent->GetBlendMode(), ShadingModels);
	}
	else
	{
		SanitizeBlendMode(BlendMode);
		SanitizeBlendMode(BasePropertyOverrides.BlendMode);
	}

	if (BasePropertyOverrides.bOverride_BlendMode)
	{
		BlendMode = BasePropertyOverrides.BlendMode;
	}
	else
	{
		BlendMode = Parent->GetBlendMode();
		BasePropertyOverrides.BlendMode = BlendMode;
	}

	if (BasePropertyOverrides.bOverride_TranslucencyLightingMode)
	{
		TranslucencyLightingMode = BasePropertyOverrides.TranslucencyLightingMode;
	}
	else
	{
		TranslucencyLightingMode = Parent->GetTranslucencyLightingMode();
		BasePropertyOverrides.TranslucencyLightingMode = TranslucencyLightingMode;
	}

#if !WITH_EDITOR
	// Filter out ShadingModels field to a current platform settings
	FilterOutPlatformShadingModels(GMaxRHIShaderPlatform, ShadingModels);
#endif

	if (BasePropertyOverrides.bOverride_TwoSided)
	{
		TwoSided = BasePropertyOverrides.TwoSided != 0;
	}
	else
	{
		TwoSided = Parent->IsTwoSided();
		BasePropertyOverrides.TwoSided = TwoSided;
	}

	if (BasePropertyOverrides.bOverride_bIsThinSurface)
	{
		bIsThinSurface = BasePropertyOverrides.bIsThinSurface != 0;
	}
	else
	{
		bIsThinSurface = Parent->IsThinSurface();
		BasePropertyOverrides.bIsThinSurface = bIsThinSurface;
	}

	if (BasePropertyOverrides.bOverride_DitheredLODTransition)
	{
		DitheredLODTransition = BasePropertyOverrides.DitheredLODTransition != 0;
	}
	else
	{
		DitheredLODTransition = Parent->IsDitheredLODTransition();
		BasePropertyOverrides.DitheredLODTransition = DitheredLODTransition;
	}

	if (BasePropertyOverrides.bOverride_DisplacementScaling)
	{
		DisplacementScaling = BasePropertyOverrides.DisplacementScaling;
	}
	else
	{
		DisplacementScaling = Parent->GetDisplacementScaling();
		BasePropertyOverrides.DisplacementScaling = DisplacementScaling;
	}

	if (BasePropertyOverrides.bOverride_bEnableDisplacementFade)
	{
		bEnableDisplacementFade = BasePropertyOverrides.bEnableDisplacementFade;
	}
	else
	{
		bEnableDisplacementFade = Parent->IsDisplacementFadeEnabled();
		BasePropertyOverrides.bEnableDisplacementFade = bEnableDisplacementFade;
	}

	if (BasePropertyOverrides.bOverride_DisplacementFadeRange)
	{
		DisplacementFadeRange = BasePropertyOverrides.DisplacementFadeRange;
	}
	else
	{
		DisplacementFadeRange = Parent->GetDisplacementFadeRange();
		BasePropertyOverrides.DisplacementFadeRange = DisplacementFadeRange;
	}

	if (BasePropertyOverrides.bOverride_MaxWorldPositionOffsetDisplacement)
	{
		MaxWorldPositionOffsetDisplacement = BasePropertyOverrides.MaxWorldPositionOffsetDisplacement;
	}
	else
	{
		MaxWorldPositionOffsetDisplacement = Parent->GetMaxWorldPositionOffsetDisplacement();
		BasePropertyOverrides.MaxWorldPositionOffsetDisplacement = MaxWorldPositionOffsetDisplacement;
	}

	if (BasePropertyOverrides.bOverride_CompatibleWithLumenCardSharing)
	{
		bCompatibleWithLumenCardSharing = BasePropertyOverrides.bCompatibleWithLumenCardSharing;
	}
	else
	{
		bCompatibleWithLumenCardSharing = Parent->IsCompatibleWithLumenCardSharing();
		BasePropertyOverrides.bCompatibleWithLumenCardSharing = bCompatibleWithLumenCardSharing;
	}

	const uint32 ParentUsageFlags = Parent->GetUsageFlags();
	UsageFlags = ParentUsageFlags;
	// Add flags that are overriden and set.
	UsageFlags |= BasePropertyOverrides.bOverride_UsageFlags & BasePropertyOverrides.UsageFlags;
	// Remove flags that are overriden and unset.
	UsageFlags &= ~(BasePropertyOverrides.bOverride_UsageFlags & ~BasePropertyOverrides.UsageFlags);
	// Non overridden flags default to parent value.
	BasePropertyOverrides.UsageFlags |= ~BasePropertyOverrides.bOverride_UsageFlags & ParentUsageFlags;
	// Reset the warning flags.
	UsageFlagWarnings = 0;
}

void UMaterialInstance::GetAllShaderMaps(TArray<FMaterialShaderMap*>& OutShaderMaps)
{
	for (FMaterialResource* CurrentResource : StaticPermutationMaterialResources)
	{
		FMaterialShaderMap* ShaderMap = CurrentResource->GetGameThreadShaderMap();
		OutShaderMaps.Add(ShaderMap);
	}
}

FMaterialResource* UMaterialInstance::AllocatePermutationResource()
{
	return new FMaterialResource();
}

void UMaterialInstance::CacheResourceShadersForRendering(EMaterialShaderPrecompileMode PrecompileMode, FMaterialResourceDeferredDeletionArray& OutResourcesToFree)
{
	BeginCacheResourceShadersForRendering(PrecompileMode, OutResourcesToFree);
	FinishCacheResourceShadersForRendering();
}

void UMaterialInstance::BeginCacheResourceShadersForRendering(EMaterialShaderPrecompileMode PrecompileMode, FMaterialResourceDeferredDeletionArray& OutResourcesToFree)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UMaterialInstance::BeginCacheResourceShadersForRendering);
	check(IsInGameThread() || IsAsyncLoading());

#if WITH_EDITOR
	FMaterialAsyncCacheTracker::FResourceCacheScope ResourceCacheScope(*this);
	FMaterialAsyncCacheTracker::Get().PrepareForResourceCache(*this);
	FMaterialAsyncCacheTracker::Get().NotifyResourcesCached(*this);
#endif

	UpdateOverridableBaseProperties();

	if (bHasStaticPermutationResource && FApp::CanEverRender())
	{
		check(IsA(UMaterialInstanceConstant::StaticClass()));
		UMaterial* BaseMaterial = GetMaterial();

		uint32 FeatureLevelsToCompile = GetFeatureLevelsToCompileForRendering();
		const EMaterialQualityLevel::Type ActiveQualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;

		TArray<FMaterialResource*> ResourcesToCache;
		while (FeatureLevelsToCompile != 0)
		{
			const ERHIFeatureLevel::Type FeatureLevel = (ERHIFeatureLevel::Type)FBitSet::GetAndClearNextBit(FeatureLevelsToCompile);
			const EShaderPlatform ShaderPlatform = GShaderPlatformForFeatureLevel[FeatureLevel];

#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
			// Skip untargeted feature levels.
			if (AllowRuntimeFeatureLevelSwitch() && FeatureLevel != GetRuntimeSwitchedFeatureLevel())
			{
				continue;
			}
#endif

			// Only cache shaders for the quality level that will actually be used to render
			// In cooked build, there is no shader compilation but this is still needed to
			// register the loaded shadermap
			FMaterialResource* CurrentResource = FindOrCreateMaterialResource(StaticPermutationMaterialResources, BaseMaterial, this, ShaderPlatform, ActiveQualityLevel);
			check(CurrentResource);

			if (IsUsingNewHLSLGenerator())
			{
				// Release resources from unused qualities. For some reason, FindOrCreateMaterialResource checks material quality usage
				// but FindMaterialResource doesn't. The two functions can choose differently if unused quality resources aren't removed.
				// When that happens, stale material resources may be used for rendering and cause troubles
				TArray<bool, TInlineAllocator<EMaterialQualityLevel::Num>> QualityLevelsUsed;
				GetQualityLevelUsage(QualityLevelsUsed, ShaderPlatform);

				for (int32 Index = 0; Index < StaticPermutationMaterialResources.Num(); ++Index)
				{
					FMaterialResource* MaterialResource = StaticPermutationMaterialResources[Index];
					if (MaterialResource != CurrentResource
						&& MaterialResource->GetFeatureLevel() == FeatureLevel
						&& MaterialResource->GetQualityLevel() != EMaterialQualityLevel::Num
						&& !QualityLevelsUsed[MaterialResource->GetQualityLevel()])
					{
						OutResourcesToFree.Add(MaterialResource);
						StaticPermutationMaterialResources.RemoveAtSwap(Index);
						--Index;
					}
				}
			}

			ResourcesToCache.Reset();
			ResourcesToCache.Add(CurrentResource);
#if WITH_EDITOR
			BeginCacheShadersForResources(ShaderPlatform, ResourcesToCache, PrecompileMode);
#else
			CacheShadersForResources(ShaderPlatform, ResourcesToCache, PrecompileMode);
#endif
		}
	}
}

void UMaterialInstance::FinishCacheResourceShadersForRendering()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UMaterialInstance::FinishCacheResourceShadersForRendering);

#if WITH_EDITOR
	const FMaterialAsyncCacheTracker& AsyncCaches = FMaterialAsyncCacheTracker::Get();
	for (FMaterialResource* MaterialResource : StaticPermutationMaterialResources)
	{
		// Pending resources are finished by the tracker once their asynchronous work is done, instead of blocking on it here.
		if (!AsyncCaches.IsPending(*MaterialResource))
		{
			MaterialResource->FinishCacheShaders();
		}
	}
#endif

	TRACE_CPUPROFILER_EVENT_SCOPE(UMaterialInstance::RecacheUniformExpressionsAndInitResources);
	RecacheUniformExpressions(true);
	InitResources();
}

void UMaterialInstance::CacheResourceShadersForRendering(EMaterialShaderPrecompileMode PrecompileMode)
{
	FMaterialResourceDeferredDeletionArray ResourcesToFree;
	CacheResourceShadersForRendering(PrecompileMode, ResourcesToFree);
	FMaterial::DeferredDeleteArray(ResourcesToFree);
}

#if WITH_EDITOR
void UMaterialInstance::CacheResourceShadersForCooking(
	EShaderPlatform ShaderPlatform,
	TArray<FMaterialResourceForCooking>& OutCachedMaterialResources,
	EMaterialShaderPrecompileMode PrecompileMode,
	const ITargetPlatform* TargetPlatform,
	bool bBlocking
)
{
	FMaterialAsyncCacheTracker::FResourceCacheScope ResourceCacheScope(*this);
	FMaterialAsyncCacheTracker::Get().PrepareForResourceCache(*this);

	if (bHasStaticPermutationResource)
	{
		UMaterial* BaseMaterial = GetMaterial();

		TArray<bool, TInlineAllocator<EMaterialQualityLevel::Num> > QualityLevelsUsed;
		GetQualityLevelUsageForCooking(QualityLevelsUsed, ShaderPlatform);

		const UShaderPlatformQualitySettings* MaterialQualitySettings = UMaterialShaderQualitySettings::Get()->GetShaderPlatformQualitySettings(ShaderPlatform);
		bool bNeedDefaultQuality = false;

		ERHIFeatureLevel::Type TargetFeatureLevel = GetMaxSupportedFeatureLevel(ShaderPlatform);

		// only new resources need to have CacheShaders() called on them, whereas OutCachedMaterialResources
		// may already contain resources for another shader platform
		TArray<FMaterialResource*> NewResourcesToCache;
		for (int32 QualityLevelIndex = 0; QualityLevelIndex < EMaterialQualityLevel::Num; QualityLevelIndex++)
		{
			// Cache all quality levels actually used
			if (QualityLevelsUsed[QualityLevelIndex])
			{
				FMaterialResource* NewResource = AllocatePermutationResource();
				NewResource->SetMaterial(BaseMaterial, this, ShaderPlatform, (EMaterialQualityLevel::Type)QualityLevelIndex);
				NewResourcesToCache.Add(NewResource);
			}
			else
			{
				const FMaterialQualityOverrides& QualityOverrides = MaterialQualitySettings->GetQualityOverrides((EMaterialQualityLevel::Type)QualityLevelIndex);
				if (!QualityOverrides.bDiscardQualityDuringCook)
				{
					// don't have an explicit resource for this quality level, but still need to support it, so make sure we include a default quality resource
					bNeedDefaultQuality = true;
				}
			}
		}

		if (bNeedDefaultQuality)
		{
			FMaterialResource* NewResource = AllocatePermutationResource();
			NewResource->SetMaterial(BaseMaterial, this, ShaderPlatform);
			NewResourcesToCache.Add(NewResource);
		}

		// The editor needs to block if the caching call comes from cook on the fly, where the polling mechanisms are not active.
		// This is important so that the jobs finish and the CacheShadersCompletion() callback is triggered via FinishCacheShaders()!
		if (bBlocking)
		{
			CacheShadersForResources(ShaderPlatform, NewResourcesToCache, PrecompileMode, TargetPlatform);
		}
		else
		{
			// For cooking, we can call the begin function and it will be completed as part of the polling mechanism.
			BeginCacheShadersForResources(ShaderPlatform, NewResourcesToCache, PrecompileMode, TargetPlatform);
		}

		OutCachedMaterialResources.Reserve(NewResourcesToCache.Num() + OutCachedMaterialResources.Num());
		for (FMaterialResource* NewResource : NewResourcesToCache)
		{
			OutCachedMaterialResources.Add({ NewResource , ShaderPlatform });
		}
	}
}
#endif // WITH_EDITOR

namespace MaterialInstanceImpl
{
	void HandleCacheShadersForResourcesErrors(bool bSuccess, EShaderPlatform ShaderPlatform, UMaterialInstance* This, FMaterialResource* CurrentResource)
	{
		if (!bSuccess)
		{
			UMaterial* BaseMaterial = This->GetMaterial();

			FString ErrorString;

			ErrorString += FString::Printf(
				TEXT("Failed to compile Material Instance with Base %s for platform %s, Default Material will be used in game.\n"), 
				BaseMaterial ? *BaseMaterial->GetName() : TEXT("Null"), 
				*LegacyShaderPlatformToShaderFormat(ShaderPlatform).ToString()
				);

#if WITH_EDITOR
			const TArray<FString>& CompileErrors = CurrentResource->GetCompileErrors();
			for (int32 ErrorIndex = 0; ErrorIndex < CompileErrors.Num(); ErrorIndex++)
			{
				ErrorString += FString::Printf(TEXT("	%s\n"), *CompileErrors[ErrorIndex]);
			}
#endif // WITH_EDITOR

			if (ShouldMaterialInstanceLogErrorOnFailure())
			{
				UE_ASSET_LOG(LogMaterial, Error, This, TEXT("%s"), *ErrorString);
			}
			else
			{
				UE_ASSET_LOG(LogMaterial, Warning, This, TEXT("%s"), *ErrorString);
			}
		}
	}
}

void UMaterialInstance::CacheShadersForResources(EShaderPlatform ShaderPlatform, const TArray<FMaterialResource*>& ResourcesToCache, EMaterialShaderPrecompileMode PrecompileMode, const ITargetPlatform* TargetPlatform)
{
	UMaterial* BaseMaterial = GetMaterial();
#if WITH_EDITOR
	check(!HasAnyFlags(RF_NeedPostLoad));
	check(BaseMaterial!=nullptr && !BaseMaterial->HasAnyFlags(RF_NeedPostLoad));
	UpdateCachedData();
#endif

	for (int32 ResourceIndex = 0; ResourceIndex < ResourcesToCache.Num(); ResourceIndex++)
	{
		FMaterialResource* CurrentResource = ResourcesToCache[ResourceIndex];

		const bool bSuccess = CurrentResource->CacheShaders(PrecompileMode, TargetPlatform);

		MaterialInstanceImpl::HandleCacheShadersForResourcesErrors(bSuccess, ShaderPlatform, this, CurrentResource);
	}
}

#if WITH_EDITOR

void UMaterialInstance::BeginCacheShadersForResources(EShaderPlatform ShaderPlatform, const TArray<FMaterialResource*>& ResourcesToCache, EMaterialShaderPrecompileMode PrecompileMode, const ITargetPlatform* TargetPlatform)
{
	UMaterial* BaseMaterial = GetMaterial();
	check(!HasAnyFlags(RF_NeedPostLoad));
	check(BaseMaterial != nullptr && !BaseMaterial->HasAnyFlags(RF_NeedPostLoad));
	UpdateCachedData();

	for (int32 ResourceIndex = 0; ResourceIndex < ResourcesToCache.Num(); ResourceIndex++)
	{
		FMaterialResource* CurrentResource = ResourcesToCache[ResourceIndex];

		// Begin async cache shaders that will be polled and completed inside IsCompilationFinished as part of IsCachedCookedPlatformDataLoaded.
		CurrentResource->BeginCacheShaders(PrecompileMode, TargetPlatform,
			[WeakThis = MakeWeakObjectPtr(this), CurrentResource, ShaderPlatform](bool bSuccess)
			{
				if (UMaterialInstance* This = WeakThis.Get())
				{
					MaterialInstanceImpl::HandleCacheShadersForResourcesErrors(bSuccess, ShaderPlatform, This, CurrentResource);
				}
			}
		);
	}
}

#endif

void UMaterialInstance::CacheShaders(EMaterialShaderPrecompileMode CompileMode)
{
	InitStaticPermutation(CompileMode);
}

#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
int64 UMaterialInstance::ReleaseRuntimeFeatureLevelSwitchShaderCode(EShaderPlatform InactivePlatform)
{
	// Don't test bHasStaticPermutationResource because it could have been previously true even if it's false now.
	if (!AllowRuntimeFeatureLevelSwitch())
	{
		return 0;
	}
	const EShaderPlatform SecondarySP = GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1];
	if (!IsRuntimeFeatureLevelSwitchSecondaryPlatform(SecondarySP) || SecondarySP == GMaxRHIShaderPlatform)
	{
		return 0;
	}
	if (InactivePlatform != SecondarySP && InactivePlatform != GMaxRHIShaderPlatform)
	{
		return 0;
	}
	int64 ReleasedBytes = 0;
	for (FMaterialResource* PermutationResource : StaticPermutationMaterialResources)
	{
		if (PermutationResource && PermutationResource->GetShaderPlatform() == InactivePlatform)
		{
			if (FMaterialShaderMap* ShaderMap = PermutationResource->GetGameThreadShaderMap())
			{
				// Resources can share a map but the shader code can't be freed twice, so it's fine.
				if (FShaderMapResource* MapResource = ShaderMap->GetResource())
				{
					ReleasedBytes += MapResource->ReleaseInactivePlatformShaderResources();
				}
			}
		}
	}
	return ReleasedBytes;
}

void UMaterialInstance::PreloadRuntimeFeatureLevelSwitchShaderCode(EShaderPlatform TargetPlatform, FGraphEventArray& OutCompletionEvents)
{
	// Shaders are only owned if bHasStaticPermutationResource is true.
	if (!AllowRuntimeFeatureLevelSwitch() || !bHasStaticPermutationResource)
	{
		return;
	}

	// Unlike ReleaseRuntimeFeatureLevelSwitchShaderCode, be careful to avoid redundant preload.
	TSet<FShaderMapResource*, DefaultKeyFuncs<FShaderMapResource*>, TInlineSetAllocator<8>> PreloadedResources;
	for (FMaterialResource* PermutationResource : StaticPermutationMaterialResources)
	{
		if (PermutationResource && PermutationResource->GetShaderPlatform() == TargetPlatform)
		{
			if (FMaterialShaderMap* ShaderMap = PermutationResource->GetGameThreadShaderMap())
			{
				if (FShaderMapResource* MapResource = ShaderMap->GetResource())
				{
					bool bAlreadyPreloaded = false;
					PreloadedResources.Add(MapResource, &bAlreadyPreloaded);
					if (!bAlreadyPreloaded)
					{
						MapResource->PreloadShaderMap(OutCompletionEvents);
					}
				}
			}
		}
	}
}
#endif

FGraphEventArray UMaterialInstance::PrecachePSOs(const FPSOPrecacheVertexFactoryDataList& VertexFactoryDataList, const FPSOPrecacheParams& InPreCacheParams, EPSOPrecachePriority Priority, TArray<FMaterialPSOPrecacheRequestID>& OutMaterialPSORequestIDs)
{
	FGraphEventArray GraphEvents;
	if (FApp::CanEverRender()  && (PipelineStateCache::IsPSOPrecachingEnabled() || IsPSOShaderPreloadingEnabled()))
	{
		// Make sure material is initialized.
		ConditionalPostLoad();

		if (bHasStaticPermutationResource)
		{			
			EMaterialQualityLevel::Type ActiveQualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;
			uint32 FeatureLevelsToCompile = GetFeatureLevelsToCompileForRendering();
			while (FeatureLevelsToCompile != 0)
			{
				const ERHIFeatureLevel::Type FeatureLevel = (ERHIFeatureLevel::Type)FBitSet::GetAndClearNextBit(FeatureLevelsToCompile);
#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
				// Precache time is precious and we shouldn't process the feature level we aren't rendering.
				if (AllowRuntimeFeatureLevelSwitch() && FeatureLevel != GetRuntimeSwitchedFeatureLevel())
				{
					continue;
				}
#endif
				FMaterialResource* StaticPermutationResource = FindMaterialResource(StaticPermutationMaterialResources, GetFeatureLevelShaderPlatform_Checked(FeatureLevel), ActiveQualityLevel, true/*bAllowDefaultMaterial*/);
				if (StaticPermutationResource)
				{
#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
					// RFLS can produce resources without a shader map if it wasn't cooked for that feature level.
					if (StaticPermutationResource->GetGameThreadShaderMap() == nullptr)
					{
						continue;
					}
#endif
					GraphEvents.Append(StaticPermutationResource->CollectPSOs(VertexFactoryDataList, InPreCacheParams, Priority, OutMaterialPSORequestIDs));
				}
			}
		}
		else if (Parent)
		{
			GraphEvents = Parent->PrecachePSOs(VertexFactoryDataList, InPreCacheParams, Priority, OutMaterialPSORequestIDs);
		}
	}
	return GraphEvents;
}

#if WITH_EDITOR
void UMaterialInstance::CacheGivenTypesForCooking(EShaderPlatform ShaderPlatform, ERHIFeatureLevel::Type FeatureLevel, EMaterialQualityLevel::Type QualityLevel, const TArray<const FVertexFactoryType*>& VFTypes, const TArray<const FShaderPipelineType*> PipelineTypes, const TArray<const FShaderType*>& ShaderTypes)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UMaterialInstance::CacheGivenTypes);
	FMaterialAsyncCacheTracker::FResourceCacheScope ResourceCacheScope(*this);
	FMaterialAsyncCacheTracker::Get().PrepareForResourceCache(*this);

	if (bHasStaticPermutationResource)
	{
		UMaterial* BaseMaterial = GetMaterial();

		if (QualityLevel == EMaterialQualityLevel::Num)
		{
			QualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;
		}

		FMaterialResource* CurrentResource = FindOrCreateMaterialResource(StaticPermutationMaterialResources, BaseMaterial, this, ShaderPlatform, QualityLevel);
		check(CurrentResource);

		// Prepare the resource for compilation, but don't compile the completed shader map.
		const bool bSuccess = CurrentResource->CacheShaders(EMaterialShaderPrecompileMode::None);
		if (bSuccess)
		{
			CurrentResource->CacheGivenTypes(VFTypes, PipelineTypes, ShaderTypes);
		}
	}
}
#endif

bool UMaterialInstance::GetMaterialLayers(FMaterialLayersFunctions& OutLayers, TMicRecursionGuard RecursionGuard) const
{
	if (StaticParametersRuntime.bHasMaterialLayers)
	{
		OutLayers.GetRuntime() = StaticParametersRuntime.MaterialLayers;
#if WITH_EDITORONLY_DATA
		const UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData();

		// cooked materials can strip out material layer information
		if (EditorOnly && EditorOnly->StaticParameters.MaterialLayers.LayerStates.Num() != 0)
		{
			OutLayers.EditorOnly = EditorOnly->StaticParameters.MaterialLayers;
			OutLayers.Validate();
		}
		else
		{
			return false;
		}
#endif // WITH_EDITORONLY_DATA
		return true;
	}

	if (Parent)
	{
		if (!RecursionGuard.Contains(this))
		{
			RecursionGuard.Set(this);
			if (Parent->GetMaterialLayers(OutLayers, RecursionGuard))
			{
#if WITH_EDITOR
				// If we got layers from our parent, mark them as linked to our parent
				OutLayers.LinkAllLayersToParent();
#endif // WITH_EDITOR
				return true;
			}
		}
	}
	return false;
}

bool UMaterialInstance::IsComplete() const
{
	bool bComplete = true;
	if (bHasStaticPermutationResource && FApp::CanEverRender())
	{
		check(IsA(UMaterialInstanceConstant::StaticClass()));

		uint32 FeatureLevelsToCompile = GetFeatureLevelsToCompileForRendering();
		const EMaterialQualityLevel::Type ActiveQualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;

		while (FeatureLevelsToCompile != 0)
		{
			const ERHIFeatureLevel::Type FeatureLevel = (ERHIFeatureLevel::Type)FBitSet::GetAndClearNextBit(FeatureLevelsToCompile);
			const EShaderPlatform ShaderPlatform = GShaderPlatformForFeatureLevel[FeatureLevel];

#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
			// The inactive feature level doesn't matter.
			if (AllowRuntimeFeatureLevelSwitch() && FeatureLevel != GetRuntimeSwitchedFeatureLevel())
			{
				continue;
			}
#endif

			FMaterialResource* CurrentResource = FindMaterialResource(StaticPermutationMaterialResources, ShaderPlatform, ActiveQualityLevel, true);
			if (CurrentResource && !CurrentResource->IsGameThreadShaderMapComplete())
			{
				bComplete = false;
				break;
			}
		}
	}
	return bComplete;
}

#if WITH_EDITOR
bool UMaterialInstance::IsCompiling() const
{
	bool bIsCompiling = false;
	if (bHasStaticPermutationResource && FApp::CanEverRender())
	{
		uint32 FeatureLevelsToCompile = GetFeatureLevelsToCompileForRendering();
		const EMaterialQualityLevel::Type ActiveQualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;

		while (FeatureLevelsToCompile != 0)
		{
			const ERHIFeatureLevel::Type FeatureLevel = (ERHIFeatureLevel::Type)FBitSet::GetAndClearNextBit(FeatureLevelsToCompile);
			const EShaderPlatform ShaderPlatform = GShaderPlatformForFeatureLevel[FeatureLevel];

#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
			// The inactive feature level doesn't matter.
			if (AllowRuntimeFeatureLevelSwitch() && FeatureLevel != GetRuntimeSwitchedFeatureLevel())
			{
				continue;
			}
#endif

			FMaterialResource* CurrentResource = FindMaterialResource(StaticPermutationMaterialResources, ShaderPlatform, ActiveQualityLevel, true);
			if (CurrentResource && !CurrentResource->IsCompilationFinished())
			{
				bIsCompiling = true;
				break;
			}
		}
	}
	return bIsCompiling;
}
#endif

#if WITH_EDITOR
bool UMaterialInstance::SetMaterialLayers(const FMaterialLayersFunctions& LayersValue)
{
	// Changes the shader map ids of this instance and of the instances inheriting from it, see FMaterialAsyncCacheTracker::CancelForEdit.
	FMaterialAsyncCacheTracker::Get().CancelForEdit(*this);

	UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData();
	check(EditorOnly);

	// A final ancestor does not allow the instance its own stack. Refused here, like the editor's layer tree.
	if (!bIsStaticMeshUsagePreview && FindFinalAncestor())
	{
		return false;
	}

	bool bUpdatedLayers = false;
	if (!StaticParametersRuntime.bHasMaterialLayers ||
		StaticParametersRuntime.MaterialLayers != LayersValue.GetRuntime() ||
		EditorOnly->StaticParameters.MaterialLayers != LayersValue.EditorOnly)
	{
		bool bMatchesParentLayers = false;
		if (Parent)
		{
			FMaterialLayersFunctions ParentLayers;
			if (Parent->GetMaterialLayers(ParentLayers))
			{
				bMatchesParentLayers = LayersValue.MatchesParent(ParentLayers);
			}
		}

		if (bMatchesParentLayers)
		{
			bUpdatedLayers = StaticParametersRuntime.bHasMaterialLayers; // if we previously had layers, but are now clearing them to match parent
			StaticParametersRuntime.bHasMaterialLayers = false;
			StaticParametersRuntime.MaterialLayers.Empty();
			EditorOnly->StaticParameters.MaterialLayers.Empty();
		}
		else
		{
			bUpdatedLayers = true;
			StaticParametersRuntime.bHasMaterialLayers = true;
			StaticParametersRuntime.MaterialLayers = LayersValue.GetRuntime();
			EditorOnly->StaticParameters.MaterialLayers = LayersValue.EditorOnly;
		}
		FStaticParameterSet::Validate(StaticParametersRuntime, EditorOnly->StaticParameters);
	}
	return bUpdatedLayers;
}
#endif // WITH_EDITOR

template <typename ParameterType>
void TrimToOverriddenOnly(TArray<ParameterType>& Parameters)
{
	for (int32 ParameterIndex = Parameters.Num() - 1; ParameterIndex >= 0; ParameterIndex--)
	{
		if (!Parameters[ParameterIndex].bOverride)
		{
			Parameters.RemoveAt(ParameterIndex);
		}
	}
}

#if WITH_EDITOR

void UMaterialInstance::BeginCacheForCookedPlatformData( const ITargetPlatform *TargetPlatform )
{
	LLM_SCOPE(ELLMTag::Materials);
	FMaterialInterfaceCookData& CookData = GetPartial<FMaterialInterfaceCookData>();
	if (!CookData.CachedMaterialResourcesForCooking.Contains(TargetPlatform))
	{
		{
			UE::TUniqueLock Lock(CookData.CachedMaterialResourcesForCookingMutex);
			CookData.CachedMaterialResourcesForCooking.Add(TargetPlatform);
		}

		TArray<FName> DesiredShaderFormats;
		TargetPlatform->GetAllTargetedShaderFormats(DesiredShaderFormats);

		GetCmdLineFilterShaderFormats(DesiredShaderFormats);

		// Cache shaders for each shader format, then store the results in CachedMaterialResourcesForCooking in one step so they will be available during saving
		TArray<FMaterialResourceForCooking> NewResources;
		for (int32 FormatIndex = 0; FormatIndex < DesiredShaderFormats.Num(); FormatIndex++)
		{
			const EShaderPlatform TargetShaderPlatform = ShaderFormatToLegacyShaderPlatform(DesiredShaderFormats[FormatIndex]);

			CacheResourceShadersForCooking(TargetShaderPlatform, NewResources,
				EMaterialShaderPrecompileMode::Background, TargetPlatform);
		}

		if (!NewResources.IsEmpty())
		{
			UE::TUniqueLock Lock(CookData.CachedMaterialResourcesForCookingMutex);
			CookData.CachedMaterialResourcesForCooking.FindOrAdd(TargetPlatform).Append(MoveTemp(NewResources));
		}
	}
}

bool UMaterialInstance::IsCachedCookedPlatformDataLoaded( const ITargetPlatform* TargetPlatform ) 
{
	LLM_SCOPE(ELLMTag::Materials);

	if (UE_LOG_ACTIVE(LogMaterial, VeryVerbose))
	{
		TStringBuilder<2048> CookStateInfo;
		AppendCompileStateDebugInfo(CookStateInfo);
		UE_LOGF(LogMaterial, VeryVerbose, "MaterialInstance [%ls] Cook State:", *GetName());

		UE::String::ParseTokens(CookStateInfo.ToView(), TEXT('\n'),
			[](FStringView Line)
			{
				UE_LOGF(LogMaterial, VeryVerbose, "%.*ls", Line.Len(), Line.GetData());
			}, UE::String::EParseTokensOptions::SkipEmpty);
	}

	const TArray<FMaterialResourceForCooking>* CachedMaterialResourcesForPlatform = GetPartial<FMaterialInterfaceCookData>().CachedMaterialResourcesForCooking.Find( TargetPlatform );
	if ( CachedMaterialResourcesForPlatform != NULL )
	{
		for (const FMaterialResourceForCooking& MaterialResource : *CachedMaterialResourcesForPlatform)
		{
			if (MaterialResource.Resource->IsCompilationFinished() == false)
			{
				return false;
			}
		}

		return true;
	}
	return false; // this happens if we haven't started caching (begincache hasn't been called yet)
}


void UMaterialInstance::ClearCachedCookedPlatformData(const ITargetPlatform* TargetPlatform)
{
	FMaterialInterfaceCookData& CookData = GetPartial<FMaterialInterfaceCookData>();
	TArray<TRefCountPtr<FMaterialResource>> MaterialsToDelete;
	{
		TArray<FMaterialResourceForCooking> CachedMaterialResourcesForPlatform;
		{
			UE::TUniqueLock Lock(CookData.CachedMaterialResourcesForCookingMutex);
			CookData.CachedMaterialResourcesForCooking.RemoveAndCopyValue(TargetPlatform, CachedMaterialResourcesForPlatform);
		}
		MaterialsToDelete.Reserve(CachedMaterialResourcesForPlatform.Num());
		for (FMaterialResourceForCooking& MaterialToDelete : CachedMaterialResourcesForPlatform)
		{
			MaterialsToDelete.Add(MoveTemp(MaterialToDelete.Resource));
		}
	}
	FMaterial::DeferredDeleteArray(MaterialsToDelete);
}


void UMaterialInstance::ClearAllCachedCookedPlatformData()
{
	FMaterialInterfaceCookData& CookData = GetPartial<FMaterialInterfaceCookData>();
	TMap<const ITargetPlatform*, TArray<FMaterialResourceForCooking>> ResourcesToClear;
	{
		UE::TUniqueLock Lock(CookData.CachedMaterialResourcesForCookingMutex);
		ResourcesToClear = MoveTemp(CookData.CachedMaterialResourcesForCooking);
		CookData.CachedMaterialResourcesForCooking.Empty();
	}

	TArray<TRefCountPtr<FMaterialResource>> MaterialsToDelete;
	for (TPair<const ITargetPlatform*, TArray<FMaterialResourceForCooking>>& It : ResourcesToClear)
	{
		MaterialsToDelete.Reserve(MaterialsToDelete.Num() + It.Value.Num());
		for (FMaterialResourceForCooking& MaterialToDelete : It.Value)
		{
			MaterialsToDelete.Add(MoveTemp(MaterialToDelete.Resource));
		}
	}
	FMaterial::DeferredDeleteArray(MaterialsToDelete);
}

void UMaterialInstance::AppendCompileStateDebugInfo(FStringBuilderBase& OutDebugInfo) const
{
	if (bHasStaticPermutationResource)
	{
		bool bAnyResources = false;
		const FMaterialInterfaceCookData& CookData = GetPartial<FMaterialInterfaceCookData>();
		if (!CookData.CachedMaterialResourcesForCooking.IsEmpty())
		{
			for (auto Iter = CookData.CachedMaterialResourcesForCooking.CreateConstIterator(); Iter; ++Iter)
			{
				for (const FMaterialResourceForCooking& CookResource : Iter.Value())
				{
					OutDebugInfo << "Resource for platform " << LexToString(CookResource.Platform) << ", IsCachingShaders=" << (CookResource.Resource->IsCachingShaders() ? "true" : "false") << "\n";
					bAnyResources = true;
					CookResource.Resource->AppendCompileStateDebugInfo(OutDebugInfo);
				}
			}
		}

		if (!bAnyResources)
		{
			OutDebugInfo << "No resources created\n";
		}
	}
	else
	{
		check(Parent);
		Parent->AppendCompileStateDebugInfo(OutDebugInfo);
	}
}

#endif

void UMaterialInstance::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
	Super::PreSave(ObjectSaveContext);

#if WITH_EDITOR
	// Clean up on user commands only
	if (GCleanupTextureOverrides
		&& !ObjectSaveContext.IsProceduralSave()
		&& !ObjectSaveContext.IsFromAutoSave())
	{
		CleanupTextureOverrides();
	}

	// Saves the shader map derived data (e.g. Lightmass texture GUIDs), which is deferred while the shader map is pending.
	FinishPendingShaderMaps();
	// Even where FinishPendingShaderMaps defers by design (inside a completion or recache), saving would persist stale data.
	FMaterialAsyncCacheTracker::Get().CheckFinished(*this, TEXT("PreSave"));
#endif
}

void UMaterialInstance::Serialize(FArchive& Ar)
{
	LLM_SCOPE(ELLMTag::MaterialInstance);
	SCOPED_LOADTIMER(MaterialInstanceSerializeTime);
	SCOPE_CYCLE_COUNTER(STAT_MaterialInstance_Serialize);

	Ar.UsingCustomVersion(FRenderingObjectVersion::GUID);
	Ar.UsingCustomVersion(FUE5MainStreamObjectVersion::GUID);
	Ar.UsingCustomVersion(FUE5ReleaseStreamObjectVersion::GUID);
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
#if WITH_EDITOR
	Ar.UsingCustomVersion(FEditorObjectVersion::GUID);
	Ar.UsingCustomVersion(FReleaseObjectVersion::GUID);
#endif

#if WITH_EDITOR
	if (Ar.IsSaving() && Ar.IsCooking())
	{
		if (ShouldStripUnusedDefaultTextures())
		{
			UpdateReferencedDefaultTextures();
			constexpr bool bKeepProjectPrivateTextures = false;
			StripUnusedDefaultTextures(bKeepProjectPrivateTextures);
		}
		else
		{
			// All textures will be kept in Base materials
			ReferencedDefaultTextures.Empty();
		}
	}
	// Do not serialize the overrides
	ResetAllTextureParameterOverrides();
#endif

	Super::Serialize(Ar);

#if WITH_EDITOR
	if (Ar.CustomVer(FRenderingObjectVersion::GUID) < FRenderingObjectVersion::MaterialAttributeLayerParameters)
	{
		// Material attribute layers parameter refactor fix-up
		for (FScalarParameterValue& Parameter : ScalarParameterValues)
		{
			Parameter.ParameterInfo.Name = Parameter.ParameterName_DEPRECATED;
		}
		for (FVectorParameterValue& Parameter : VectorParameterValues)
		{
			Parameter.ParameterInfo.Name = Parameter.ParameterName_DEPRECATED;
		}
		for (FTextureParameterValue& Parameter : TextureParameterValues)
		{
			Parameter.ParameterInfo.Name = Parameter.ParameterName_DEPRECATED;
		}
		for (FFontParameterValue& Parameter : FontParameterValues)
		{
			Parameter.ParameterInfo.Name = Parameter.ParameterName_DEPRECATED;
		}
	}

	FMaterialInstanceBuildData& BuildData = GetPartial<FMaterialInstanceBuildData>();
	if (Ar.CustomVer(FUE5ReleaseStreamObjectVersion::GUID) < FUE5ReleaseStreamObjectVersion::MaterialLayerStacksAreNotParameters)
	{
		BuildData.StaticParameters_DEPRECATED.UpdateLegacyMaterialLayersData();
	}

	if (Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::TerrainLayerWeightsAreNotParameters)
	{
		BuildData.StaticParameters_DEPRECATED.UpdateLegacyTerrainLayerWeightData();
	}

	if (Ar.IsLoading() && !BuildData.StaticParameters_DEPRECATED.IsEmpty())
	{
		StaticParametersRuntime = MoveTemp(BuildData.StaticParameters_DEPRECATED.GetRuntime());
		GetEditorOnlyData()->StaticParameters = MoveTemp(BuildData.StaticParameters_DEPRECATED.EditorOnly);
		BuildData.StaticParameters_DEPRECATED.Empty();
	}

#endif // WITH_EDITOR

	bool bAllowMissingCachedData = false;
	bool bSavedCachedData = false;
	if (Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) >= FUE5MainStreamObjectVersion::MaterialSavedCachedData)
	{
		// If we have editor data, up-to-date cached data can be regenerated on load
#if WITH_EDITORONLY_DATA
		// we want to save the cached data when cooking or duplicating the object in a cooked game
		const bool bWantToSaveCachedData = Ar.IsCooking();
#else
		// We want to copy the cached data when the material is duplicated either directly or during remote object migration
		const bool bDuplicatingObjectInACookedGame = FPlatformProperties::RequiresCookedData() && (Ar.HasAnyPortFlags(PPF_Duplicate | PPF_AvoidRemoteObjectMigration));
		const bool bWantToSaveCachedData = Ar.IsSaving() && bDuplicatingObjectInACookedGame;

		// Workaround for materials being created by annotation data at runtime not having CachedData
		if (bDuplicatingObjectInACookedGame)
		{
			bAllowMissingCachedData = true;
		}
#endif
		if (bWantToSaveCachedData)
		{
			if (CachedData)
			{
				bSavedCachedData = true;
			}
			else if (!bAllowMissingCachedData)
			{
				if (!Ar.IsObjectReferenceCollector())
				{
					// ClassDefault object is expected to be missing cached data, but in all other cases it should have been created when the material was loaded, in PostLoad
					checkf(HasAllFlags(RF_ClassDefaultObject), TEXT("Trying to save cooked material instance %s, missing CachedExpressionData"), *GetName());
				}
			}
		}

		Ar << bSavedCachedData;
	}
#if WITH_EDITORONLY_DATA
	if (Ar.IsLoading() && GetPartial<FMaterialInstanceBuildData>().bSavedCachedData_DEPRECATED)
	{
		GetPartial<FMaterialInstanceBuildData>().bSavedCachedData_DEPRECATED = false;
		bSavedCachedData = true;
	}
#endif // WITH_EDITORONLY_DATA

#if !WITH_EDITORONLY_DATA
	ensureMsgf(!Ar.IsLoading() || bSavedCachedData || bAllowMissingCachedData, TEXT("MaterialInstance %s must have saved cached data, if editor-only data is not present"), *GetName());
#endif

	if (bSavedCachedData)
	{
		if (Ar.IsLoading())
		{
			CachedData.Reset(new FMaterialInstanceCachedData());
			bLoadedCachedData = true;
		}
		check(CachedData);
		UScriptStruct* Struct = FMaterialInstanceCachedData::StaticStruct();
		Struct->SerializeTaggedProperties(Ar, (uint8*)CachedData.Get(), Struct, nullptr);
	}

	// Only serialize the static permutation resource if one exists
	if (bHasStaticPermutationResource)
	{
		if (Ar.UEVer() >= VER_UE4_PURGED_FMATERIAL_COMPILE_OUTPUTS)
		{
#if WITH_EDITOR
			if (Ar.CustomVer(FRenderingObjectVersion::GUID) < FRenderingObjectVersion::MaterialAttributeLayerParameters)
			{
				FStaticParameterSet& StaticParametersDeprecated = GetPartial<FMaterialInstanceBuildData>().StaticParameters_DEPRECATED;
				StaticParametersDeprecated.SerializeLegacy(Ar);
				StaticParametersRuntime = MoveTemp(StaticParametersDeprecated.GetRuntime());
				GetEditorOnlyData()->StaticParameters = MoveTemp(StaticParametersDeprecated.EditorOnly);
			}
#endif

#if WITH_EDITOR
			FMaterialInterfaceCookData& CookData = GetPartial<FMaterialInterfaceCookData>();
			UE::TDynamicSharedLock CookingResourcesLock(CookData.CachedMaterialResourcesForCookingMutex, UE::DeferLock);
			if (Ar.IsSaving())
			{
				CookingResourcesLock.Lock();
			}
#endif
			UE::MaterialInterface::Private::SerializeInlineShaderMaps(
				Ar, LoadedMaterialResources
#if WITH_EDITOR
				, NAME_None
				, &CookData.CachedMaterialResourcesForCooking
#else
				, GetFName()
#endif
			);
		}
#if WITH_EDITOR
		else
		{
			const bool bLoadedByCookedMaterial = FPlatformProperties::RequiresCookedData() || GetPackage()->bIsCookedForEditor;

			FMaterialResource LegacyResource;
			LegacyResource.LegacySerialize(Ar);

			FMaterialShaderMapId LegacyId;
			LegacyId.Serialize(Ar, bLoadedByCookedMaterial);

			StaticParametersRuntime.StaticSwitchParameters = LegacyId.GetStaticSwitchParameters();
			TrimToOverriddenOnly(StaticParametersRuntime.StaticSwitchParameters);

			if (IsEditorOnlyDataValid())
			{
				GetEditorOnlyData()->StaticParameters.StaticComponentMaskParameters = LegacyId.GetStaticComponentMaskParameters();
				GetEditorOnlyData()->StaticParameters.TerrainLayerWeightParameters = LegacyId.GetTerrainLayerWeightParameters();
				TrimToOverriddenOnly(GetEditorOnlyData()->StaticParameters.StaticComponentMaskParameters);
			}
		}
#endif // WITH_EDITOR
	}

	if (Ar.UEVer() >= VER_UE4_MATERIAL_INSTANCE_BASE_PROPERTY_OVERRIDES )
	{
#if WITH_EDITORONLY_DATA
		if( Ar.UEVer() < VER_UE4_FIX_MATERIAL_PROPERTY_OVERRIDE_SERIALIZE )
		{
			// awful old native serialize of FMaterialInstanceBasePropertyOverrides UStruct
			Ar << GetPartial<FMaterialInstanceBuildData>().bOverrideBaseProperties_DEPRECATED;
			bool bHasPropertyOverrides = false;
			Ar << bHasPropertyOverrides;
			if( bHasPropertyOverrides )
			{
				FArchive_Serialize_BitfieldBool(Ar, BasePropertyOverrides.bOverride_OpacityMaskClipValue);
				Ar << BasePropertyOverrides.OpacityMaskClipValue;

				if( Ar.UEVer() >= VER_UE4_MATERIAL_INSTANCE_BASE_PROPERTY_OVERRIDES_PHASE_2 )
				{
					FArchive_Serialize_BitfieldBool(Ar, BasePropertyOverrides.bOverride_BlendMode);
					Ar << BasePropertyOverrides.BlendMode;
					FArchive_Serialize_BitfieldBool(Ar, BasePropertyOverrides.bOverride_ShadingModel);
					Ar << BasePropertyOverrides.ShadingModel;
					FArchive_Serialize_BitfieldBool(Ar, BasePropertyOverrides.bOverride_TwoSided);
					FArchive_Serialize_BitfieldBool(Ar, BasePropertyOverrides.TwoSided);

					if (Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) >= FUE5MainStreamObjectVersion::MaterialInstanceBasePropertyOverridesThinSurface)
					{
						FArchive_Serialize_BitfieldBool(Ar, BasePropertyOverrides.bOverride_bIsThinSurface);
						FArchive_Serialize_BitfieldBool(Ar, BasePropertyOverrides.bIsThinSurface);
					}
					if( Ar.UEVer() >= VER_UE4_MATERIAL_INSTANCE_BASE_PROPERTY_OVERRIDES_DITHERED_LOD_TRANSITION )
					{
						FArchive_Serialize_BitfieldBool(Ar, BasePropertyOverrides.bOverride_DitheredLODTransition);
						FArchive_Serialize_BitfieldBool(Ar, BasePropertyOverrides.DitheredLODTransition);
					}
					// unrelated but closest change to bug
					if( Ar.UEVer() < VER_UE4_STATIC_SHADOW_DEPTH_MAPS )
					{
						// switched enum order
						switch( BasePropertyOverrides.ShadingModel )
						{
							case MSM_Unlit:			BasePropertyOverrides.ShadingModel = MSM_DefaultLit; break;
							case MSM_DefaultLit:	BasePropertyOverrides.ShadingModel = MSM_Unlit; break;
						}
					}
				}
			}
		}
#endif
	}
#if WITH_EDITOR
	if (Ar.IsSaving() && Ar.IsCooking() && Ar.IsPersistent() && !Ar.IsObjectReferenceCollector() && FShaderLibraryCooker::NeedsShaderStableKeys(EShaderPlatform::SP_NumPlatforms))
	{
		SaveShaderStableKeys(Ar.CookingTarget());
	}
#endif

	if (Ar.IsSaving() && Ar.IsCooking())
	{
		ValidateTextureOverrides(GMaxRHIShaderPlatform);
	}

#if WITH_EDITOR
	// Undo textures removal for Multi Platform Cook
	if (Ar.IsSaving() && Ar.IsCooking() && ShouldStripUnusedDefaultTextures())
	{
		ReferencedDefaultTextures.Empty();
	}

	if (Ar.IsLoading() && Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::AddPhysMatOverrideFlag)
	{
		// Set flag on materials which had Phys Mat already overriden
		bOverridePhysMaterial = bool(PhysMaterial);
	}
#endif

	if (Ar.IsLoading() && Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::NaniteAssemblyMaterialUsage &&
		NaniteAssembliesSupported() && CVarMaterialAutoEnableNaniteAssemblyUsage.GetValueOnAnyThread())
	{
		const uint32 Nanite           = 1u << MATUSAGE_Nanite;
		const uint32 NaniteAssemblies = 1u << MATUSAGE_NaniteAssemblies;

		// Only enable Nanite Assemblies if Nanite was overriden to enabled
		const bool bNaniteOverrideEnabled =
			(BasePropertyOverrides.bOverride_UsageFlags & Nanite) != 0 &&
			(BasePropertyOverrides.UsageFlags           & Nanite) != 0;
		if (bNaniteOverrideEnabled)
		{
			BasePropertyOverrides.bOverride_UsageFlags |= NaniteAssemblies;
			BasePropertyOverrides.UsageFlags           |= NaniteAssemblies;
		}
	}
}

void UMaterialInstance::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);

#if WITH_EDITOR
	ValidateStaticPermutationAllowed();
#endif
}

#if WITH_EDITOR
namespace MaterialInstance_Private
{
	/** Sets each atlas-position scalar to its curve's row in the atlas. Loads the atlas and the curve, so the value doesn't depend on what is already resident. */
	static void UpdateAtlasPositionScalars(TArray<FScalarParameterValue>& ScalarParameterValues)
	{
		for (FScalarParameterValue& ScalarParam : ScalarParameterValues)
		{
			const FSoftObjectPath& AtlasPath = ScalarParam.AtlasData.Atlas.ToSoftObjectPath();
			const FSoftObjectPath& CurvePath = ScalarParam.AtlasData.Curve.ToSoftObjectPath();
			if (ScalarParam.AtlasData.bIsUsedAsAtlasPosition && !AtlasPath.IsNull() && !CurvePath.IsNull())
			{
				// Whether the atlas loads here or was already resident depends on load order, so the reads are not tracked;
				// OnCookEvent declares the atlas and curve packages instead.
				UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();
				FCookLoadScope EditorOnlyLoadScope(ECookLoadType::EditorOnly);
				UCurveLinearColorAtlas* Atlas = Cast<UCurveLinearColorAtlas>(AtlasPath.TryLoad(nullptr, ELoadFlags(LOAD_NoWarn | LOAD_Quiet)));
				UCurveLinearColor* Curve = Atlas ? Cast<UCurveLinearColor>(CurvePath.TryLoad(nullptr, ELoadFlags(LOAD_NoWarn | LOAD_Quiet))) : nullptr;
				if (Curve && Atlas)
				{
					Curve->ConditionalPostLoad();
					Atlas->ConditionalPostLoad();
					int32 Index = INDEX_NONE;
					if (Atlas->GetCurveIndex(Curve, Index))
					{
						ScalarParam.ParameterValue = (float)Index;
					}
				}
			}
		}
	}
}
#endif // WITH_EDITOR

void UMaterialInstance::PostLoad()
{
	LLM_SCOPE(ELLMTag::MaterialInstance);
	SCOPED_LOADTIMER(MaterialInstancePostLoad);
	TRACE_CPUPROFILER_EVENT_SCOPE(UMaterialInstance::PostLoad);

#if WITH_EDITORONLY_DATA // fixup serialization before everything else
	if (IsEditorOnlyDataValid() && !GetEditorOnlyData()->StaticParameters.StaticSwitchParameters_DEPRECATED.IsEmpty())
	{
		ensure(StaticParametersRuntime.StaticSwitchParameters.IsEmpty());
		StaticParametersRuntime.StaticSwitchParameters = MoveTemp(GetEditorOnlyData()->StaticParameters.StaticSwitchParameters_DEPRECATED);
	}
#endif

	Super::PostLoad();

#if WITH_EDITOR
	//recalculate any scalar params based on a curve position in an atlas in case the atlas changed
	MaterialInstance_Private::UpdateAtlasPositionScalars(ScalarParameterValues);
#endif // WITH_EDITOR

	if (FApp::CanEverRender())
	{
		// Resources can be processed / registered now that we're back on the main thread
		ProcessSerializedInlineShaderMaps(this, LoadedMaterialResources, StaticPermutationMaterialResources);
	}
	else
	{
		// Discard all loaded material resources
		for (FMaterialResource& LoadedResource : LoadedMaterialResources)
		{
			LoadedResource.DiscardShaderMap();
		}
	}
	// Empty the list of loaded resources, we don't need it anymore
	LoadedMaterialResources.Empty();

	NaniteOverrideMaterial.FixupLegacySoftReference(this);

	AssertDefaultMaterialsPostLoaded();

	// Ensure that the instance's parent is PostLoaded before the instance.
	if (Parent)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UMaterialInstance::PostLoad_ParentPostLoad);
		Parent->ConditionalPostLoad();
	}

#if WITH_EDITOR
	// Before anything below reads the static parameters or layer stack. The parent has enforced its own, so its stack is the one this instance renders with.
	EnforceFinal();
	ValidateStaticPermutationAllowed();
#endif

	// Add references to the expression object if we do not have one already, and fix up any names that were changed.
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UMaterialInstance::UpdateParameters);
		UpdateParameters();
	}

	// We have to make sure the resources are created for all used textures.
	for( int32 ValueIndex=0; ValueIndex<TextureParameterValues.Num(); ValueIndex++ )
	{
		// Make sure the texture is postloaded so the resource isn't null.
		UTexture* Texture = TextureParameterValues[ValueIndex].ParameterValue;
		if( Texture )
		{
			Texture->ConditionalPostLoad();
		}
	}

	// We have to make sure the resources are created for all used texture collections.
	for( int32 ValueIndex=0; ValueIndex<TextureCollectionParameterValues.Num(); ValueIndex++ )
	{
		// Make sure the texture is postloaded so the resource isn't null.
		UTextureCollection* TextureCollection = TextureCollectionParameterValues[ValueIndex].ParameterValue;
		if( TextureCollection)
		{
			TextureCollection->ConditionalPostLoad();
		}
	}

	// We have to make sure the resources are created for all used parameter collections.
	for (int32 ValueIndex = 0; ValueIndex < ParameterCollectionParameterValues.Num(); ValueIndex++)
	{
		// Make sure the collection is postloaded so the resource isn't null.
		UMaterialParameterCollection* Collection = ParameterCollectionParameterValues[ValueIndex].ParameterValue;
		if (Collection)
		{
			Collection->ConditionalPostLoad();
		}
	}

	// do the same for runtime virtual textures
	for (int32 ValueIndex = 0; ValueIndex < RuntimeVirtualTextureParameterValues.Num(); ValueIndex++)
	{
		// Make sure the texture is postloaded so the resource isn't null.
		URuntimeVirtualTexture* Value = RuntimeVirtualTextureParameterValues[ValueIndex].ParameterValue;
		if (Value)
		{
			Value->ConditionalPostLoad();
		}
	}

	// do the same for sparse virtual textures
	for (int32 ValueIndex = 0; ValueIndex < SparseVolumeTextureParameterValues.Num(); ValueIndex++)
	{
		// Make sure the texture is postloaded so the resource isn't null.
		USparseVolumeTexture* Value = SparseVolumeTextureParameterValues[ValueIndex].ParameterValue;
		if (Value)
		{
			Value->ConditionalPostLoad();
		}
	}

	// Do the same for material cache fields
	for (int32 ValueIndex = 0; ValueIndex < MaterialCacheFieldParameterValues.Num(); ValueIndex++)
	{
		// Make sure the field is postloaded so its payload isn't empty when the uniform stack reads it.
		UMaterialCacheField* Value = MaterialCacheFieldParameterValues[ValueIndex].ParameterValue;
		if (Value)
		{
			Value->ConditionalPostLoad();
		}
	}

	// Do the same for toon profiles
	for (int32 ValueIndex = 0; ValueIndex < ToonProfileParameterValues.Num(); ValueIndex++)
	{
		// Make sure the toon profile is postloaded so the resource isn't null.
		UToonProfile* Value = ToonProfileParameterValues[ValueIndex].ParameterValue;
		if (Value)
		{
			Value->ConditionalPostLoad();
		}
	}

	// do the same for font textures
	for( int32 ValueIndex=0; ValueIndex < FontParameterValues.Num(); ValueIndex++ )
	{
		// Make sure the font is postloaded so the resource isn't null.
		UFont* Font = FontParameterValues[ValueIndex].FontValue;
		if( Font )
		{
			Font->ConditionalPostLoad();
		}
	}

	// And any material layers parameter's functions
	if (StaticParametersRuntime.bHasMaterialLayers)
	{
		for (UMaterialFunctionInterface* Dependency : StaticParametersRuntime.MaterialLayers.Layers)
		{
			if (Dependency)
			{
				Dependency->ConditionalPostLoad();
			}
		}

		for (UMaterialFunctionInterface* Dependency : StaticParametersRuntime.MaterialLayers.Blends)
		{
			if (Dependency)
			{
				Dependency->ConditionalPostLoad();
			}
		}
	}

#if WITH_EDITOR
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UMaterialInstance::UpdateCachedData);
		UpdateCachedData();
	}
#endif

	for (UObject* Texture : ReferencedDefaultTextures)
	{
		if (Texture)
		{
			Texture->ConditionalPostLoad();
		}
	}

#if !WITH_EDITOR
	// Filter out ShadingModels field to a current platform settings
	FilterOutPlatformShadingModels(GMaxRHIShaderPlatform, ShadingModels);
#endif


	// Serialized/duplicated instances bypass the lazily-creating setters: materialize here or the overrides never reach the render thread.
	// InitStaticPermutation below reaches the wiring InitResources via CacheResourceShadersForRendering when this process can render.
	if (!GetInstanceRenderProxy() && Parent && !IsRenderRedundant())
	{
		if (InitializeRenderProxy(ERenderProxyInitMode::Deferred))
		{
			// Anything that already baked this instance's fallback must re-resolve, as at every other materialization site.
			FlushFallbackProxyDependents();
		}
	}

	// called before we cache the uniform expression as a call to SubsurfaceProfileRT/SpecularProfileRT affects the data in there
	PropagateDataToMaterialProxy();

	STAT(double MaterialLoadTime = 0);
	{
		SCOPE_SECONDS_COUNTER(MaterialLoadTime);

		const bool bSkipCompilationOnPostLoad = IsMaterialMapDDCEnabled() == false;

		// Make sure static parameters are up to date and shaders are cached for the current platform
		if (bSkipCompilationOnPostLoad)
		{
#if WITH_EDITOR
			FMaterialAsyncCacheTracker::FAllowPendingScope AllowPending;
#endif
			InitStaticPermutation(EMaterialShaderPrecompileMode::None);
		}
		else
		{
			InitStaticPermutation();
		}

#if WITH_EDITOR && 0 // the cooker will kick BeginCacheForCookedPlatformData on its own. If a commandlet is going to do rendering (e.g. rebuilding HLOD), InitStaticPermutation should have already created the necessary resources
		// enable caching in postload for derived data cache commandlet and cook by the book
		ITargetPlatformManagerModule* TPM = GetTargetPlatformManager();
		if (TPM && (TPM->RestrictFormatsToRuntimeOnly() == false) && AllowShaderCompiling()) 
		{
			TArray<ITargetPlatform*> Platforms = TPM->GetActiveTargetPlatforms();
			// Cache for all the shader formats that the cooking target requires
			for (int32 FormatIndex = 0; FormatIndex < Platforms.Num(); FormatIndex++)
			{
				BeginCacheForCookedPlatformData(Platforms[FormatIndex]);
			}
		}
#endif
	}

	INC_FLOAT_STAT_BY(STAT_ShaderCompiling_MaterialLoading,(float)MaterialLoadTime);

#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
	FinalizeRuntimeFeatureLevelSwitchInlineShaderMaps(StaticPermutationMaterialResources);
#endif

	// Fixup for legacy instances which didn't recreate the lighting guid properly on duplication
	if (GetLinker() && GetLinker()->UEVer() < VER_UE4_BUMPED_MATERIAL_EXPORT_GUIDS)
	{
		extern TMap<FGuid, UMaterialInterface*> LightingGuidFixupMap;
		UMaterialInterface** ExistingMaterial = LightingGuidFixupMap.Find(GetLightingGuid());

		if (ExistingMaterial)
		{
			SetLightingGuid();
		}

		LightingGuidFixupMap.Add(GetLightingGuid(), this);
	}

#if WITH_EDITOR
	// A shader map still being cached (by this instance or its parent) is not available yet, the tracker updates the derived data once it is.
	if (FMaterialAsyncCacheTracker::Get().DeferShaderMapDerivedData(*this))
	{
		return;
	}
#endif

	UpdateShaderMapDerivedData();
}

void UMaterialInstance::UpdateShaderMapDerivedData()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UMaterialInstance::UpdateShaderMapDerivedData);

	if (GIsEditor && GEngine != NULL && !IsTemplate() && Parent)
	{
		// Ensure that the ReferencedTextureGuids array is up to date.
		UpdateLightmassTextureTracking();
	}

	if (IsPSOShaderPreloadingEnabled())
	{
		// When dynamic preload shaders is enabled, we need to prelaod some material domains since there is no
		// code logic within the PSO precaching system.
		if (IsUIMaterial() || IsDeferredDecal() || IsPostProcessMaterial() || IsLightFunctionMaterial())
		{
			FGraphEventArray Unused;
			PreloadMaterialShaderMap(GetMaterialResource(GMaxRHIShaderPlatform), Unused);
		}
	}
	else if (IsDeferredDecal() || IsUIMaterial() || IsPostProcessMaterial() || IsLightFunctionMaterial())
	{		
		TArray<FMaterialPSOPrecacheRequestID> MaterialPSOPrecacheRequestIDs;
		FPSOPrecacheVertexFactoryDataList VertexFactoryDataList;
		VertexFactoryDataList.Add(FPSOPrecacheVertexFactoryData(&FLocalVertexFactory::StaticType));
		if (IsDeferredDecal() && PipelineStateCache::IsPSOPrecachingEnabled())
		{
			// Projected decals draw the decal box, which has its own vertex factory type.
			VertexFactoryDataList.Add(FDecalSceneProxy::GetBoxPSOPrecacheVertexFactoryData());
		}
		FPSOPrecacheParams PSOPrecacheParams;
		PrecachePSOs(VertexFactoryDataList, PSOPrecacheParams, EPSOPrecachePriority::High, MaterialPSOPrecacheRequestIDs);
	}
	//DumpDebugInfo(*GLog);

	CacheTexturesSamplingInfo();
}

UMaterialInstance const* UMaterialInstance::FindFinalInstance() const
{
	// Bounded walk, a corrupt parent chain can loop
	TArray<UMaterialInstance const*, TInlineAllocator<8>> Visited;
	for (UMaterialInstance const* Instance = this; Instance && !Visited.Contains(Instance); Instance = Cast<UMaterialInstance>(Instance->Parent))
	{
		if (Instance->bFinal)
		{
			return Instance;
		}
		Visited.Add(Instance);
	}
	return nullptr;
}

bool UMaterialInstance::IsFinalOrHasFinalAncestor() const
{
	return FindFinalInstance() != nullptr;
}

UMaterialInstance const* UMaterialInstance::FindFinalAncestor() const
{
	UMaterialInstance const* ParentInstance = Cast<UMaterialInstance>(Parent);
	return ParentInstance ? ParentInstance->FindFinalInstance() : nullptr;
}

UMaterialInstance const* UMaterialInstance::GetStaticParameterSource() const
{
	// A final instance below another final is suppressed too, so the outermost final applies. Bounded, a corrupt parent chain can loop.
	TArray<UMaterialInstance const*, TInlineAllocator<8>> Visited;
	UMaterialInstance const* Source = this;
	while (UMaterialInstance const* FinalAncestor = Source->FindFinalAncestor())
	{
		if (Visited.Contains(FinalAncestor))
		{
			break;
		}
		Visited.Add(FinalAncestor);
		Source = FinalAncestor;
	}
	return Source;
}

#if WITH_EDITOR

bool UMaterialInstance::HasStaticPermutationOverrides() const
{
	// Read from the authored flags, not the cached properties, so it holds before InitStaticPermutation has run
	return HasStaticParameters() || BasePropertyOverrides.HasPermutingOverrides();
}

bool UMaterialInstance::HasStashedStaticPermutationOverrides() const
{
	return GetPartial<FMaterialInstanceBuildData>().FinalStash.bValid;
}

bool UMaterialInstance::ClearStashedStaticPermutationOverrides()
{
	if (!HasStashedStaticPermutationOverrides())
	{
		return false;
	}

	Modify();
	GetPartial<FMaterialInstanceBuildData>().FinalStash = FMaterialInstanceFinalStash();
	return true;
}

namespace MaterialInstance_Private
{
	/** The index of the layer a layer or blend parameter value belongs to, INDEX_NONE for other parameters. A blend belongs to the layer above it. */
	static int32 GetLayerIndexOfParameter(FMaterialParameterInfo const& InParameterInfo)
	{
		if (InParameterInfo.Association == LayerParameter)
		{
			return InParameterInfo.Index;
		}
		if (InParameterInfo.Association == BlendParameter)
		{
			return InParameterInfo.Index + 1;
		}
		return INDEX_NONE;
	}

	/** Points a layer or blend parameter value at the layer InLayerIndex. False if it can't be, the base layer has no blend. */
	static bool SetLayerIndexOfParameter(FMaterialParameterInfo& InOutParameterInfo, int32 InLayerIndex)
	{
		if (InLayerIndex == INDEX_NONE)
		{
			return false;
		}
		if (InOutParameterInfo.Association == LayerParameter)
		{
			InOutParameterInfo.Index = InLayerIndex;
			return true;
		}
		if (InOutParameterInfo.Association == BlendParameter && InLayerIndex > 0)
		{
			InOutParameterInfo.Index = InLayerIndex - 1;
			return true;
		}
		return false;
	}

	static int32 FindLayerByGuid(TArray<FGuid> const& InLayerGuids, FGuid const& InLayerGuid)
	{
		return InLayerGuid.IsValid() ? InLayerGuids.Find(InLayerGuid) : INDEX_NONE;
	}

	/**
	 * Moves the layer and blend parameter values of InOutParameters from the layers of InFromLayerGuids to the same layers of
	 * InToLayerGuids. Values of a layer InToLayerGuids lacks become dormant: they move to InOutDormantParameters, keyed by
	 * InOutDormantLayerGuids, and dormant values of a layer InToLayerGuids has come back unless a value took their place.
	 */
	template <typename ParameterType>
	static void RekeyLayerParameters(
		TArray<ParameterType>& InOutParameters,
		TArray<ParameterType>& InOutDormantParameters,
		TArray<FGuid> const& InFromLayerGuids,
		TArray<FGuid> const& InToLayerGuids,
		TArray<FGuid>& InOutDormantLayerGuids)
	{
		for (int32 ParameterIndex = InOutParameters.Num() - 1; ParameterIndex >= 0; --ParameterIndex)
		{
			ParameterType& Parameter = InOutParameters[ParameterIndex];
			const int32 LayerIndex = GetLayerIndexOfParameter(Parameter.ParameterInfo);
			if (LayerIndex == INDEX_NONE)
			{
				continue;
			}

			const FGuid LayerGuid = InFromLayerGuids.IsValidIndex(LayerIndex) ? InFromLayerGuids[LayerIndex] : FGuid();
			if (SetLayerIndexOfParameter(Parameter.ParameterInfo, FindLayerByGuid(InToLayerGuids, LayerGuid)))
			{
				continue;
			}

			if (LayerGuid.IsValid())
			{
				// The first entry is never a layer, so a dormant blend value has an index to be keyed by
				if (InOutDormantLayerGuids.IsEmpty())
				{
					InOutDormantLayerGuids.Add(FGuid());
				}
				ParameterType DormantParameter = Parameter;
				if (SetLayerIndexOfParameter(DormantParameter.ParameterInfo, InOutDormantLayerGuids.AddUnique(LayerGuid)))
				{
					InOutDormantParameters.RemoveAll([&DormantParameter](ParameterType const& InParameter) { return InParameter.ParameterInfo == DormantParameter.ParameterInfo; });
					InOutDormantParameters.Add(MoveTemp(DormantParameter));
				}
			}
			InOutParameters.RemoveAt(ParameterIndex);
		}

		for (int32 ParameterIndex = InOutDormantParameters.Num() - 1; ParameterIndex >= 0; --ParameterIndex)
		{
			ParameterType Parameter = InOutDormantParameters[ParameterIndex];
			const int32 DormantLayerIndex = GetLayerIndexOfParameter(Parameter.ParameterInfo);
			const FGuid LayerGuid = InOutDormantLayerGuids.IsValidIndex(DormantLayerIndex) ? InOutDormantLayerGuids[DormantLayerIndex] : FGuid();
			if (!SetLayerIndexOfParameter(Parameter.ParameterInfo, FindLayerByGuid(InToLayerGuids, LayerGuid)))
			{
				continue;
			}

			const bool bHasNewerValue = InOutParameters.ContainsByPredicate([&Parameter](ParameterType const& InParameter) { return InParameter.ParameterInfo == Parameter.ParameterInfo; });
			if (!bHasNewerValue)
			{
				InOutParameters.Add(MoveTemp(Parameter));
			}
			InOutDormantParameters.RemoveAt(ParameterIndex);
		}
	}

	/**
	 * Rekeys every layer and blend parameter value of InOutInstance from the stack its values are keyed by to the stack
	 * InToLayerGuids, which becomes the stack they are keyed by. See FMaterialInstanceLayerValueKeys.
	 */
	static void RekeyLayerParameterValues(UMaterialInstance& InOutInstance, TArray<FGuid> const& InFromLayerGuids, TArray<FGuid> const& InToLayerGuids)
	{
		FMaterialInstanceLayerValueKeys& Keys = InOutInstance.GetPartial<FMaterialInstanceBuildData>().LayerValueKeys;
		RekeyLayerParameters(InOutInstance.ScalarParameterValues, Keys.ScalarParameterValues, InFromLayerGuids, InToLayerGuids, Keys.DormantLayerGuids);
		RekeyLayerParameters(InOutInstance.VectorParameterValues, Keys.VectorParameterValues, InFromLayerGuids, InToLayerGuids, Keys.DormantLayerGuids);
		RekeyLayerParameters(InOutInstance.DoubleVectorParameterValues, Keys.DoubleVectorParameterValues, InFromLayerGuids, InToLayerGuids, Keys.DormantLayerGuids);
		RekeyLayerParameters(InOutInstance.TextureParameterValues, Keys.TextureParameterValues, InFromLayerGuids, InToLayerGuids, Keys.DormantLayerGuids);
		RekeyLayerParameters(InOutInstance.TextureCollectionParameterValues, Keys.TextureCollectionParameterValues, InFromLayerGuids, InToLayerGuids, Keys.DormantLayerGuids);
		RekeyLayerParameters(InOutInstance.ParameterCollectionParameterValues, Keys.ParameterCollectionParameterValues, InFromLayerGuids, InToLayerGuids, Keys.DormantLayerGuids);
		RekeyLayerParameters(InOutInstance.RuntimeVirtualTextureParameterValues, Keys.RuntimeVirtualTextureParameterValues, InFromLayerGuids, InToLayerGuids, Keys.DormantLayerGuids);
		RekeyLayerParameters(InOutInstance.SparseVolumeTextureParameterValues, Keys.SparseVolumeTextureParameterValues, InFromLayerGuids, InToLayerGuids, Keys.DormantLayerGuids);
		RekeyLayerParameters(InOutInstance.FontParameterValues, Keys.FontParameterValues, InFromLayerGuids, InToLayerGuids, Keys.DormantLayerGuids);
		RekeyLayerParameters(InOutInstance.ToonProfileParameterValues, Keys.ToonProfileParameterValues, InFromLayerGuids, InToLayerGuids, Keys.DormantLayerGuids);
		RekeyLayerParameters(InOutInstance.MaterialCacheFieldParameterValues, Keys.MaterialCacheFieldParameterValues, InFromLayerGuids, InToLayerGuids, Keys.DormantLayerGuids);
		Keys.LayerValueGuids = InToLayerGuids;
	}
}

namespace MaterialInstance_Private
{
	/**
	 * The layer guids of the stack InMaterial would have if no instance were final: the nearest stack stored or stashed up the
	 * parent chain. It is the stack the layer values of an instance that inherits its stack from InMaterial were authored against.
	 */
	static TArray<FGuid> GetAuthoredLayerGuids(UMaterialInterface const* InMaterial)
	{
		// Bounded walk, a corrupt parent chain can loop
		TArray<UMaterialInterface const*, TInlineAllocator<8>> Visited;
		while (UMaterialInstance const* Instance = Cast<UMaterialInstance>(InMaterial))
		{
			if (Visited.Contains(Instance))
			{
				return TArray<FGuid>();
			}
			Visited.Add(Instance);

			const FMaterialInstanceFinalStash& InstanceFinalStash = Instance->GetPartial<FMaterialInstanceBuildData>().FinalStash;
			if (InstanceFinalStash.bValid && InstanceFinalStash.StaticParametersRuntime.bHasMaterialLayers)
			{
				return InstanceFinalStash.StaticParameters.MaterialLayers.LayerGuids;
			}
			if (Instance->GetStaticParameters().bHasMaterialLayers)
			{
				break;
			}
			InMaterial = Instance->Parent;
		}

		FMaterialLayersFunctions Layers;
		if (InMaterial && InMaterial->GetMaterialLayers(Layers))
		{
			return Layers.EditorOnly.LayerGuids;
		}
		return TArray<FGuid>();
	}
}

bool UMaterialInstance::IsStaticParameterStashedForFinal(FMaterialParameterInfo const& InParameterInfo) const
{
	const FMaterialInstanceBuildData& BuildData = GetPartial<FMaterialInstanceBuildData>();
	const FMaterialInstanceFinalStash& FinalStash = BuildData.FinalStash;
	if (!FinalStash.bValid)
	{
		return false;
	}

	// The static parameters stashed are keyed by the layer stack stashed with them
	FMaterialParameterInfo StashedParameterInfo = InParameterInfo;
	const int32 LayerIndex = MaterialInstance_Private::GetLayerIndexOfParameter(InParameterInfo);
	if (LayerIndex != INDEX_NONE && FinalStash.StaticParametersRuntime.bHasMaterialLayers)
	{
		const FMaterialInstanceLayerValueKeys& LayerValueKeys = BuildData.LayerValueKeys;
		const FGuid LayerGuid = LayerValueKeys.LayerValueGuids.IsValidIndex(LayerIndex) ? LayerValueKeys.LayerValueGuids[LayerIndex] : FGuid();
		if (!MaterialInstance_Private::SetLayerIndexOfParameter(StashedParameterInfo, MaterialInstance_Private::FindLayerByGuid(FinalStash.StaticParameters.MaterialLayers.LayerGuids, LayerGuid)))
		{
			return false;
		}
	}

	return FinalStash.StaticParametersRuntime.StaticSwitchParameters.ContainsByPredicate([&StashedParameterInfo](FStaticSwitchParameter const& InParameter)
			{
				return InParameter.bOverride && InParameter.ParameterInfo == StashedParameterInfo;
			})
		|| FinalStash.StaticParameters.StaticComponentMaskParameters.ContainsByPredicate([&StashedParameterInfo](FStaticComponentMaskParameter const& InParameter)
			{
				return InParameter.bOverride && InParameter.ParameterInfo == StashedParameterInfo;
			});
}

bool UMaterialInstance::EnforceFinal()
{
	UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData();
	if (!EditorOnly || bIsStaticMeshUsagePreview || IsA<UMaterialInstanceDynamic>() || GetPackage()->HasAnyPackageFlags(PKG_FilterEditorOnly))
	{
		return false;
	}

	FMaterialInstanceBuildData& BuildData = GetPartial<FMaterialInstanceBuildData>();
	FMaterialInstanceFinalStash& Stash = BuildData.FinalStash;
	FMaterialInstanceLayerValueKeys& LayerValueKeys = BuildData.LayerValueKeys;
	const bool bBelowFinal = FindFinalAncestor() != nullptr;

	// The stack this instance inherits once it has none of its own. Its parent has enforced the rule on itself, so below a final
	// ancestor this is the outermost final ancestor's stack, the one the shader is compiled with. A cooked stack has no guids.
	FMaterialLayersFunctions ParentLayers;
	if (Parent)
	{
		Parent->GetMaterialLayers(ParentLayers);
	}
	const bool bParentHasLayerGuids = ParentLayers.EditorOnly.LayerGuids.Num() == ParentLayers.Layers.Num() && !ParentLayers.Layers.IsEmpty();

	bool bChanged = false;

	if (Stash.bValid && !bBelowFinal)
	{
		// Put back what was stashed. The values go back to the layers of the instance's own stack, with the dormant ones.
		// They are then keyed by the stack they were authored against again.
		if (Stash.StaticParametersRuntime.bHasMaterialLayers)
		{
			MaterialInstance_Private::RekeyLayerParameterValues(*this, LayerValueKeys.LayerValueGuids, Stash.StaticParameters.MaterialLayers.LayerGuids);
			LayerValueKeys = FMaterialInstanceLayerValueKeys();
		}

		StaticParametersRuntime = MoveTemp(Stash.StaticParametersRuntime);
		EditorOnly->StaticParameters = MoveTemp(Stash.StaticParameters);
		BasePropertyOverrides.CopyPermutingOverrides(Stash.BasePropertyOverrides);
		Stash = FMaterialInstanceFinalStash();
		bChanged = true;

		// The overrides put back missed the parameter renames and parent layer changes made while they were stashed. PostLoad does this itself.
		if (GIsEditor && Parent && !FUObjectThreadContext::Get().IsRoutingPostLoad)
		{
			UpdateParameters();
		}
	}

	if (bBelowFinal && HasStaticPermutationOverrides())
	{
		// With overrides already stashed these are new ones written past the editor's locks, they are dropped
		if (!Stash.bValid)
		{
			Stash.bValid = true;
			Stash.StaticParametersRuntime = StaticParametersRuntime;
			Stash.StaticParameters = EditorOnly->StaticParameters;
			Stash.BasePropertyOverrides = BasePropertyOverrides;

			if (StaticParametersRuntime.bHasMaterialLayers)
			{
				// The values follow their layers to the inherited stack. Against a cooked stack only an identical one can be matched,
				// its layers are then the instance's own.
				TArray<FGuid> const& OwnLayerGuids = EditorOnly->StaticParameters.MaterialLayers.LayerGuids;
				TArray<FGuid> InheritedLayerGuids;
				if (bParentHasLayerGuids)
				{
					InheritedLayerGuids = ParentLayers.EditorOnly.LayerGuids;
				}
				else if (StaticParametersRuntime.MaterialLayers == ParentLayers.GetRuntime())
				{
					InheritedLayerGuids = OwnLayerGuids;
				}
				MaterialInstance_Private::RekeyLayerParameterValues(*this, OwnLayerGuids, InheritedLayerGuids);
			}
		}

		StaticParametersRuntime.Empty();
		EditorOnly->StaticParameters.Empty();
		BasePropertyOverrides.ClearPermutingOverrides();
		bChanged = true;
	}

	// An instance that stores no stack keys its layer values by the stack it inherits. Below a final ancestor that stack can change
	// under it: its own stack was stashed above or earlier, a parent's was stashed or put back, or the final ancestor's changed.
	// Its values then follow their layers. Until they are first rekeyed they are keyed by the stack its parents authored.
	if (!StaticParametersRuntime.bHasMaterialLayers && bParentHasLayerGuids && (bBelowFinal || !LayerValueKeys.LayerValueGuids.IsEmpty()))
	{
		const TArray<FGuid> KeyedByLayerGuids = LayerValueKeys.LayerValueGuids.IsEmpty() ? MaterialInstance_Private::GetAuthoredLayerGuids(Parent) : LayerValueKeys.LayerValueGuids;
		if (!KeyedByLayerGuids.IsEmpty() && KeyedByLayerGuids != ParentLayers.EditorOnly.LayerGuids)
		{
			MaterialInstance_Private::RekeyLayerParameterValues(*this, KeyedByLayerGuids, ParentLayers.EditorOnly.LayerGuids);
			bChanged = true;
		}

		if (bBelowFinal)
		{
			// Recorded even when nothing moved, so a later change of the inherited stack is seen as one
			LayerValueKeys.LayerValueGuids = ParentLayers.EditorOnly.LayerGuids;
		}
		else
		{
			// The inherited stack is the authored one again, nothing more to keep track of
			LayerValueKeys = FMaterialInstanceLayerValueKeys();
		}
	}

	return bChanged;
}

bool UMaterialInstance::CanBeFinal() const
{
	FMaterialCachedExpressionData const& ExpressionData = GetCachedExpressionData();
	return !ExpressionData.EditorOnlyData || ExpressionData.EditorOnlyData->LandscapeLayerNames.IsEmpty();
}

bool UMaterialInstance::CanEditChange(const FProperty* InProperty) const
{
	if (!Super::CanEditChange(InProperty))
	{
		return false;
	}

	// An instance that is already final can still be cleared
	if (InProperty && InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMaterialInstance, bFinal) && !bFinal)
	{
		return CanBeFinal();
	}
	return true;
}

void UMaterialInstance::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

	// Emitted only when true, a missing tag means false, so ordinary material instances carry no extra tag
	if (bFinal)
	{
		Context.AddTag(FAssetRegistryTag(GET_MEMBER_NAME_CHECKED(UMaterialInstance, bFinal), TEXT("True"), FAssetRegistryTag::TT_Alphabetical));
	}

	// Always emitted, so a missing tag means the asset was saved before the tag existed. Describes this asset alone, overrides
	// stashed for a final ancestor count, they are still authored on it.
	const bool bHasOverrides = HasStaticPermutationOverrides() || HasStashedStaticPermutationOverrides();
	Context.AddTag(FAssetRegistryTag("HasStaticPermutationOverrides", bHasOverrides ? TEXT("True") : TEXT("False"), FAssetRegistryTag::TT_Alphabetical));
}

EDataValidationResult UMaterialInstance::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);

	// Only the final rule is reported here. Restrictive mode keeps its load warning, so its content is not newly flagged.
	if (HasStashedStaticPermutationOverrides())
	{
		Context.AddError(FText::Format(NSLOCTEXT("MaterialInstance", "StaticPermutationUnderFinal", "{0} derives from final {1}, so its overrides that generate shader permutations are blocked. Clear them with Clear Blocked Overrides in the material instance editor."),
			FText::FromString(GetPathName()), FText::FromString(GetPathNameSafe(FindFinalAncestor()))));
		Result = EDataValidationResult::Invalid;
	}
	return Result;
}

bool UMaterialInstance::IsStaticPermutationAllowedForCandidateParent(UMaterialInterface* CandidateParent) const
{
	if (!CandidateParent)
	{
		return true;
	}

	// Final applies in every project and to transient instances too, so it is checked before the restrictive mode early-outs
	UMaterialInstance const* CandidateInstance = Cast<UMaterialInstance>(CandidateParent);
	if (CandidateInstance && CandidateInstance->IsFinalOrHasFinalAncestor())
	{
		return false;
	}

	// Nothing more to do if restrictive mode is disabled
	if (!bEnableRestrictiveMaterialMode)
	{
		return true;
	}

	UPackage* Package = GetPackage();

	if (Package->HasAnyPackageFlags(PKG_Cooked)		// If this material instance package is cooked
		|| Package == GetTransientPackage())		// Or if this material instance is transient
	{
		return true;
	}

	// If parent is a material instance, we need to verify that itself allows for shader permutations to protect against
	// the situation where the user copies locally a material instance that wouldn't otherwise allow for permutations
	// and parents a new instance against the copy.
	UMaterialInstance* ParentAsInstance = Cast<UMaterialInstance>(CandidateParent);
	if (ParentAsInstance && !IsStaticPermutationAllowedForCandidateParent(ParentAsInstance->Parent))
	{
		UE_LOGF(LogMaterial, Warning,
			   "MaterialInstance '%ls' cannot allow static parameter permutations because its parent '%ls' ultimately derives from a restricted material.",
			   *this->GetName(),
			   *CandidateParent->GetName());

		return false;
	}

	// Allow candidate material if it is included in base game.
	if (CandidateParent->bIncludedInBaseGame)
	{
		return true;
	}

	// Or if the candidate parent is a Material and it is flagged to be used as a special engine material
	UMaterial* ParentAsMaterial = Cast<UMaterial>(CandidateParent);
	if (ParentAsMaterial && ParentAsMaterial->bUsedAsSpecialEngineMaterial)
	{
		return true;
	}

	// A parent in another module (mount point) can never support new static permutations: modules
	// publish and cook independently, so this holds even while both are editable source in the same
	// workspace and the parent's package is not cooked.
	if (FEditorSupportDelegates::IsUserModulePackage.IsBound())
	{
		const bool bIsUserModulePackage = FEditorSupportDelegates::IsUserModulePackage.Execute(CandidateParent->GetPackage());
		if (bIsUserModulePackage)
		{
			const FNameBuilder PackageName(Package->GetFName());
			const FNameBuilder ParentPackageName(CandidateParent->GetPackage()->GetFName());
			if (FPathViews::GetMountPointNameFromPath(PackageName) != FPathViews::GetMountPointNameFromPath(ParentPackageName))
			{
				return false;
			}
		
			return true;
		}
	}

	// In case of non user package or if IsUserModulePackage is unbound, fallback to check based on parent cooked status
	return !CandidateParent->GetPackage()->HasAnyPackageFlags(PKG_Cooked);
}

void UMaterialInstance::ValidateStaticPermutationAllowed()
{
	const bool bOldDisallowStaticParameterPermutations = bDisallowStaticParameterPermutations;
	// Update the flag that controls whether a static permutation is allowed for this material instance
	bDisallowStaticParameterPermutations = !IsStaticPermutationAllowedForCandidateParent(Parent);

	// Transient instances (editor previews) can carry overrides under a final parent, they are not authored content
	if (!bOldDisallowStaticParameterPermutations && bDisallowStaticParameterPermutations && GetPackage() != GetTransientPackage())
	{
		if (HasStashedStaticPermutationOverrides())
		{
			UE_LOGF(LogMaterial, Warning,
				"Material instance '%ls' derives from final '%ls', so its overrides that generate shader permutations are blocked.",
				*GetPathName(), *GetPathNameSafe(FindFinalAncestor()));
		}
		else if (bHasStaticPermutationResource)
		{
			UE_LOGF(LogMaterial, Warning,
				"Material instance '%ls' has overrides that generate shader permutations, but parent '%ls' does not allow them.",
				*GetPathName(), *GetPathNameSafe(Parent));
		}
	}
}

void UMaterialInstance::RemovePermutationOverrides()
{
	Modify();

	StaticParametersRuntime.Empty();
	if (UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData())
	{
		EditorOnly->StaticParameters.Empty();
	}

	BasePropertyOverrides = FMaterialInstanceBasePropertyOverrides();
	UpdateOverridableBaseProperties();
}

#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
void UMaterialInstance::DeclareConstructClasses(TArray<FTopLevelAssetPath>& OutConstructClasses, const UClass* SpecificSubclass)
{
	Super::DeclareConstructClasses(OutConstructClasses, SpecificSubclass);
	OutConstructClasses.Add(FTopLevelAssetPath(UMaterialInstanceEditorOnlyData::StaticClass()));
}
#endif

void UMaterialInstance::BeginDestroy()
{
#if WITH_ODSC
	FODSCManager::UnregisterMaterialInstance(this);
#endif

	// RF_BeginDestroyed is already set, so a materialization locking after this snapshot gives up and one locking before published the proxy read
	// here. Destruction is garbage collection, never a transaction, so the scene notify below may take the plain scene lock.
	FMaterialInstanceRenderProxy* LocalRenderProxy = nullptr;
	bool bPurgeComponentDependents = false;
	bool bPurgeSceneDependents = false;
	{
		UE::TUniqueLock Lock(RenderProxyMutex);
		LocalRenderProxy = RenderProxy;
		bPurgeComponentDependents = bProvidedFallbackRenderProxy;
		bPurgeSceneDependents = bRegisteredSceneFallbackDependency;
	}

	// Purge fallback bookkeeping so never-materialized instances do not leak dependent entries; the flags gate the cost so instances
	// that only ever served per-frame dynamic fetches pay nothing here.
	if (bPurgeComponentDependents)
	{
		FFallbackProxyDependents& Dependents = GetFallbackProxyDependents();
		UE::TUniqueLock Lock(Dependents.Mutex);
		Dependents.Map.Remove(this);
	}
	if (bPurgeSceneDependents && !IsEngineExitRequested())
	{
		const UMaterialInterface* Instances[] = { this };
		GetRendererModule().NotifyMaterialFallbackProxiesMaterialized(Instances, /*bInvalidateDependents*/ false);
	}

	TArray<TRefCountPtr<FMaterialResource>> ResourcesToDestroy;
	for (FMaterialResource* CurrentResource : StaticPermutationMaterialResources)
	{
		CurrentResource->SetOwnerBeginDestroyed();
		if (CurrentResource->PrepareDestroy_GameThread())
		{
			ResourcesToDestroy.Add(CurrentResource);
		}
	}

	Super::BeginDestroy();

	if (LocalRenderProxy || ResourcesToDestroy.Num() > 0)
	{
		ENQUEUE_RENDER_COMMAND(BeginDestroyCommand)(
		[ResourcesToDestroy = MoveTemp(ResourcesToDestroy), LocalRenderProxy, this](FRHICommandListImmediate& RHICmdList) mutable
		{
			if (LocalRenderProxy)
			{
				LocalRenderProxy->MarkForGarbageCollection();
				LocalRenderProxy->ReleaseResource();
			}

			for (FMaterialResource* CurrentResource : ResourcesToDestroy)
			{
				CurrentResource->PrepareDestroy_RenderThread();
			}

			// Clear all references before clearing the flags below.
			ResourcesToDestroy.Empty();

			// And remove from deferred uniform expression cache queue if it's in that
			if (bCachingUniformExpressions)
			{
				if (LocalRenderProxy)
				{
					LocalRenderProxy->CancelCacheUniformExpressions();
				}
				bCachingUniformExpressions = false;
			}
		});
	}
}

bool UMaterialInstance::IsReadyForFinishDestroy()
{
	bool bIsReady = Super::IsReadyForFinishDestroy();

	// Garbage collection polls this only after every unreachable object ran BeginDestroy, so the clear lands behind the BeginDestroy commands of the
	// child instances whose proxies may still resolve their parent chain through RenderThreadRenderProxy.
	if (bResourceCreated && !bRenderThreadRenderProxyReleaseQueued)
	{
		bRenderThreadRenderProxyReleaseQueued = true;
		ENQUEUE_RENDER_COMMAND(ReleaseMaterialInstanceRenderThreadProxy)([this](FRHICommandListImmediate&)
		{
			RenderThreadRenderProxy = nullptr;
			bResourceCreated = false;
		});
	}

	return bIsReady && !bResourceCreated;
}

void UMaterialInstance::FinishDestroy()
{
	if(!HasAnyFlags(RF_ClassDefaultObject))
	{
		FMaterialInstanceRenderProxy* LocalRenderProxy = nullptr;
		{
			UE::TUniqueLock Lock(RenderProxyMutex);
			LocalRenderProxy = RenderProxy;
			RenderProxy = nullptr;
		}
		if (LocalRenderProxy)
		{
			LocalRenderProxy->GameThread_Destroy();
		}
	}

	for (FMaterialResource* CurrentResource : StaticPermutationMaterialResources)
	{
		delete CurrentResource;
	}
	StaticPermutationMaterialResources.Empty();
#if WITH_EDITOR
	if (!GExitPurge)
	{
		ClearAllCachedCookedPlatformData();
	}
#endif
	CachedData.Reset();

	Super::FinishDestroy();
}

void UMaterialInstance::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UMaterialInstance* This = CastChecked<UMaterialInstance>(InThis);

#if WITH_EDITORONLY_DATA
	if (This->ParentBeforeEdit.IsSet())
	{
		Collector.AddReferencedObject(This->ParentBeforeEdit.GetValue(), This);
	}
#endif

	if (This->bHasStaticPermutationResource)
	{
		for (FMaterialResource* CurrentResource : This->StaticPermutationMaterialResources)
		{
			CurrentResource->AddReferencedObjects(Collector);
		}
	}

	Super::AddReferencedObjects(This, Collector);
}

#if WITH_EDITOR
namespace MaterialInstance_Private
{
	static void RefreshDescendantStaticPermutationRules(UMaterialInstance& InInstance);
}
#endif

bool UMaterialInstance::SetParentInternal(UMaterialInterface* NewParent, bool RecacheShaders)
{
	bool bSetParent = false;
	bool bEnforcedFinal = false;
#if WITH_EDITOR
	// Loaded descendants are refreshed when the final ancestors above them change
	UMaterialInstance const* const FinalAncestorBefore = FindFinalAncestor();
	UMaterialInstance const* const StaticParameterSourceBefore = GetStaticParameterSource();
#endif
	if (!Parent || Parent != NewParent)
	{
		// Check if the new parent is already an existing child
		UMaterialInstance* ParentAsMaterialInstance = Cast<UMaterialInstance>(NewParent);

		if (ParentAsMaterialInstance != nullptr && ParentAsMaterialInstance->IsChildOf(this))
		{
			UE_LOGF(LogMaterial, Warning, "%ls is not a valid parent for %ls as it is already a child of this material instance.",
				   *ParentAsMaterialInstance->GetFullName(),
				   *GetFullName());
		}
		else if (NewParent &&
				 !NewParent->IsA(UMaterial::StaticClass()) &&
				 !NewParent->IsA(UMaterialInstanceConstant::StaticClass()))
		{
			UE_LOGF(LogMaterial, Warning, "%ls is not a valid parent for %ls. Only Materials and MaterialInstanceConstants are valid parents for a material instance. Outer is %ls",
				*NewParent->GetFullName(),
				*GetFullName(),
				*GetNameSafe(GetOuter()));
		}
		else
		{
#if WITH_EDITOR
			// Reparenting changes inherited inputs even when shader recaching is deferred, including those of descendants.
			FMaterialAsyncCacheTracker::Get().CancelForEdit(*this);
#endif
			Parent = NewParent;
			bSetParent = true;

#if WITH_EDITOR
			// Important to notify when the parent change for Material -> Material relationship update
			FObjectCacheEventSink::NotifyMaterialChanged_Concurrent(this);
#endif

			if( Parent )
			{
				// It is possible to set a material's parent while post-loading. In
				// such a case it is also possible that the parent has not been
				// post-loaded, so call ConditionalPostLoad() just in case.
				Parent->ConditionalPostLoad();
			}

#if WITH_EDITOR
			// The new chain can add or remove a final ancestor
			if (IsInGameThread())
			{
				bEnforcedFinal = EnforceFinal();
			}
#endif
		}

		// A parent change invalidates the redundancy the elision was decided on: materialize before the wiring below so InitResources runs once with the proxy in place.
		// IsRenderRedundant reads game-thread profile state, so off the game thread materialize conservatively.
		bool bMaterializedForNewParent = false;
		if (bSetParent && !GetInstanceRenderProxy() && Parent && (!IsInGameThread() || !IsRenderRedundant()))
		{
			bMaterializedForNewParent = InitializeRenderProxy(ERenderProxyInitMode::Deferred);
			if (bMaterializedForNewParent && !IsInGameThread())
			{
				// The wiring below is game-thread work: the frame-start drain repeats it with the proxy in place and flushes the dependents.
				QueueDeferredRenderProxyInitialization(this);
			}
		}
		if (bSetParent)
		{
			// The parameter arrays were last verified against the previous parent.
			bPendingFullRedundancyCheck = true;
		}

		// Overrides stashed or put back change whether the instance has a permutation, whatever the caller asked for
		if (bSetParent && (RecacheShaders || bEnforcedFinal))
		{
			// delete all the existing resources that may have previous parent as the owner
			if (StaticPermutationMaterialResources.Num() > 0)
			{
				FMaterialResourceDeferredDeletionArray ResourcesToFree;
				ResourcesToFree = MoveTemp(StaticPermutationMaterialResources);
				FMaterial::DeferredDeleteArray(ResourcesToFree);
				StaticPermutationMaterialResources.Reset();
			}
			InitStaticPermutation();
		}
		else
		{
			InitResources();
		}

		if (bSetParent)
		{
			if (bMaterializedForNewParent)
			{
				// Off the game thread the queued initialization flushes.
				if (IsInGameThread())
				{
					FlushFallbackProxyDependents();
				}
			}
			else
			{
				// A still proxy-less reparent leaves primitives holding the old parent chain's proxy: refresh the cached fallback draws.
				bool bRefreshFallbackDependents = false;
				{
					UE::TUniqueLock Lock(RenderProxyMutex);
					bRefreshFallbackDependents = !RenderProxy && bProvidedFallbackRenderProxy;
				}
				if (bRefreshFallbackDependents)
				{
					if (IsInGameThread())
					{
						FlushFallbackProxyDependents();
					}
					else
					{
						QueueDeferredFallbackDependentFlush(this);
					}
				}
			}
		}
	}

	if (bSetParent)
	{
		OnBaseMaterialSetEvent.Broadcast(this);
	}

#if WITH_EDITOR
	// Undo restores Parent without coming through here, PostTransacted covers it. Dynamic and transient instances are skipped, every
	// new one changes its final ancestor from null here, and none of them has descendants with static permutations to refresh.
	if (bSetParent && GIsEditor && IsInGameThread() && !IsA<UMaterialInstanceDynamic>() && GetPackage() != GetTransientPackage()
		&& (FindFinalAncestor() != FinalAncestorBefore || GetStaticParameterSource() != StaticParameterSourceBefore || FindFinalInstance() != nullptr))
	{
		MaterialInstance_Private::RefreshDescendantStaticPermutationRules(*this);
	}
#endif

	return bSetParent;
}

bool UMaterialInstance::SetVectorParameterByIndexInternal(int32 ParameterIndex, FLinearColor Value)
{
	FVectorParameterValue* ParameterValue = GameThread_FindParameterByIndex(VectorParameterValues, ParameterIndex);
	if (ParameterValue == nullptr)
	{
		return false;
	}

	if(ParameterValue->ParameterValue != Value)
	{
		ParameterValue->ParameterValue = Value;
		// Update the material instance data in the rendering thread.
		GameThread_UpdateMIParameter(this, *ParameterValue);
	}

	return true;
}

#if WITH_EDITORONLY_DATA
FMaterialInstanceParameterUpdateContext::FMaterialInstanceParameterUpdateContext(UMaterialInstance* InInstance, EMaterialInstanceClearParameterFlag InFlags)
	: Instance(InInstance)
	, bForceStaticPermutationUpdate(false)
{
	check(InInstance);
	EMaterialInstanceClearParameterFlag Flags = InFlags;
	if (EnumHasAnyFlags(Flags, EMaterialInstanceClearParameterFlag::Static))
	{
		// If we ask to clear static parameters, simply avoid copying them
		Flags &= ~EMaterialInstanceClearParameterFlag::Static;
	}
	else
	{
		InInstance->GetStaticParameterValues(StaticParameters);
	}

	BasePropertyOverrides = InInstance->BasePropertyOverrides;

	InInstance->ClearParameterValuesInternal(Flags);
}

FMaterialInstanceParameterUpdateContext::~FMaterialInstanceParameterUpdateContext()
{
	Instance->UpdateStaticPermutation(StaticParameters, BasePropertyOverrides, bForceStaticPermutationUpdate);
}

void FMaterialInstanceParameterUpdateContext::SetParameterValueEditorOnly(const FMaterialParameterInfo& ParameterInfo, const FMaterialParameterMetadata& Meta, EMaterialSetParameterValueFlags Flags)
{
	if (IsStaticMaterialParameter(Meta.Value.Type))
	{
		// Route static parameters to the static parameter set
		StaticParameters.SetParameterValue(ParameterInfo, Meta, Flags);
	}
	else
	{
		Instance->SetParameterValueInternal(ParameterInfo, Meta, Flags);
	}
}

void FMaterialInstanceParameterUpdateContext::SetForceStaticPermutationUpdate(bool bValue)
{
	bForceStaticPermutationUpdate = bValue;
}

void FMaterialInstanceParameterUpdateContext::SetBasePropertyOverrides(const FMaterialInstanceBasePropertyOverrides& InValue)
{
	BasePropertyOverrides = InValue;
}

void FMaterialInstanceParameterUpdateContext::SetMaterialLayers(const FMaterialLayersFunctions& InValue)
{
	StaticParameters.bHasMaterialLayers = true;
	StaticParameters.MaterialLayers = InValue.GetRuntime();
	StaticParameters.EditorOnly.MaterialLayers = InValue.EditorOnly;
	StaticParameters.Validate();
}
#endif // WITH_EDITORONLY_DATA

void UMaterialInstance::ReserveParameterValuesInternal(EMaterialParameterType Type, int32 Capacity)
{
	switch (Type)
	{
	case EMaterialParameterType::Scalar: ScalarParameterValues.Reserve(Capacity); break;
	case EMaterialParameterType::Vector: VectorParameterValues.Reserve(Capacity); break;
	case EMaterialParameterType::DoubleVector: DoubleVectorParameterValues.Reserve(Capacity); break;
	case EMaterialParameterType::Texture: TextureParameterValues.Reserve(Capacity); break;
	case EMaterialParameterType::TextureCollection: TextureCollectionParameterValues.Reserve(Capacity); break;
	case EMaterialParameterType::ParameterCollection: ParameterCollectionParameterValues.Reserve(Capacity); break;
	case EMaterialParameterType::Font: FontParameterValues.Reserve(Capacity); break;
	case EMaterialParameterType::RuntimeVirtualTexture: RuntimeVirtualTextureParameterValues.Reserve(Capacity); break;
	case EMaterialParameterType::SparseVolumeTexture: SparseVolumeTextureParameterValues.Reserve(Capacity); break;
	case EMaterialParameterType::ToonProfile: ToonProfileParameterValues.Reserve(Capacity); break;
	case EMaterialParameterType::MaterialCacheField: MaterialCacheFieldParameterValues.Reserve(Capacity); break;
	default: checkNoEntry();
	}
}

void UMaterialInstance::AddParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, const FMaterialParameterMetadata& Meta, EMaterialSetParameterValueFlags Flags)
{
	const bool bUseAtlas = EnumHasAnyFlags(Flags, EMaterialSetParameterValueFlags::SetCurveAtlas);
	const FMaterialParameterValue& Value = Meta.Value;
	FScalarParameterAtlasInstanceData AtlasData;
	switch (Value.Type)
	{
	case EMaterialParameterType::Scalar:
#if WITH_EDITORONLY_DATA
		if (bUseAtlas)
		{
			AtlasData.bIsUsedAsAtlasPosition = Meta.bUsedAsAtlasPosition;
			AtlasData.Atlas = Meta.ScalarAtlas;
			AtlasData.Curve = Meta.ScalarCurve;
		}
#endif // WITH_EDITORONLY_DATA
		ScalarParameterValues.Emplace(ParameterInfo, Value.AsScalar(), AtlasData);
		break;
	case EMaterialParameterType::Vector: VectorParameterValues.Emplace(ParameterInfo, Value.AsLinearColor()); break;
	case EMaterialParameterType::DoubleVector: DoubleVectorParameterValues.Emplace(ParameterInfo, Value.AsVector4d()); break;
	case EMaterialParameterType::Texture: TextureParameterValues.Emplace(ParameterInfo, Value.Texture); break;
	case EMaterialParameterType::TextureCollection: TextureCollectionParameterValues.Emplace(ParameterInfo, Value.TextureCollection); break;
	case EMaterialParameterType::ParameterCollection: ParameterCollectionParameterValues.Emplace(ParameterInfo, Value.ParameterCollection); break;
	case EMaterialParameterType::Font: FontParameterValues.Emplace(ParameterInfo, Value.Font.Value, Value.Font.Page); break;
	case EMaterialParameterType::RuntimeVirtualTexture: RuntimeVirtualTextureParameterValues.Emplace(ParameterInfo, Value.RuntimeVirtualTexture); break;
	case EMaterialParameterType::SparseVolumeTexture: SparseVolumeTextureParameterValues.Emplace(ParameterInfo, Value.SparseVolumeTexture); break;
	case EMaterialParameterType::ToonProfile: ToonProfileParameterValues.Emplace(ParameterInfo, Value.ToonProfile); break;
	case EMaterialParameterType::MaterialCacheField: MaterialCacheFieldParameterValues.Emplace(ParameterInfo, Value.MaterialCacheField); break;
	case EMaterialParameterType::StaticSwitch: break;
	default: checkNoEntry();
	}
}

void UMaterialInstance::SetParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, const FMaterialParameterMetadata& Meta, EMaterialSetParameterValueFlags Flags)
{
	const bool bUseAtlas = EnumHasAnyFlags(Flags, EMaterialSetParameterValueFlags::SetCurveAtlas);
	const FMaterialParameterValue& Value = Meta.Value;
	FScalarParameterAtlasInstanceData AtlasData;
	switch (Value.Type)
	{
	case EMaterialParameterType::Scalar:
#if WITH_EDITORONLY_DATA
		if (bUseAtlas)
		{
			AtlasData.bIsUsedAsAtlasPosition = Meta.bUsedAsAtlasPosition;
			AtlasData.Atlas = Meta.ScalarAtlas;
			AtlasData.Curve = Meta.ScalarCurve;
		}
#endif // WITH_EDITORONLY_DATA
		SetScalarParameterValueInternal(ParameterInfo, Value.AsScalar(), bUseAtlas, AtlasData);
		break;
	case EMaterialParameterType::Vector: SetVectorParameterValueInternal(ParameterInfo, Value.AsLinearColor()); break;
	case EMaterialParameterType::DoubleVector: SetDoubleVectorParameterValueInternal(ParameterInfo, Value.AsVector4d()); break;
	case EMaterialParameterType::Texture: SetTextureParameterValueInternal(ParameterInfo, Value.Texture); break;
	case EMaterialParameterType::TextureCollection: SetTextureCollectionParameterValueInternal(ParameterInfo, Value.TextureCollection); break;
	case EMaterialParameterType::Font: SetFontParameterValueInternal(ParameterInfo, Value.Font.Value, Value.Font.Page); break;
	case EMaterialParameterType::RuntimeVirtualTexture: SetRuntimeVirtualTextureParameterValueInternal(ParameterInfo, Value.RuntimeVirtualTexture); break;
	case EMaterialParameterType::SparseVolumeTexture: SetSparseVolumeTextureParameterValueInternal(ParameterInfo, Value.SparseVolumeTexture); break;
	case EMaterialParameterType::ToonProfile: SetToonProfileParameterValueInternal(ParameterInfo, Value.ToonProfile); break;
	case EMaterialParameterType::MaterialCacheField: SetMaterialCacheFieldParameterValueInternal(ParameterInfo, Value.MaterialCacheField); break;
	case EMaterialParameterType::ParameterCollection: SetParameterCollectionParameterValueInternal(ParameterInfo, Value.ParameterCollection); break;
	default: checkNoEntry();
	}
}

void UMaterialInstance::SetVectorParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, FLinearColor Value)
{
	LLM_SCOPE(ELLMTag::MaterialInstance);

	FVectorParameterValue* ParameterValue = GameThread_FindParameterByName(VectorParameterValues, ParameterInfo);

	bool bForceUpdate = false;
	if(!ParameterValue)
	{
		// If there's no element for the named parameter in array yet, add one.
		ParameterValue = new(VectorParameterValues) FVectorParameterValue;
		ParameterValue->ParameterInfo = ParameterInfo;
		ParameterValue->ExpressionGUID.Invalidate();
		bForceUpdate = true;
	}

	// Don't enqueue an update if it isn't needed
	if (bForceUpdate || ParameterValue->ParameterValue != Value)
	{
		ParameterValue->ParameterValue = Value;
		// Update the material instance data in the rendering thread.
		GameThread_UpdateMIParameter(this, *ParameterValue);
	}
}

void UMaterialInstance::SetDoubleVectorParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, FVector4d Value)
{
	LLM_SCOPE(ELLMTag::MaterialInstance);

	FDoubleVectorParameterValue* ParameterValue = GameThread_FindParameterByName(DoubleVectorParameterValues, ParameterInfo);

	bool bForceUpdate = false;
	if (!ParameterValue)
	{
		// If there's no element for the named parameter in array yet, add one.
		ParameterValue = new(DoubleVectorParameterValues) FDoubleVectorParameterValue;
		ParameterValue->ParameterInfo = ParameterInfo;
		ParameterValue->ExpressionGUID.Invalidate();
		bForceUpdate = true;
	}

	// Don't enqueue an update if it isn't needed
	if (bForceUpdate || ParameterValue->ParameterValue != Value)
	{
		ParameterValue->ParameterValue = Value;
		// Update the material instance data in the rendering thread.
		GameThread_UpdateMIParameter(this, *ParameterValue);
	}
}

bool UMaterialInstance::SetScalarParameterByIndexInternal(int32 ParameterIndex, float Value)
{
	FScalarParameterValue* ParameterValue = GameThread_FindParameterByIndex(ScalarParameterValues, ParameterIndex);
	if (ParameterValue == nullptr)
	{
		return false;
	}
	
	if(ParameterValue->ParameterValue != Value)
	{
		ParameterValue->ParameterValue = Value;
		// Update the material instance data in the rendering thread.
		GameThread_UpdateMIParameter(this, *ParameterValue);
	}

	return true;
}

void UMaterialInstance::SetScalarParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, float Value, bool bUseAtlas, FScalarParameterAtlasInstanceData AtlasData)
{
	LLM_SCOPE(ELLMTag::MaterialInstance);

	FScalarParameterValue* ParameterValue = GameThread_FindParameterByName(ScalarParameterValues, ParameterInfo);

	bool bForceUpdate = false;
	if(!ParameterValue)
	{
		// If there's no element for the named parameter in array yet, add one.
		ParameterValue = new(ScalarParameterValues) FScalarParameterValue;
		ParameterValue->ParameterInfo = ParameterInfo;
		ParameterValue->ExpressionGUID.Invalidate();
		bForceUpdate = true;
	}

	float ValueToSet = Value;
#if WITH_EDITORONLY_DATA
	if (bUseAtlas)
	{
		UCurveLinearColorAtlas* Atlas = Cast<UCurveLinearColorAtlas>(AtlasData.Atlas.Get());
		UCurveLinearColor* Curve = Cast<UCurveLinearColor>(AtlasData.Curve.Get());
		if (Atlas && Curve)
		{
			int32 Index = Atlas->GradientCurves.Find(Curve);
			if (Index != INDEX_NONE)
			{
				ValueToSet = (float)Index;
			}
		}
		ParameterValue->AtlasData = AtlasData;
	}
#endif // WITH_EDITORONLY_DATA

	// Don't enqueue an update if it isn't needed
	if (bForceUpdate || ParameterValue->ParameterValue != ValueToSet)
	{
		ParameterValue->ParameterValue = ValueToSet;
		// Update the material instance data in the rendering thread.
		GameThread_UpdateMIParameter(this, *ParameterValue);
	}
}

#if WITH_EDITOR
void UMaterialInstance::SetScalarParameterAtlasInternal(const FMaterialParameterInfo& ParameterInfo, FScalarParameterAtlasInstanceData AtlasData)
{
	FScalarParameterValue* ParameterValue = GameThread_FindParameterByName(ScalarParameterValues, ParameterInfo);

	if (ParameterValue)
	{
		ParameterValue->AtlasData = AtlasData;
		UCurveLinearColorAtlas* Atlas = Cast<UCurveLinearColorAtlas>(AtlasData.Atlas.Get());
		UCurveLinearColor* Curve = Cast<UCurveLinearColor>(AtlasData.Curve.Get());
		if (!Atlas || !Curve)
		{
			return;
		}
		int32 Index = Atlas->GradientCurves.Find(Curve);
		if (Index == INDEX_NONE)
		{
			return;
		}

		float NewValue = (float)Index;
		
		// Don't enqueue an update if it isn't needed
		if (ParameterValue->ParameterValue != NewValue)
		{
			ParameterValue->ParameterValue = NewValue;
			// Update the material instance data in the rendering thread.
			GameThread_UpdateMIParameter(this, *ParameterValue);
		}
	}
}
#endif

void UMaterialInstance::SetTextureParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, UTexture* Value)
{
	LLM_SCOPE(ELLMTag::MaterialInstance);

	if (Value)
	{
		Value->ConditionalPostLoad();
	}

	FTextureParameterValue* ParameterValue = GameThread_FindParameterByName(TextureParameterValues, ParameterInfo);

	bool bForceUpdate = false;
	if(!ParameterValue)
	{
		// If there's no element for the named parameter in array yet, add one.
		ParameterValue = new(TextureParameterValues) FTextureParameterValue;
		ParameterValue->ParameterInfo = ParameterInfo;
		ParameterValue->ExpressionGUID.Invalidate();
		bForceUpdate = true;
	}

	// Don't enqueue an update if it isn't needed
	if (bForceUpdate || ParameterValue->ParameterValue != Value)
	{
		// set as an ensure, because it is somehow possible to accidentally pass non-textures into here via blueprints...
		if (Value && ensureMsgf(Value->IsA(UTexture::StaticClass()), TEXT("Expecting a UTexture! Value='%s' class='%s'"), *Value->GetName(), *Value->GetClass()->GetName()))
		{
			ParameterValue->ParameterValue = Value;
			Value->AddToCluster(this, true);
			// Update the material instance data in the rendering thread.
			GameThread_UpdateMIParameter(this, *ParameterValue);

			// The set of textures (and their sampling scales) used by this instance has changed,
			// so the streaming-texture sampling cache must be rebuilt.
			CacheTexturesSamplingInfo();

#if WITH_EDITOR
			FObjectCacheEventSink::NotifyMaterialChanged_Concurrent(this);
#endif
		}
	}
}

void UMaterialInstance::SetTextureCollectionParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, UTextureCollection* Value)
{
	LLM_SCOPE(ELLMTag::MaterialInstance);

	if (Value)
	{
		Value->ConditionalPostLoad();
	}

	FTextureCollectionParameterValue* ParameterValue = GameThread_FindParameterByName(TextureCollectionParameterValues, ParameterInfo);

	bool bForceUpdate = false;
	if(!ParameterValue)
	{
		// If there's no element for the named parameter in array yet, add one.
		ParameterValue = new(TextureCollectionParameterValues) FTextureCollectionParameterValue;
		ParameterValue->ParameterInfo = ParameterInfo;
		ParameterValue->ExpressionGUID.Invalidate();
		bForceUpdate = true;
	}

	// Don't enqueue an update if it isn't needed
	if (bForceUpdate || ParameterValue->ParameterValue != Value)
	{
		// set as an ensure, because it is somehow possible to accidentally pass non-textures into here via blueprints...
		if (Value && ensureMsgf(Value->IsA(UTextureCollection::StaticClass()), TEXT("Expecting a UTextureCollection! Value='%s' class='%s'"), *Value->GetName(), *Value->GetClass()->GetName()))
		{
			ParameterValue->ParameterValue = Value;
			Value->AddToCluster(this, true);
			// Update the material instance data in the rendering thread.
			GameThread_UpdateMIParameter(this, *ParameterValue);

			// The textures of the collection are part of the streaming-texture sampling cache,
			// so it must be rebuilt for the new collection.
			CacheTexturesSamplingInfo();

#if WITH_EDITOR
			FObjectCacheEventSink::NotifyMaterialChanged_Concurrent(this);
#endif
		}		
	}
}

void UMaterialInstance::SetParameterCollectionParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, UMaterialParameterCollection* Value)
{
	LLM_SCOPE(ELLMTag::MaterialInstance);

	if (Value)
	{
		Value->ConditionalPostLoad();
	}

	FParameterCollectionParameterValue* ParameterValue = GameThread_FindParameterByName(ParameterCollectionParameterValues, ParameterInfo);

	bool bForceUpdate = false;
	if(!ParameterValue)
	{
		// If there's no element for the named parameter in array yet, add one.
		ParameterValue = new(ParameterCollectionParameterValues) FParameterCollectionParameterValue;
		ParameterValue->ParameterInfo = ParameterInfo;
		ParameterValue->ExpressionGUID.Invalidate();
		bForceUpdate = true;
	}

	// Don't enqueue an update if it isn't needed
	if (bForceUpdate || ParameterValue->ParameterValue != Value)
	{
		// set as an ensure, because it is somehow possible to accidentally pass non-parameters into here via blueprints...
		if (Value && ensureMsgf(Value->IsA(UMaterialParameterCollection::StaticClass()), TEXT("Expecting a UMaterialParameterCollection! Value='%s' class='%s'"), *Value->GetName(), *Value->GetClass()->GetName()))
		{
			ParameterValue->ParameterValue = Value;
			Value->AddToCluster(this, true);
			// Update the material instance data in the rendering thread.
			GameThread_UpdateMIParameter(this, *ParameterValue);

#if WITH_EDITOR
			FObjectCacheEventSink::NotifyMaterialChanged_Concurrent(this);
#endif
		}		
	}
}

void UMaterialInstance::SetRuntimeVirtualTextureParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, URuntimeVirtualTexture* Value)
{
	LLM_SCOPE(ELLMTag::MaterialInstance);

	if (Value)
	{
		Value->ConditionalPostLoad();
	}

	FRuntimeVirtualTextureParameterValue* ParameterValue = GameThread_FindParameterByName(RuntimeVirtualTextureParameterValues, ParameterInfo);

	bool bForceUpdate = false;
	if (!ParameterValue)
	{
		// If there's no element for the named parameter in array yet, add one.
		ParameterValue = new(RuntimeVirtualTextureParameterValues) FRuntimeVirtualTextureParameterValue;
		ParameterValue->ParameterInfo = ParameterInfo;
		ParameterValue->ExpressionGUID.Invalidate();
		bForceUpdate = true;
	}

	// Don't enqueue an update if it isn't needed
	if (bForceUpdate || ParameterValue->ParameterValue != Value)
	{
		// set as an ensure, because it is somehow possible to accidentally pass non-textures into here via blueprints...
		if (Value && ensureMsgf(Value->IsA(URuntimeVirtualTexture::StaticClass()), TEXT("Expecting a URuntimeVirtualTexture! Value='%s' class='%s'"), *Value->GetName(), *Value->GetClass()->GetName()))
		{
			ParameterValue->ParameterValue = Value;
			Value->AddToCluster(this, true);
			// Update the material instance data in the rendering thread.
			GameThread_UpdateMIParameter(this, *ParameterValue);

#if WITH_EDITOR
			FObjectCacheEventSink::NotifyMaterialChanged_Concurrent(this);
#endif
		}
	}
}

void UMaterialInstance::SetMaterialCacheFieldParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, UMaterialCacheField* Value)
{
	LLM_SCOPE(ELLMTag::MaterialInstance);

	if (Value)
	{
		Value->ConditionalPostLoad();
	}

	FMaterialCacheFieldParameterValue* ParameterValue = GameThread_FindParameterByName(MaterialCacheFieldParameterValues, ParameterInfo);

	bool bForceUpdate = false;
	if (!ParameterValue)
	{
		// If there's no element for the named parameter in array yet, add one.
		ParameterValue = new(MaterialCacheFieldParameterValues) FMaterialCacheFieldParameterValue;
		ParameterValue->ParameterInfo = ParameterInfo;
		ParameterValue->ExpressionGUID.Invalidate();
		bForceUpdate = true;
	}

	// Don't enqueue an update if it isn't needed
	if (bForceUpdate || ParameterValue->ParameterValue != Value)
	{
		ParameterValue->ParameterValue = Value;

		// Update the material instance data in the rendering thread.
		GameThread_UpdateMIParameter(this, *ParameterValue);

#if WITH_EDITOR
		FObjectCacheEventSink::NotifyMaterialChanged_Concurrent(this);
#endif
	}
}

void UMaterialInstance::SetSparseVolumeTextureParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, USparseVolumeTexture* Value)
{
	LLM_SCOPE(ELLMTag::MaterialInstance);

	if (Value)
	{
		Value->ConditionalPostLoad();
	}

	FSparseVolumeTextureParameterValue* ParameterValue = GameThread_FindParameterByName(SparseVolumeTextureParameterValues, ParameterInfo);

	bool bForceUpdate = false;
	if (!ParameterValue)
	{
		// If there's no element for the named parameter in array yet, add one.
		ParameterValue = new(SparseVolumeTextureParameterValues) FSparseVolumeTextureParameterValue;
		ParameterValue->ParameterInfo = ParameterInfo;
		ParameterValue->ExpressionGUID.Invalidate();
		bForceUpdate = true;
	}

	// Don't enqueue an update if it isn't needed
	if (bForceUpdate || ParameterValue->ParameterValue != Value)
	{
		// set as an ensure, because it is somehow possible to accidentally pass non-textures into here via blueprints...
		if (Value && ensureMsgf(Value->IsA(USparseVolumeTexture::StaticClass()), TEXT("Expecting a USparseVolumeTexture! Value='%s' class='%s'"), *Value->GetName(), *Value->GetClass()->GetName()))
		{
			ParameterValue->ParameterValue = Value;
			// Update the material instance data in the rendering thread.
			GameThread_UpdateMIParameter(this, *ParameterValue);

#if WITH_EDITOR
			FObjectCacheEventSink::NotifyMaterialChanged_Concurrent(this);
#endif
		}
	}
}

void UMaterialInstance::SetFontParameterValueInternal(const FMaterialParameterInfo& ParameterInfo,class UFont* FontValue,int32 FontPage)
{
	LLM_SCOPE(ELLMTag::MaterialInstance);

	if (FontValue)
	{
		FontValue->ConditionalPostLoad();
	}

	FFontParameterValue* ParameterValue = GameThread_FindParameterByName(FontParameterValues, ParameterInfo);

	bool bForceUpdate = false;
	if(!ParameterValue)
	{
			// If there's no element for the named parameter in array yet, add one.
			ParameterValue = new(FontParameterValues) FFontParameterValue;
			ParameterValue->ParameterInfo = ParameterInfo;
			ParameterValue->ExpressionGUID.Invalidate();
			bForceUpdate = true;
	}

	// Don't enqueue an update if it isn't needed
	if (bForceUpdate ||
		ParameterValue->FontValue != FontValue ||
		ParameterValue->FontPage != FontPage)
	{
		ParameterValue->FontValue = FontValue;
		ParameterValue->FontPage = FontPage;
		if (FontValue)
		{
			FontValue->AddToCluster(this, true);
		}
		// Update the material instance data in the rendering thread.
		GameThread_UpdateMIParameter(this, *ParameterValue);
	}
}

void UMaterialInstance::SetToonProfileParameterValueInternal(const FMaterialParameterInfo& ParameterInfo, class UToonProfile* Value)
{
	LLM_SCOPE(ELLMTag::MaterialInstance);

	if (Value)
	{
		Value->ConditionalPostLoad();
	}

	FToonProfileParameterValue* ParameterValue = GameThread_FindParameterByName(ToonProfileParameterValues, ParameterInfo);

	bool bForceUpdate = false;
	if (!ParameterValue)
	{
		ParameterValue = new(ToonProfileParameterValues) FToonProfileParameterValue;
		ParameterValue->ParameterInfo = ParameterInfo;
		ParameterValue->ExpressionGUID.Invalidate();
		bForceUpdate = true;
	}

	if (bForceUpdate || ParameterValue->ParameterValue != Value)
	{
		ParameterValue->ParameterValue = Value;
		if (Value)
		{
			Value->AddToCluster(this, true);
		}
		GameThread_UpdateMIParameter(this, *ParameterValue);

#if WITH_EDITOR
		FObjectCacheEventSink::NotifyMaterialChanged_Concurrent(this);
#endif
	}
}

void UMaterialInstance::ClearParameterValuesInternal(EMaterialInstanceClearParameterFlag Flags)
{
	bool bUpdateResource = false;
	if (EnumHasAnyFlags(Flags, EMaterialInstanceClearParameterFlag::Numeric))
	{
		ScalarParameterValues.Empty();
		VectorParameterValues.Empty();
		DoubleVectorParameterValues.Empty();
		ParameterCollectionParameterValues.Empty();
		ToonProfileParameterValues.Empty();
		MaterialCacheFieldParameterValues.Empty();
		bUpdateResource = true;
	}

	if (EnumHasAnyFlags(Flags, EMaterialInstanceClearParameterFlag::Texture))
	{
#if WITH_EDITOR
		ResetAllTextureParameterOverrides();
#endif
		TextureParameterValues.Empty();
		TextureCollectionParameterValues.Empty();
		RuntimeVirtualTextureParameterValues.Empty();
		SparseVolumeTextureParameterValues.Empty();
		FontParameterValues.Empty();
		bUpdateResource = true;
	}

	if (EnumHasAnyFlags(Flags, EMaterialInstanceClearParameterFlag::Static))
	{
		StaticParametersRuntime.Empty();
#if WITH_EDITORONLY_DATA
		// Or they come back when the instance stops having a final ancestor
		GetPartial<FMaterialInstanceBuildData>().FinalStash = FMaterialInstanceFinalStash();
		UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData();
		if (EditorOnly)
		{
			EditorOnly->StaticParameters.Empty();
		}
#endif // WITH_EDITORONLY_DATA
	}


	FMaterialInstanceRenderProxy* InRenderProxy = GetInstanceRenderProxy();
	if (InRenderProxy && bUpdateResource)
	{
		ENQUEUE_RENDER_COMMAND(FClearMIParametersCommand)(
			[InRenderProxy](FRHICommandList& RHICmdList)
			{
				InRenderProxy->RenderThread_ClearParameters();
			});
	}

#if WITH_EDITOR
	FObjectCacheEventSink::NotifyMaterialChanged_Concurrent(this);
#endif

	InitResources();
}

#if WITH_EDITOR
void UMaterialInstance::UpdateStaticPermutation(const FStaticParameterSet& NewParameters, FMaterialInstanceBasePropertyOverrides& NewBasePropertyOverrides, const bool bForceStaticPermutationUpdate /*= false*/, FMaterialUpdateContext* MaterialUpdateContext)
{
	UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData();
	FStaticParameterSet CompareParameters = NewParameters;

	TrimToOverriddenOnly(CompareParameters.StaticSwitchParameters);
	TrimToOverriddenOnly(CompareParameters.EditorOnly.StaticComponentMaskParameters);

	// Check to see if the material layers being assigned match values from the parent
	if (CompareParameters.bHasMaterialLayers && Parent)
	{
		FMaterialLayersFunctions ParentLayers;
		if (Parent->GetMaterialLayers(ParentLayers))
		{
			if (FMaterialLayersFunctions::MatchesParent(
				CompareParameters.MaterialLayers,
				CompareParameters.EditorOnly.MaterialLayers,
				ParentLayers,
				ParentLayers.EditorOnly))
			{
				CompareParameters.bHasMaterialLayers = false;
				CompareParameters.MaterialLayers.Empty();
			}
		}
	}

	const FStaticParameterSet CurrentParameters = GetStaticParameters();
	const FMaterialInstanceBasePropertyOverrides CurrentBasePropertyOverrides = BasePropertyOverrides;
	const bool bShouldEnforceFinal = EditorOnly && !bIsStaticMeshUsagePreview && (FindFinalAncestor() || GetPartial<FMaterialInstanceBuildData>().FinalStash.bValid);

	// An external update context defers descendant recaching. Cancel their pending caches before inherited inputs change,
	// so a getter in that interval cannot translate the new inputs under a previously captured shader map id.
	if (CurrentParameters != CompareParameters || CurrentBasePropertyOverrides != NewBasePropertyOverrides || bForceStaticPermutationUpdate || bShouldEnforceFinal)
	{
		FMaterialAsyncCacheTracker::Get().CancelForEdit(*this);
	}

	// Below a final ancestor, or with overrides stashed for one, the new overrides are stored and go through EnforceFinal like
	// those found at load. What it leaves is what the instance renders with and is compared from here on.
	bool bEnforcedFinal = false;
	if (bShouldEnforceFinal)
	{
		StaticParametersRuntime = CompareParameters.GetRuntime();
		EditorOnly->StaticParameters = CompareParameters.EditorOnly;
		BasePropertyOverrides = NewBasePropertyOverrides;
		bEnforcedFinal = EnforceFinal();
		CompareParameters = GetStaticParameters();
	}
	else
	{
		BasePropertyOverrides = NewBasePropertyOverrides;
	}

	const bool bParamsHaveChanged = CurrentParameters != CompareParameters;
	const bool bBasePropertyOverridesHaveChanged = CurrentBasePropertyOverrides != BasePropertyOverrides;

	//Ensure our cached base property overrides are up to date.
	UpdateOverridableBaseProperties();

	const bool bHasBasePropertyOverrides = HasOverridenBaseProperties();

	const bool bWantsStaticPermutationResource = Parent && (!CompareParameters.IsEmpty() || bHasBasePropertyOverrides);
	// EnforceFinal can rekey layer parameter values without changing the static parameters
	const bool bRecacheShaders = (bHasStaticPermutationResource != bWantsStaticPermutationResource) || bParamsHaveChanged || (bBasePropertyOverridesHaveChanged && bWantsStaticPermutationResource) || bForceStaticPermutationUpdate || bEnforcedFinal;

	if (bRecacheShaders)
	{
		FMaterialAsyncCacheTracker::FResourceCacheScope ResourceCacheScope(*this);
		FMaterialAsyncCacheTracker::Get().PrepareForResourceCache(*this);

		// This will flush the rendering thread which is necessary before changing bHasStaticPermutationResource, since the RT is reading from that directly
		FlushRenderingCommands();

		// Before the static parameters change, and also when bHasStaticPermutationResource turns off and no new cache supersedes them.
		CancelPendingStaticPermutationCaches(StaticPermutationMaterialResources);

		// A forced update gives the instance a permutation of its own, which a final ancestor does not allow
		bHasStaticPermutationResource = bWantsStaticPermutationResource || (bForceStaticPermutationUpdate && (bIsStaticMeshUsagePreview || !FindFinalAncestor()));
		StaticParametersRuntime = CompareParameters.GetRuntime();
		// A cooked instance has no editor only data
		if (EditorOnly)
		{
			EditorOnly->StaticParameters = CompareParameters.EditorOnly;
		}

		// An instance that was redundant with its parent has no render proxy, as PostLoad leaves one whose overrides are all stashed
		if (!GetInstanceRenderProxy() && Parent && !IsRenderRedundant() && InitializeRenderProxy(ERenderProxyInitMode::Deferred))
		{
			FlushFallbackProxyDependents();
		}

		UpdateCachedData();
		CacheResourceShadersForRendering(EMaterialShaderPrecompileMode::None);
		RecacheUniformExpressions(true);

		ValidateStaticPermutationAllowed();
	}

	// Not all base property overrides trigger a static permutation but changing them still requires render state recreation.
	const bool bAddToUpdateContext = bRecacheShaders || bBasePropertyOverridesHaveChanged;

	if (bAddToUpdateContext)
	{
		if (MaterialUpdateContext != nullptr)
		{
			MaterialUpdateContext->AddMaterialInstance(this);
		}
		else
		{
			// The update context will make sure any dependent MI's with static parameters get recompiled
			FMaterialUpdateContext LocalMaterialUpdateContext(FMaterialUpdateContext::EOptions::RecreateRenderStates);
			LocalMaterialUpdateContext.AddMaterialInstance(this);
		}
	}
}

void UMaterialInstance::SetPermutationParameters(const FStaticParameterSet& InParameters, FMaterialInstanceBasePropertyOverrides& InBasePropertyOverrides)
{
	UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData();
	FStaticParameterSet NewParameters = InParameters;

	TrimToOverriddenOnly(NewParameters.StaticSwitchParameters);
	TrimToOverriddenOnly(NewParameters.EditorOnly.StaticComponentMaskParameters);
	
	BasePropertyOverrides = InBasePropertyOverrides;

	UpdateOverridableBaseProperties();

	StaticParametersRuntime = NewParameters.GetRuntime();
	EditorOnly->StaticParameters = NewParameters.EditorOnly;
}

TSoftObjectPtr<UObject> UMaterialInstance::GetEnumerationObject(int32 Index) const
{
	const TArray<TSoftObjectPtr<UObject>>& EnumerationObjects = GetPartial<FMaterialInstanceBuildData>().EnumerationObjects;
	if (EnumerationObjects.IsValidIndex(Index) && !EnumerationObjects[Index].IsNull())
	{
		return EnumerationObjects[Index];
	}
	if (UMaterialInstance* ParentInstance = Cast<UMaterialInstance>(Parent))
	{
		return ParentInstance->GetEnumerationObject(Index);
	}
	return TSoftObjectPtr<UObject>();
}

void UMaterialInstance::GetReferencedTexturesAndOverrides(TSet<const UTexture*>& InOutTextures) const
{
	for (UObject* UsedObject : GetDefaultTextures())
	{
		if (const UTexture* UsedTexture = Cast<UTexture>(UsedObject))
		{
			InOutTextures.Add(UsedTexture);
		}
	}

	// Loop on all override parameters, since child MICs might not override some parameters of parent MICs.
	const UMaterialInstance* MaterialInstance = this;
	while (MaterialInstance)
	{
		for (const FTextureParameterValue& TextureParam : MaterialInstance->TextureParameterValues)
		{
			if (TextureParam.ParameterValue)
			{
				InOutTextures.Add(TextureParam.ParameterValue);
			}
		}
		MaterialInstance = Cast<UMaterialInstance>(MaterialInstance->Parent);
	}
}

void UMaterialInstance::UpdateCachedData()
{
	// Overridden for MIC/MID
#if WITH_EDITOR
	CacheTexturesSamplingInfo();
#endif
}

void UMaterialInstance::UpdateReferencedDefaultTextures()
{
	const FStaticParameterSet& LocalStaticParameters = GetStaticParameters();
	if (bHasStaticPermutationResource || LocalStaticParameters.bHasMaterialLayers)
	{
		const FMaterialCachedExpressionData& UsedCachedData = GetCachedExpressionData();
		ReferencedDefaultTextures = UsedCachedData.EditorOnlyData->EditorReferencedDefaultTextures;
	}
	else
	{
		ReferencedDefaultTextures.Empty();
	}
}

void UMaterialInstance::UpdateStaticPermutation(const FStaticParameterSet& NewParameters, FMaterialUpdateContext* MaterialUpdateContext)
{
	UpdateStaticPermutation(NewParameters, BasePropertyOverrides, false, MaterialUpdateContext);
}

void UMaterialInstance::UpdateStaticPermutation(FMaterialUpdateContext* MaterialUpdateContext)
{
	// Force the update, since we aren't technically changing anything
	UpdateStaticPermutation(GetStaticParameters(), BasePropertyOverrides, true, MaterialUpdateContext);
}

void UMaterialInstance::CleanupTextureOverrides()
{
	SCOPE_CYCLE_COUNTER(STAT_MaterialInstance_CleanStaleTextureOverrides)

	// This affects only hand authored MaterialInstanceConstants. Subclasses (landscape
	// per-component MICs, etc.) carry parameters injected by code that never appear in 
	// the material graph, so graph reachability is not a valid usage test for them.
	if (!FMaterialEditorBridge::GetReachableMaterialParameters || GetClass() != UMaterialInstanceConstant::StaticClass())
	{
		return;
	}

	// Static switches stashed for a final ancestor come back when it is cleared, and can reach textures the current ones do not.
	// The switches of the parents apply to this instance too. Bounded walk, a corrupt parent chain can loop.
	TArray<UMaterialInstance const*, TInlineAllocator<8>> VisitedInstances;
	for (UMaterialInstance const* Instance = this; Instance && !VisitedInstances.Contains(Instance); Instance = Cast<UMaterialInstance>(Instance->Parent))
	{
		VisitedInstances.Add(Instance);
		if (Instance->HasStashedStaticPermutationOverrides())
		{
			return;
		}
	}

	bool bHasTextureOverride = false;
	for (const FTextureParameterValue& Param : TextureParameterValues)
	{
		if (Param.ParameterValue)
		{
			bHasTextureOverride = true;
			break;
		}
	}

	if (!bHasTextureOverride)
	{
		return;
	}

	UMaterial* BaseMaterial = GetMaterial();
	if (!BaseMaterial || BaseMaterial->IsDefaultMaterial())
	{
		return;
	}

	TArray<FMaterialParameterInfo> ReachableParameters;
	FMaterialEditorBridge::GetReachableMaterialParameters(BaseMaterial, this, ReachableParameters);

	TextureParameterValues.RemoveAll([this, &ReachableParameters](const FTextureParameterValue& Param)
	{
		const bool bStale = Param.ParameterValue
			// Layer/blend parameter visibility isn't reliably reported by the graph walk.
			&& Param.ParameterInfo.Association == EMaterialParameterAssociation::GlobalParameter
			&& !ReachableParameters.Contains(Param.ParameterInfo);

		if (bStale)
		{
			UE_LOGF(LogMaterial, Display, "%ls: removing stale texture override '%ls' (-> %ls) on save.",
				*GetPathName(), *Param.ParameterInfo.Name.ToString(), *Param.ParameterValue->GetPathName());
		}

		return bStale;
	});
}

void UMaterialInstance::UpdateParameterNames()
{
	bool bDirty = UpdateParameters();

	// Atleast 1 parameter changed, initialize parameters
	if (bDirty)
	{
		InitResources();
	}
}

#endif // WITH_EDITOR

void UMaterialInstance::RecacheUniformExpressions(bool bRecreateUniformBuffer) const
{	
	CacheMaterialInstanceUniformExpressions(this, bRecreateUniformBuffer);
}

#if WITH_EDITOR
void UMaterialInstance::PreEditChange(FProperty* PropertyAboutToChange)
{
	// Cancel rather than finish caches still pending after PostLoad: this can be called after the change. See
	// FMaterialAsyncCacheTracker::CancelForEdit.
	FMaterialAsyncCacheTracker::Get().CancelForEdit(*this);

	Super::PreEditChange(PropertyAboutToChange);

	if (PropertyAboutToChange != nullptr && PropertyAboutToChange->GetFName() == GET_MEMBER_NAME_CHECKED(UMaterialInstance, Parent))
	{
		ParentBeforeEdit = Parent;
	}
}

namespace MaterialInstance_Private
{
	/**
	 * Enforces the final rule on every loaded strict descendant of InInstance after its final flag or parent changed, then recomputes
	 * their static permutations. Their overrides are stashed or put back, and the load time warning is repeated.
	 * Open instance editors are rebuilt so their override rows lock or unlock.
	 */
	static void RefreshDescendantStaticPermutationRules(UMaterialInstance& InInstance)
	{
		struct FDescendant
		{
			UMaterialInstance* Instance = nullptr;
			int32 Depth = 0;
		};
		TArray<FDescendant> Descendants;

		for (TObjectIterator<UMaterialInstance> It(RF_ClassDefaultObject); It; ++It)
		{
			UMaterialInstance* Candidate = *It;
			// Cooked instances have no editor only static parameters to recompute, their cooked state applies at load
			if (Candidate == &InInstance || !Candidate->GetEditorOnlyData() || Candidate->GetPackage()->HasAnyPackageFlags(PKG_FilterEditorOnly))
			{
				continue;
			}

			// Bounded walk, a corrupt parent chain can loop
			TArray<UMaterialInstance const*, TInlineAllocator<8>> Visited;
			for (UMaterialInstance const* Ancestor = Cast<UMaterialInstance>(Candidate->Parent); Ancestor && !Visited.Contains(Ancestor); Ancestor = Cast<UMaterialInstance>(Ancestor->Parent))
			{
				Visited.Add(Ancestor);
				if (Ancestor == &InInstance)
				{
					Descendants.Add({ Candidate, Visited.Num() });
					break;
				}
			}
		}

		// A default update context flushes rendering and recreates the render state of every component
		if (Descendants.IsEmpty())
		{
			return;
		}

		// Parents first, a child caches its base properties from its parent's
		Descendants.Sort([](FDescendant const& A, FDescendant const& B) { return A.Depth < B.Depth; });

		// EnforceFinal rewrites inherited inputs before UpdateStaticPermutation can observe the change.
		FMaterialAsyncCacheTracker::Get().CancelForEdit(InInstance);

		{
			FMaterialUpdateContext UpdateContext;
			for (FDescendant const& Descendant : Descendants)
			{
				// Parents first matters here too, a descendant inherits the layer stack its parent is left with
				const bool bEnforcedFinal = Descendant.Instance->EnforceFinal();

				// Not forced, a forced update gives an instance a permutation even when it has no overrides
				FMaterialInstanceBasePropertyOverrides DescendantOverrides = Descendant.Instance->BasePropertyOverrides;
				Descendant.Instance->UpdateStaticPermutation(Descendant.Instance->GetStaticParameters(), DescendantOverrides, false, &UpdateContext);
				Descendant.Instance->ValidateStaticPermutationAllowed();

				// The update above only sees a change of permutation, the layer parameter values can have been rekeyed without one
				if (bEnforcedFinal)
				{
					Descendant.Instance->UpdateCachedData();
					Descendant.Instance->RecacheUniformExpressions(true);
					UpdateContext.AddMaterialInstance(Descendant.Instance);
				}
			}
		}

		if (FMaterialEditorBridge::RebuildMaterialInstanceEditors)
		{
			FMaterialEditorBridge::RebuildMaterialInstanceEditors(InInstance.GetMaterial());
		}
	}
}

void UMaterialInstance::RefreshDescendantsAfterFinalChange()
{
	MaterialInstance_Private::RefreshDescendantStaticPermutationRules(*this);
}

void UMaterialInstance::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	// Done before anything else (Super broadcasts OnObjectPropertyChanged) so nothing sees a parent that SetParentInternal would refuse, such as a cycle.
	if (ParentBeforeEdit.IsSet())
	{
		UMaterialInterface* RequestedParent = Parent;
		UMaterialInterface* PreviousParent = ParentBeforeEdit.GetValue();
		ParentBeforeEdit.Reset();

		if (RequestedParent != PreviousParent && !GIsTransacting)
		{
			// SetParentInternal does nothing when the parent is unchanged, and keeps the previous parent when it refuses the new one.
			Parent = PreviousParent;

			FMaterialUpdateContext UpdateContext;
			if (UMaterialInstanceConstant* InstanceConstant = Cast<UMaterialInstanceConstant>(this))
			{
				InstanceConstant->SetParentEditorOnly(RequestedParent);
			}
			else
			{
				SetParentInternal(RequestedParent, true);
			}
		}
	}

	Super::PostEditChangeProperty(PropertyChangedEvent);

	// Compared by property, the material instance editor forwards events for its own bFinal copy, which it applies through CopyToSourceInstance
	if (PropertyChangedEvent.MemberProperty && PropertyChangedEvent.MemberProperty == StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMaterialInstance, bFinal)))
	{
		RefreshDescendantsAfterFinalChange();
	}

	// Ensure that the ReferencedTextureGuids array is up to date.
	if (GIsEditor)
	{
		UpdateLightmassTextureTracking();
	}

	if (PropertyChangedEvent.MemberProperty != nullptr && PropertyChangedEvent.MemberProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMaterial, NaniteOverrideMaterial))
	{
		// Update primitives that might depend on the nanite override material.
		FGlobalComponentRecreateRenderStateContext RecreateComponentsRenderState;
	}

	if (PropertyChangedEvent.MemberProperty != nullptr && PropertyChangedEvent.MemberProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMaterialInstance, Parent))
	{
		ValidateStaticPermutationAllowed();
		if (bDisallowStaticParameterPermutations && bHasStaticPermutationResource)
		{
			UE_LOGF(LogMaterial, Warning,
				"Material instance '%ls': removed static switch/base property/usage flag overrides because parent '%ls' does not allow new shader permutations.",
				*GetName(), *GetPathNameSafe(Parent));

			RemovePermutationOverrides();
		}

	}

	// If BLEND_TranslucentColoredTransmittance is selected while Substrate is not enabled, force BLEND_Translucent blend mode
	if (!Substrate::IsSubstrateEnabled())
	{
		SanitizeBlendMode(BlendMode);
		SanitizeBlendMode(BasePropertyOverrides.BlendMode);
	}

	PropagateDataToMaterialProxy();

	InitResources();

	// Force UpdateStaticPermutation when change type is Redirected as this probably means a Material or MaterialInstance parent asset was deleted.
	const bool bForceStaticPermutationUpdate = IsA(UMaterialInstanceConstant::StaticClass()) && PropertyChangedEvent.ChangeType == EPropertyChangeType::Redirected;
	if (bForceStaticPermutationUpdate)
	{
		// This can run before UMaterial::PostEditChangeProperty has a chance to run, so explicitly call UpdateCachedExpressionData here
		UMaterial* BaseMaterial = GetMaterial();
		if (BaseMaterial && !BaseMaterial->GetPackage()->HasAnyPackageFlags(PKG_Cooked))
		{
			BaseMaterial->UpdateCachedExpressionData();
		}
	}
	UpdateStaticPermutation(GetStaticParameters(), BasePropertyOverrides, bForceStaticPermutationUpdate);

	// To avoid unnecessary work, don't apply to child instances and RVT during interactive edits.
	if ((PropertyChangedEvent.ChangeType & EPropertyChangeType::Interactive) == 0)
	{
		RecacheMaterialInstanceUniformExpressions(this, false);

		if (GIsEditor)
		{
			// Brute force all flush virtual textures if this material writes to any runtime virtual texture.
			if (WritesToRuntimeVirtualTexture() || GetCachedExpressionData().bHasMaterialCacheOutput)
			{
				ENQUEUE_RENDER_COMMAND(FlushVTCommand)([](FRHICommandListImmediate& RHICmdList)
				{
					GetRendererModule().FlushVirtualTextureCache();
				});
			}
		}

		// The edit is done, so the caches its notifications cancelled can begin again: those of this instance if UpdateStaticPermutation
		// did not recache them, and those of the instances inheriting from it.
		FMaterialAsyncCacheTracker::Get().RecacheCancelledFor(*this);
	}

	UpdateCachedData();
}

void UMaterialInstance::PreEditUndo()
{
	Super::PreEditUndo();
	StaticStateBeforeUndo.Emplace(FStaticStateBeforeUndo{ GetStaticParameters(), BasePropertyOverrides });
}

void UMaterialInstance::PostEditUndo()
{
	TOptional<FStaticStateBeforeUndo> StaticStateBefore = MoveTemp(StaticStateBeforeUndo);
	StaticStateBeforeUndo.Reset();

	Super::PostEditUndo();

	// The transaction restores the static state and bHasStaticPermutationResource in place, so the UpdateStaticPermutation in
	// PostEditChangeProperty compares them with themselves and keeps the shaders compiled for the undone state.
	// Static parameter set equality ignores layer guids, which dependent instances' layer index remaps are built from.
	const FStaticParameterSet RestoredStaticParameters = GetStaticParameters();
	if (StaticStateBefore.IsSet()
		&& (StaticStateBefore->StaticParameters != RestoredStaticParameters
			|| StaticStateBefore->StaticParameters.EditorOnly.MaterialLayers.LayerGuids != RestoredStaticParameters.EditorOnly.MaterialLayers.LayerGuids
			|| StaticStateBefore->BasePropertyOverrides != BasePropertyOverrides))
	{
		FMaterialUpdateContext UpdateContext;
		InitStaticPermutation(EMaterialShaderPrecompileMode::None);
		RecacheUniformExpressions(true);
		// PostEditChangeProperty tracked the textures of the permutation it kept
		UpdateLightmassTextureTracking();
		// Dependent instances rebuild their cached data, including their layer index remaps, when the context completes
		UpdateContext.AddMaterialInstance(this);
	}
}

bool UMaterialInstance::Modify(bool bAlwaysMarkDirty)
{
	// The editor only static parameters, layer stack included, must be recorded with the runtime ones or undo restores only half of them
	if (UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData())
	{
		EditorOnly->Modify(bAlwaysMarkDirty);
	}
	return Super::Modify(bAlwaysMarkDirty);
}

void UMaterialInstance::PostTransacted(const FTransactionObjectEvent& TransactionEvent)
{
	Super::PostTransacted(TransactionEvent);

	// PostEditUndo gets no property change event naming bFinal or Parent, the transaction event does
	if (TransactionEvent.GetEventType() != ETransactionObjectEventType::UndoRedo)
	{
		return;
	}
	TArray<FName> const& ChangedProperties = TransactionEvent.GetChangedProperties();
	if (ChangedProperties.Contains(GET_MEMBER_NAME_CHECKED(UMaterialInstance, bFinal)) || ChangedProperties.Contains(GET_MEMBER_NAME_CHECKED(UMaterialInstance, Parent)))
	{
		MaterialInstance_Private::RefreshDescendantStaticPermutationRules(*this);
	}
}

#endif // WITH_EDITOR


bool UMaterialInstance::UpdateLightmassTextureTracking()
{
	bool bTexturesHaveChanged = false;
#if WITH_EDITOR
	TArray<UTexture*> UsedTextures;
	TArray<FGuid>& ReferencedTextureGuids = GetPartial<FMaterialInstanceBuildData>().ReferencedTextureGuids;
	
	GetUsedTextures(UsedTextures);
	if (UsedTextures.Num() != ReferencedTextureGuids.Num())
	{
		bTexturesHaveChanged = true;
		// Just clear out all the guids and the code below will
		// fill them back in...
		ReferencedTextureGuids.Empty(UsedTextures.Num());
		ReferencedTextureGuids.AddZeroed(UsedTextures.Num());
	}
	
	for (int32 CheckIdx = 0; CheckIdx < UsedTextures.Num(); CheckIdx++)
	{
		UTexture* Texture = UsedTextures[CheckIdx];
		if (Texture)
		{
			if (ReferencedTextureGuids[CheckIdx] != Texture->GetLightingGuid())
			{
				ReferencedTextureGuids[CheckIdx] = Texture->GetLightingGuid();
				bTexturesHaveChanged = true;
			}
		}
		else
		{
			if (ReferencedTextureGuids[CheckIdx] != FGuid(0,0,0,0))
			{
				ReferencedTextureGuids[CheckIdx] = FGuid(0,0,0,0);
				bTexturesHaveChanged = true;
			}
		}
	}
#endif // WITH_EDITOR

	return bTexturesHaveChanged;
}


bool UMaterialInstance::GetCastShadowAsMasked() const
{
	if (LightmassSettings.bOverrideCastShadowAsMasked)
	{
		return LightmassSettings.bCastShadowAsMasked;
	}

	if (Parent)
	{
		return Parent->GetCastShadowAsMasked();
	}

	return false;
}

float UMaterialInstance::GetEmissiveBoost() const
{
	if (LightmassSettings.bOverrideEmissiveBoost)
	{
		return LightmassSettings.EmissiveBoost;
	}

	if (Parent)
	{
		return Parent->GetEmissiveBoost();
	}

	return 1.0f;
}

float UMaterialInstance::GetDiffuseBoost() const
{
	if (LightmassSettings.bOverrideDiffuseBoost)
	{
		return LightmassSettings.DiffuseBoost;
	}

	if (Parent)
	{
		return Parent->GetDiffuseBoost();
	}

	return 1.0f;
}

float UMaterialInstance::GetExportResolutionScale() const
{
	if (LightmassSettings.bOverrideExportResolutionScale)
	{
		return FMath::Clamp(LightmassSettings.ExportResolutionScale, .1f, 10.0f);
	}

	if (Parent)
	{
		return FMath::Clamp(Parent->GetExportResolutionScale(), .1f, 10.0f);
	}

	return 1.0f;
}

#if WITH_EDITOR
bool UMaterialInstance::GetGroupSortPriority(const FString& InGroupName, int32& OutSortPriority) const
{
	// @TODO: This needs to handle overridden functions, layers and blends
	const UMaterial* BaseMaterial = GetMaterial();
	if (BaseMaterial && BaseMaterial->GetGroupSortPriority(InGroupName, OutSortPriority))
	{
		return true;
	}

	return false;
}
bool UMaterialInstance::GetTexturesInPropertyChain(EMaterialProperty InProperty, TArray<UTexture*>& OutTextures,  
	TArray<FName>* OutTextureParamNames, struct FStaticParameterSet* InStaticParameterSet,
	ERHIFeatureLevel::Type InFeatureLevel, EMaterialQualityLevel::Type InQuality)
{
	if (Parent != NULL)
	{
		TArray<FName> LocalTextureParamNames;
		bool bResult = Parent->GetTexturesInPropertyChain(InProperty, OutTextures, &LocalTextureParamNames, InStaticParameterSet, InFeatureLevel, InQuality);
		if (LocalTextureParamNames.Num() > 0)
		{
			// Check textures set in parameters as well...
			for (int32 TPIdx = 0; TPIdx < LocalTextureParamNames.Num(); TPIdx++)
			{
				UTexture* ParamTexture = NULL;
				if (GetTextureParameterValue(LocalTextureParamNames[TPIdx], ParamTexture) == true)
				{
					if (ParamTexture != NULL)
					{
						OutTextures.AddUnique(ParamTexture);
					}
				}

				if (OutTextureParamNames != NULL)
				{
					OutTextureParamNames->AddUnique(LocalTextureParamNames[TPIdx]);
				}
			}
		}
		return bResult;
	}
	return false;
}
#endif // WITH_EDITOR

void UMaterialInstance::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	Super::GetResourceSizeEx(CumulativeResourceSize);

	if (bHasStaticPermutationResource)
	{
		for (FMaterialResource* CurrentResource : StaticPermutationMaterialResources)
		{
			CurrentResource->GetResourceSizeEx(CumulativeResourceSize);
		}
	}

	if (GetInstanceRenderProxy())
	{
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(sizeof(FMaterialInstanceRenderProxy));
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(ScalarParameterValues.Num() * sizeof(THashedMaterialParameterMap<float>::TNamedParameter));
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(VectorParameterValues.Num() * sizeof(THashedMaterialParameterMap<FLinearColor>::TNamedParameter));
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(DoubleVectorParameterValues.Num() * sizeof(THashedMaterialParameterMap<FVector4d>::TNamedParameter));
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(TextureParameterValues.Num() * sizeof(THashedMaterialParameterMap<const UTexture*>::TNamedParameter));
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(RuntimeVirtualTextureParameterValues.Num() * sizeof(THashedMaterialParameterMap<const URuntimeVirtualTexture*>::TNamedParameter));
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(SparseVolumeTextureParameterValues.Num() * sizeof(THashedMaterialParameterMap<const USparseVolumeTexture*>::TNamedParameter));
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(ToonProfileParameterValues.Num() * sizeof(THashedMaterialParameterMap<const UToonProfile*>::TNamedParameter));
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(MaterialCacheFieldParameterValues.Num() * sizeof(THashedMaterialParameterMap<const UMaterialCacheField*>::TNamedParameter));
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(FontParameterValues.Num() * sizeof(THashedMaterialParameterMap<const UTexture*>::TNamedParameter));
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(ParameterCollectionParameterValues.Num() * sizeof(THashedMaterialParameterMap<const UMaterialParameterCollection*>::TNamedParameter));

		// Record space for hash tables as well..
		if (ScalarParameterValues.Num()) CumulativeResourceSize.AddDedicatedSystemMemoryBytes(FDefaultSparseSetAllocator::GetNumberOfHashBuckets(ScalarParameterValues.Num()) * sizeof(uint16));
		if (VectorParameterValues.Num()) CumulativeResourceSize.AddDedicatedSystemMemoryBytes(FDefaultSparseSetAllocator::GetNumberOfHashBuckets(VectorParameterValues.Num()) * sizeof(uint16));
		if (DoubleVectorParameterValues.Num()) CumulativeResourceSize.AddDedicatedSystemMemoryBytes(FDefaultSparseSetAllocator::GetNumberOfHashBuckets(DoubleVectorParameterValues.Num()) * sizeof(uint16));
		if (TextureParameterValues.Num()) CumulativeResourceSize.AddDedicatedSystemMemoryBytes(FDefaultSparseSetAllocator::GetNumberOfHashBuckets(TextureParameterValues.Num()) * sizeof(uint16));
		if (RuntimeVirtualTextureParameterValues.Num()) CumulativeResourceSize.AddDedicatedSystemMemoryBytes(FDefaultSparseSetAllocator::GetNumberOfHashBuckets(RuntimeVirtualTextureParameterValues.Num()) * sizeof(uint16));
		if (SparseVolumeTextureParameterValues.Num()) CumulativeResourceSize.AddDedicatedSystemMemoryBytes(FDefaultSparseSetAllocator::GetNumberOfHashBuckets(SparseVolumeTextureParameterValues.Num()) * sizeof(uint16));
		if (ToonProfileParameterValues.Num()) CumulativeResourceSize.AddDedicatedSystemMemoryBytes(FDefaultSparseSetAllocator::GetNumberOfHashBuckets(ToonProfileParameterValues.Num()) * sizeof(uint16));
		if (MaterialCacheFieldParameterValues.Num()) CumulativeResourceSize.AddDedicatedSystemMemoryBytes(FDefaultSparseSetAllocator::GetNumberOfHashBuckets(MaterialCacheFieldParameterValues.Num()) * sizeof(uint16));
		if (FontParameterValues.Num()) CumulativeResourceSize.AddDedicatedSystemMemoryBytes(FDefaultSparseSetAllocator::GetNumberOfHashBuckets(FontParameterValues.Num()) * sizeof(uint16));
		if (ParameterCollectionParameterValues.Num()) CumulativeResourceSize.AddDedicatedSystemMemoryBytes(FDefaultSparseSetAllocator::GetNumberOfHashBuckets(ParameterCollectionParameterValues.Num()) * sizeof(uint16));
	}
}

FPostProcessMaterialNode* FindExistingBlendablePostProcessNode(const FFinalPostProcessSettings& Dest, const UMaterialInterface* Material, const UMaterial* Base)
{
	EBlendableLocation Location = Material->GetBlendableLocation(Base);
	int32 Priority = Material->GetBlendablePriority(Base);

	FBlendableEntry* Iterator = nullptr;

	for (FPostProcessMaterialNode* DataPtr = Dest.BlendableManager.IterateBlendables<FPostProcessMaterialNode>(Iterator); DataPtr; DataPtr = Dest.BlendableManager.IterateBlendables<FPostProcessMaterialNode>(Iterator))
	{
		// Only consider materials that are set as blendable
		if (DataPtr->GetIsBlendable() && DataPtr->GetLocation() == Location && DataPtr->GetPriority() == Priority && DataPtr->GetMaterialInterface()->GetMaterial() == Base)
		{
			return DataPtr;
		}
	}

	return nullptr;
}

void UMaterialInstance::AllMaterialsCacheResourceShadersForRendering(bool bUpdateProgressDialog, bool bCacheAllRemainingShaders)
{
#if WITH_EDITOR
	FScopedSlowTask SlowTask(100.f, NSLOCTEXT("Engine", "CacheMaterialInstanceShadersMessage", "Caching material instance shaders"), true);
	if (bUpdateProgressDialog)
	{
		SlowTask.Visibility = ESlowTaskVisibility::ForceVisible;
		SlowTask.MakeDialog();
	}
#endif // WITH_EDITOR

	TArray<UObject*> MaterialInstanceArray;
	GetObjectsOfClass(UMaterialInstance::StaticClass(), MaterialInstanceArray, true, RF_ClassDefaultObject, EInternalObjectFlags::None);
	float TaskIncrement = (float)100.0f / MaterialInstanceArray.Num();

#if WITH_EDITOR
	// Begin every instance first so their translation DDC lookups overlap, then finish them as the lookups complete.
	const EMaterialShaderPrecompileMode PrecompileMode = bCacheAllRemainingShaders ? EMaterialShaderPrecompileMode::Default : EMaterialShaderPrecompileMode::None;
	TArray<FMaterialResourceDeferredDeletionArray> ResourcesToFree;
	ResourcesToFree.SetNum(MaterialInstanceArray.Num());

	MaterialTranslation::CacheMaterialsForBulkRecompile(MaterialInstanceArray.Num(), 0,
		[&MaterialInstanceArray, &ResourcesToFree, PrecompileMode](int32 InstanceIndex)
		{
			((UMaterialInstance*)MaterialInstanceArray[InstanceIndex])->BeginCacheResourceShadersForRendering(PrecompileMode, ResourcesToFree[InstanceIndex]);
		},
		[&MaterialInstanceArray, &ResourcesToFree, &SlowTask, bUpdateProgressDialog, TaskIncrement](int32 InstanceIndex)
		{
			((UMaterialInstance*)MaterialInstanceArray[InstanceIndex])->FinishCacheResourceShadersForRendering();
			FMaterial::DeferredDeleteArray(ResourcesToFree[InstanceIndex]);

			if (bUpdateProgressDialog)
			{
				SlowTask.EnterProgressFrame(TaskIncrement);
			}
		});
#else
	for (UObject* MaterialInstanceObj : MaterialInstanceArray)
	{
		UMaterialInstance* MaterialInstance = (UMaterialInstance*)MaterialInstanceObj;

		MaterialInstance->CacheResourceShadersForRendering(bCacheAllRemainingShaders ? EMaterialShaderPrecompileMode::Default : EMaterialShaderPrecompileMode::None);
	}
#endif // WITH_EDITOR
}


bool UMaterialInstance::IsChildOf(const UMaterialInterface* ParentMaterialInterface) const
{
	const UMaterialInterface* Material = this;

	while (Material != ParentMaterialInterface && Material != nullptr)
	{
		const UMaterialInstance* MaterialInstance = Cast<const UMaterialInstance>(Material);
		Material = (MaterialInstance != nullptr) ? ToRawPtr(MaterialInstance->Parent) : nullptr;
	}

	return (Material != nullptr);
}


/**
	Properties of the base material. Can now be overridden by instances.
*/

uint64 UMaterialInstance::GetBasePropertyOverridesHash() const
{
	check(IsInGameThread());

	const UMaterial* Mat = GetMaterial();
	check(Mat);

	FXxHash64Builder Hash;
	bool bHasOverrides = false;
	
	auto GetPropertyOverrideHash = [&](auto InstanceValue, auto MatValue, const FString &HashString)
	{
		bool bOverridden = false;
		if constexpr(std::is_floating_point_v<decltype(InstanceValue)>)
		{
			bOverridden = !FMath::IsNearlyEqual(InstanceValue, MatValue);
		}
		else
		{
			bOverridden = InstanceValue != MatValue;
		}
		
		if (bOverridden)
		{
			Hash.Update(*HashString, HashString.NumBytesWithoutNull());
			Hash.Update(reinterpret_cast<const uint8*>(&InstanceValue), sizeof(InstanceValue));
			bHasOverrides = true;
		}
	};

	GetPropertyOverrideHash(GetOpacityMaskClipValue(), Mat->GetOpacityMaskClipValue(), TEXT("bOverride_OpacityMaskClipValue"));
	GetPropertyOverrideHash(GetBlendMode(), Mat->GetBlendMode(), TEXT("bOverride_BlendMode"));
	GetPropertyOverrideHash(GetShadingModels(), Mat->GetShadingModels(), TEXT("bOverride_ShadingModel"));
	GetPropertyOverrideHash(GetTranslucencyLightingMode(), Mat->GetTranslucencyLightingMode(), TEXT("bOverride_TranslucencyLightingMode"));
	GetPropertyOverrideHash(IsTwoSided(), Mat->IsTwoSided(), TEXT("bOverride_TwoSided"));
	GetPropertyOverrideHash(IsThinSurface(), Mat->IsThinSurface(), TEXT("bOverride_bIsThinSurface"));
	GetPropertyOverrideHash(IsDitheredLODTransition(), Mat->IsDitheredLODTransition(), TEXT("bOverride_DitheredLODTransition"));
	GetPropertyOverrideHash(GetCastDynamicShadowAsMasked(), Mat->GetCastDynamicShadowAsMasked(), TEXT("bOverride_CastDynamicShadowAsMasked"));
	GetPropertyOverrideHash(IsTranslucencyWritingVelocity(), Mat->IsTranslucencyWritingVelocity(), TEXT("bOverride_OutputTranslucentVelocity"));
	GetPropertyOverrideHash(HasPixelAnimation(), Mat->HasPixelAnimation(), TEXT("bOverride_bHasPixelAnimation"));
	GetPropertyOverrideHash(IsTessellationEnabled(), Mat->IsTessellationEnabled(), TEXT("bOverride_bEnableTessellation"));
	GetPropertyOverrideHash(GetDisplacementScaling(), Mat->GetDisplacementScaling(), TEXT("bOverride_DisplacementScaling"));
	GetPropertyOverrideHash(IsDisplacementFadeEnabled(), Mat->IsDisplacementFadeEnabled(), TEXT("bOverride_bEnableDisplacementFade"));
	GetPropertyOverrideHash(GetDisplacementFadeRange(), Mat->GetDisplacementFadeRange(), TEXT("bOverride_DisplacementFadeRange"));
	GetPropertyOverrideHash(GetMaxWorldPositionOffsetDisplacement(), Mat->GetMaxWorldPositionOffsetDisplacement(), TEXT("bOverride_MaxWorldPositionOffsetDisplacement"));
	GetPropertyOverrideHash(IsCompatibleWithLumenCardSharing(), Mat->IsCompatibleWithLumenCardSharing(), TEXT("bOverride_CompatibleWithLumenCardSharing"));
	GetPropertyOverrideHash(GetUsageFlags(), Mat->GetUsageFlags(), TEXT("bOverride_UsageFlags"));

	if (bHasOverrides)
	{
		return Hash.Finalize().Hash;
	}
	else
	{
		return 0u;
	}
}

bool UMaterialInstance::HasOverridenBaseProperties() const
{
	const UMaterial* Material = GetMaterial_Concurrent();
	if (!Parent || !Material || Material->bUsedAsSpecialEngineMaterial)
	{
		return false;
	}

	// Note that we only return true for BaseProperties that need to trigger a static permutation.
	// Must match FMaterialInstanceBasePropertyOverrides::IsPermutingOverride.
	return
		GetBlendMode() != Parent->GetBlendMode() ||
		GetShadingModels() != Parent->GetShadingModels() ||
		GetTranslucencyLightingMode() != Parent->GetTranslucencyLightingMode() ||
		IsTwoSided() != Parent->IsTwoSided() ||
		IsThinSurface() != Parent->IsThinSurface() ||
		IsDitheredLODTransition() != Parent->IsDitheredLODTransition() ||
		GetCastDynamicShadowAsMasked() != Parent->GetCastDynamicShadowAsMasked() ||
		IsTranslucencyWritingVelocity() != Parent->IsTranslucencyWritingVelocity() ||
		HasPixelAnimation() != Parent->HasPixelAnimation() ||
		IsTessellationEnabled() != Parent->IsTessellationEnabled() ||
		!FMath::IsNearlyEqual(GetOpacityMaskClipValue(), Parent->GetOpacityMaskClipValue()) ||
		GetUsageFlags() != Parent->GetUsageFlags();
}

#if WITH_EDITOR
FString UMaterialInstance::GetBasePropertyOverrideString() const
{
	FString BasePropString;
	if (HasOverridenBaseProperties())
	{
		// Only append information for the BaseProperties that cause a static permutation and are checked in HasOverridenBaseProperties().
		BasePropString.Appendf(TEXT("bOverride_OpacityMaskClipValue_%d, "), !FMath::IsNearlyEqual(GetOpacityMaskClipValue(), Parent->GetOpacityMaskClipValue()));
		BasePropString.Appendf(TEXT("bOverride_BlendMode_%d, "), (GetBlendMode() != Parent->GetBlendMode()));
		BasePropString.Appendf(TEXT("bOverride_ShadingModel_%d, "), (GetShadingModels() != Parent->GetShadingModels()));
		BasePropString.Appendf(TEXT("bOverride_TranslucencyLightingMode_%d, "), (GetTranslucencyLightingMode() != Parent->GetTranslucencyLightingMode()));
		BasePropString.Appendf(TEXT("bOverride_TwoSided_%d, "), (IsTwoSided() != Parent->IsTwoSided()));
		BasePropString.Appendf(TEXT("bOverride_bIsThinSurface_%d, "), (IsThinSurface() != Parent->IsThinSurface()));
		BasePropString.Appendf(TEXT("bOverride_DitheredLODTransition_%d, "), (IsDitheredLODTransition() != Parent->IsDitheredLODTransition()));
		BasePropString.Appendf(TEXT("bOverride_CastDynamicShadowAsMasked_%d, "), (GetCastDynamicShadowAsMasked() != Parent->GetCastDynamicShadowAsMasked()));
		BasePropString.Appendf(TEXT("bOverride_OutputTranslucentVelocity_%d "), (IsTranslucencyWritingVelocity() != Parent->IsTranslucencyWritingVelocity()));
		BasePropString.Appendf(TEXT("bOverride_bHasPixelAnimation_%d "), (HasPixelAnimation() != Parent->HasPixelAnimation()));
		BasePropString.Appendf(TEXT("bOverride_bEnableTessellation_%d "), (IsTessellationEnabled() != Parent->IsTessellationEnabled()));
		BasePropString.Appendf(TEXT("bOverride_UsageFlags_%d "), (GetUsageFlags() != Parent->GetUsageFlags()));
	}
	return BasePropString;
}
#endif

float UMaterialInstance::GetOpacityMaskClipValue() const
{
	return OpacityMaskClipValue;
}

bool UMaterialInstance::GetCastDynamicShadowAsMasked() const
{
	return bCastDynamicShadowAsMasked;
}

EBlendMode UMaterialInstance::GetBlendMode() const
{
	return BlendMode;
}

FMaterialShadingModelField UMaterialInstance::GetShadingModels() const
{
	return ShadingModels;
}

ETranslucencyLightingMode UMaterialInstance::GetTranslucencyLightingMode() const
{
	return TranslucencyLightingMode;
}

bool UMaterialInstance::IsShadingModelFromMaterialExpression() const
{
	return bIsShadingModelFromMaterialExpression;
}

bool UMaterialInstance::IsTwoSided() const
{
	return TwoSided;
}

bool UMaterialInstance::IsThinSurface() const
{
	return bIsThinSurface;
}

bool UMaterialInstance::IsTranslucencyWritingVelocity() const
{
	return bOutputTranslucentVelocity && IsTranslucentBlendMode(GetBlendMode());
}

bool UMaterialInstance::IsTranslucencyVelocityFromDepth() const
{
	return Parent ? Parent->IsTranslucencyVelocityFromDepth() : false;
}

bool UMaterialInstance::IsDitheredLODTransition() const
{
	return DitheredLODTransition;
}

FDisplacementScaling UMaterialInstance::GetDisplacementScaling() const
{
	return DisplacementScaling;
}

bool UMaterialInstance::IsDisplacementFadeEnabled() const
{
	return bEnableDisplacementFade;
}

FDisplacementFadeRange UMaterialInstance::GetDisplacementFadeRange() const
{
	return DisplacementFadeRange;
}

float UMaterialInstance::GetMaxWorldPositionOffsetDisplacement() const
{
	return MaxWorldPositionOffsetDisplacement;
}

bool UMaterialInstance::ShouldAlwaysEvaluateWorldPositionOffset() const
{
	return Parent ? Parent->ShouldAlwaysEvaluateWorldPositionOffset() : false;
}

bool UMaterialInstance::IsDeferredDecal() const
{
	return Parent ? Parent->IsDeferredDecal() : false;
}

bool UMaterialInstance::IsUIMaterial() const
{
	return Parent ? Parent->IsUIMaterial() : false;
}

bool UMaterialInstance::IsPostProcessMaterial() const
{
	return Parent ? Parent->IsPostProcessMaterial() : false;
}

bool UMaterialInstance::IsLightFunctionMaterial() const
{
	return Parent ? Parent->IsLightFunctionMaterial() : false;
}

bool UMaterialInstance::HasPixelAnimation() const
{
	return bHasPixelAnimation;
}

bool UMaterialInstance::IsMasked() const
{
	return IsMaskedBlendMode(GetBlendMode()) || (IsTranslucentOnlyBlendMode(GetBlendMode()) && GetCastDynamicShadowAsMasked());
}

bool UMaterialInstance::IsCompatibleWithLumenCardSharing() const
{
	return bCompatibleWithLumenCardSharing;
}

USubsurfaceProfile* UMaterialInstance::GetSubsurfaceProfile_Internal() const
{
	checkSlow(IsInGameThread());
	if (bOverrideSubsurfaceProfile)
	{
		return SubsurfaceProfile;
	}

	// go up the chain if possible
	return Parent ? Parent->GetSubsurfaceProfile_Internal() : 0;
}

USubsurfaceProfile* UMaterialInstance::GetSubsurfaceProfileRoot_Internal() const
{
	// Return the subsurface profile form the root material to create named parameters.
	checkSlow(IsInGameThread());
	return Parent ? Parent->GetSubsurfaceProfileRoot_Internal() : 0;
}

uint32 UMaterialInstance::NumSubsurfaceProfileRoot_Internal() const
{
	// Return the subsurface profile count form the root material.
	checkSlow(IsInGameThread());
	return Parent ? Parent->NumSubsurfaceProfileRoot_Internal() : 0;
}

USubsurfaceProfile* UMaterialInstance::GetSubsurfaceProfileRoot_Internal(uint32 Index) const
{
	// Return the Subsurface profile from the root material.
	checkSlow(IsInGameThread());
	return Parent ? Parent->GetSubsurfaceProfileRoot_Internal(Index) : 0;
}

USubsurfaceProfile* UMaterialInstance::GetSubsurfaceProfileOverride_Internal() const
{
	// Return the possible override for all the instance, but root material always return null as no override since in this case the material Profile itself will be used.
	// The single overriden SSSProbile will overide all the Probile from the root material.
	checkSlow(IsInGameThread());
	if (bOverrideSubsurfaceProfile)
	{
		return SubsurfaceProfile;
	}
	return Parent ? Parent->GetSubsurfaceProfileOverride_Internal() : 0;
}

uint32 UMaterialInstance::NumSpecularProfile_Internal() const
{
	// Return the specular profile count form the root material.
	checkSlow(IsInGameThread());
	return Parent ? Parent->NumSpecularProfile_Internal() : 0;
}

USpecularProfile* UMaterialInstance::GetSpecularProfile_Internal(uint32 Index) const
{
	// Return the Specular profile from the root material.
	checkSlow(IsInGameThread());

	return Parent ? Parent->GetSpecularProfile_Internal(Index) : 0;
}

USpecularProfile* UMaterialInstance::GetSpecularProfileOverride_Internal() const
{
	// Recursively look for override among the ancestors
	USpecularProfile* Out = nullptr;
	if (bOverrideSpecularProfile && SpecularProfileOverride)
	{
		Out = SpecularProfileOverride;
	}
	else if (Parent)
	{
		Out = Parent->GetSpecularProfileOverride_Internal();
	}
	return Out;
}

uint32 UMaterialInstance::NumToonProfile_Internal() const
{
	// Return the toon profile count form the root material.
	checkSlow(IsInGameThread());
	return MaterialInstanceToonProfiles.Num();
}

UToonProfile* UMaterialInstance::GetToonProfile_Internal(uint32 Index) const
{
	// Return the Toon profile from the root material.
	checkSlow(IsInGameThread());
	check(Index < uint32(MaterialInstanceToonProfiles.Num()));
	return MaterialInstanceToonProfiles[Index].ToonProfile;
}

const FDefaultToonProfileEntry* UMaterialInstance::GetToonProfileEntry_Internal(uint32 Index) const
{
	// Return the Toon profile from the root material.
	checkSlow(IsInGameThread());
	check(Index < uint32(MaterialInstanceToonProfiles.Num()));
	return &MaterialInstanceToonProfiles[Index];
}

UToonProfile* UMaterialInstance::GetToonProfileOverride_Internal() const
{
	return nullptr;
}

bool UMaterialInstance::CastsRayTracedShadows() const
{
	//#dxr_todo: do per material instance override?
	return Parent ? Parent->CastsRayTracedShadows() : true;
}

bool UMaterialInstance::IsTessellationEnabled() const
{
	return bEnableTessellation;
}

bool UMaterialInstance::HasSubstrateRoughnessTracking() const
{
	return Parent ? Parent->HasSubstrateRoughnessTracking() : true;
}

/** Checks to see if an input property should be active, based on the state of the material */
bool UMaterialInstance::IsPropertyActive(EMaterialProperty InProperty) const
{
	const UMaterial* Material = GetMaterial();
	return Material ? Material->IsPropertyActiveInDerived(InProperty, this) : false;
}

bool UMaterialInstance::HasStaticParameters() const
{
	if (!StaticParametersRuntime.IsEmpty())
	{
		return true;
	}
#if WITH_EDITOR
	const UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData();
	if (EditorOnly && !EditorOnly->StaticParameters.IsEmpty())
	{
		return true;
	}
#endif // WITH_EDITOR
	return false;
}

FStaticParameterSet UMaterialInstance::GetStaticParameters() const
{
	FStaticParameterSet Result;
	Result.GetRuntime() = StaticParametersRuntime;
#if WITH_EDITORONLY_DATA
	const UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData();
	if (EditorOnly)
	{
		Result.EditorOnly = EditorOnly->StaticParameters;
	}
#endif // WITH_EDITORONLY_DATA
	return Result;
}

#if WITH_EDITOR
int32 UMaterialInstance::CompilePropertyEx( class FMaterialCompiler* Compiler, const FGuid& AttributeID )
{
	return Parent ? Parent->CompilePropertyEx(Compiler, AttributeID) : INDEX_NONE;
}

bool UMaterialInstance::TryGetUsedTexturesInCookCache(TArray<TObjectPtr<UObject>>& OutTextures)
{
	OutTextures.Empty();
	const UMaterial* BaseMaterial = GetMaterial_Concurrent();

	if (!BaseMaterial || BaseMaterial->IsDefaultMaterial())
	{
		return false;
	}

	const FMaterialCachedExpressionData& UsedCachedData = GetCachedExpressionData();
	TArray<const FMaterialResource*, TInlineAllocator<4>> MatchedResources = GetCookedCacheMaterialResources();

	for (const FMaterialResource* CurrentResource : MatchedResources)
	{
		const FMaterialUniformView CurrentSet = CurrentResource->GetUniforms();
		for (int32 TypeIndex = 0; TypeIndex < NumMaterialTextureParameterTypes; ++TypeIndex)
		{
			for (int32 TextureIndex = 0; TextureIndex < CurrentSet.GetNumTextures((EMaterialTextureParameterType)TypeIndex); ++TextureIndex)
			{
				const FMaterialTextureParameterInfo& Parameter = CurrentSet.GetTextureParameter((EMaterialTextureParameterType)TypeIndex, TextureIndex);
				FMaterialParameterMetadata SourceValue;
				bool bIsOverriden = false;

				// Do not add overriden default textures
				for (int32 ParamTypeIdx = (int32)EMaterialParameterType::Texture; (ParamTypeIdx <= (int32)EMaterialParameterType::SparseVolumeTexture) && !bIsOverriden; ++ParamTypeIdx)
				{
					bIsOverriden |= GetParameterValue((EMaterialParameterType)ParamTypeIdx, Parameter.ParameterInfo, SourceValue, EMaterialGetParameterValueFlags::CheckInstanceOverrides);
				}

				if (!bIsOverriden && UsedCachedData.EditorOnlyData->EditorReferencedDefaultTextures.IsValidIndex(Parameter.TextureIndex))
				{
					OutTextures.AddUnique(UsedCachedData.EditorOnlyData->EditorReferencedDefaultTextures[Parameter.TextureIndex]);
				}
			}
		}
	}

	const bool bValidCompilationOutput = MatchedResources.Num() > 0;
	return bValidCompilationOutput;
}

const FStaticParameterSetEditorOnlyData& UMaterialInstance::GetEditorOnlyStaticParameters() const
{
	const UMaterialInstanceEditorOnlyData* EditorOnly = GetEditorOnlyData();
	return EditorOnly->StaticParameters;
}
#endif // WITH_EDITOR

void UMaterialInstance::GetLightingGuidChain(bool bIncludeTextures, TArray<FGuid>& OutGuids) const
{
#if WITH_EDITOR
	if (bIncludeTextures)
	{
		FinishPendingShaderMaps();
		OutGuids.Append(GetPartial<FMaterialInstanceBuildData>().ReferencedTextureGuids);
	}
	if (Parent)
	{
		Parent->GetLightingGuidChain(bIncludeTextures, OutGuids);
	}
	Super::GetLightingGuidChain(bIncludeTextures, OutGuids);
#endif
}

#if WITH_EDITOR
void UMaterialInstance::OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext)
{
	Super::OnCookEvent(CookEvent, CookContext);
	if (CookEvent == UE::Cook::ECookEvent::PlatformCookDependencies && CookContext.IsCooking())
	{
		// @TODO : Remove any duplicate data from parent? Aims at improving change propagation (if controlled by parent)
		const ITargetPlatform* TargetPlatform = CookContext.GetTargetPlatform();
		check(TargetPlatform);
		TArray<FMaterialResourceForCooking>* Resources = GetPartial<FMaterialInterfaceCookData>().CachedMaterialResourcesForCooking.Find(TargetPlatform);
		UE::MaterialInterface::Private::RecordMaterialDependenciesForCook(CookContext,
			Resources ? *Resources : TArray<FMaterialResourceForCooking>());

		UMaterialInterface* EffectiveParent = Parent ? Parent.Get() : UMaterial::GetDefaultMaterial(MD_Surface);
		if (EffectiveParent && EffectiveParent->GetPackage() != GetPackage())
		{
			CookContext.AddLoadBuildDependency(UE::Cook::FCookDependency::TransitiveBuild(
				EffectiveParent->GetPackage()->GetFName()));
		}

		// PostLoad recalculates atlas-position scalars from the atlas and the curve without tracking the reads. The curve
		// is usually its own asset, not part of the atlas package.
		const FName OwnPackageName = GetPackage()->GetFName();
		for (const FScalarParameterValue& ScalarParam : ScalarParameterValues)
		{
			if (ScalarParam.AtlasData.bIsUsedAsAtlasPosition)
			{
				const FName AtlasPackageName = ScalarParam.AtlasData.Atlas.ToSoftObjectPath().GetLongPackageFName();
				const FName CurvePackageName = ScalarParam.AtlasData.Curve.ToSoftObjectPath().GetLongPackageFName();
				for (const FName PackageName : { AtlasPackageName, CurvePackageName })
				{
					if (!PackageName.IsNone() && PackageName != OwnPackageName)
					{
						CookContext.AddLoadBuildDependency(UE::Cook::FCookDependency::Package(PackageName));
					}
				}
			}
		}

		// A static permutation compiles its own shader map. Declare directly every package the shader map depends on.
		// Each material in the parent chain, and the functions and parameter collections it uses.
		if (bHasStaticPermutationResource)
		{
			UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();
			TArray<FName, TInlineAllocator<16>> DependencyPackages;
			auto AddPackageOf = [&OwnPackageName, &DependencyPackages](const UObject* Object)
			{
				if (Object)
				{
					const FName PackageName = Object->GetPackage()->GetFName();
					if (PackageName != OwnPackageName)
					{
						DependencyPackages.AddUnique(PackageName);
					}
				}
			};

			TSet<const UMaterialInterface*, DefaultKeyFuncs<const UMaterialInterface*>, TInlineSetAllocator<8>> VisitedAncestors;
			for (const UMaterialInterface* Ancestor = EffectiveParent; Ancestor;)
			{
				bool bAlreadyVisited = false;
				VisitedAncestors.Add(Ancestor, &bAlreadyVisited);
				if (bAlreadyVisited)
				{
					break;
				}
				AddPackageOf(Ancestor);
				const UMaterialInstance* AncestorInstance = Cast<UMaterialInstance>(Ancestor);
				Ancestor = AncestorInstance ? AncestorInstance->Parent.Get() : nullptr;
			}

			const FMaterialCachedExpressionData& ExpressionData = GetCachedExpressionData();
			for (const FMaterialFunctionInfo& Info : ExpressionData.FunctionInfos)
			{
				AddPackageOf(Info.Function);
			}
			for (const FMaterialParameterCollectionInfo& Info : ExpressionData.ParameterCollectionInfos)
			{
				AddPackageOf(Info.ParameterCollection);
			}

			for (FName DependencyPackage : DependencyPackages)
			{
				CookContext.AddLoadBuildDependency(UE::Cook::FCookDependency::Package(DependencyPackage));
			}
		}
	}
}
#endif


bool UMaterialInstance::CalculateTexturesSamplingInfo(UTexture* Texture, FTextureSamplingInfo& OutTextureSamplingInfo) const
{
	const bool bResultIsValid = Super::CalculateTexturesSamplingInfo(Texture, OutTextureSamplingInfo);
	if (!bResultIsValid && Parent)
	{
		return Parent->CalculateTexturesSamplingInfo(Texture, OutTextureSamplingInfo);
	}
	return bResultIsValid;
}

float UMaterialInstance::GetTextureDensity(FName TextureName, const struct FMeshUVChannelInfo& UVChannelData) const
{
	ensure(UVChannelData.bInitialized);

	const float Density = Super::GetTextureDensity(TextureName, UVChannelData);
	
	// If it is not handled by this instance, try the parent
	if (!Density && Parent)
	{
		return Parent->GetTextureDensity(TextureName, UVChannelData);
	}
	return Density;
}

bool UMaterialInstance::Equivalent(const UMaterialInstance* CompareTo) const
{
	if (Parent != CompareTo->Parent || 
		PhysMaterial != CompareTo->PhysMaterial ||
		bOverrideSubsurfaceProfile != CompareTo->bOverrideSubsurfaceProfile ||
		BasePropertyOverrides != CompareTo->BasePropertyOverrides ||
		NaniteOverrideMaterial.bEnableOverride != CompareTo->NaniteOverrideMaterial.bEnableOverride ||
		NaniteOverrideMaterial.GetOverrideMaterial() != CompareTo->NaniteOverrideMaterial.GetOverrideMaterial()
		)
	{
		return false;
	}

	if (!CompareValueArraysByExpressionGUID(TextureParameterValues, CompareTo->TextureParameterValues))
	{
		return false;
	}
	if (!CompareValueArraysByExpressionGUID(ScalarParameterValues, CompareTo->ScalarParameterValues))
	{
		return false;
	}
	if (!CompareValueArraysByExpressionGUID(VectorParameterValues, CompareTo->VectorParameterValues))
	{
		return false;
	}
	if (!CompareValueArraysByExpressionGUID(DoubleVectorParameterValues, CompareTo->DoubleVectorParameterValues))
	{
		return false;
	}
	if (!CompareValueArraysByExpressionGUID(RuntimeVirtualTextureParameterValues, CompareTo->RuntimeVirtualTextureParameterValues))
	{
		return false;
	}
	if (!CompareValueArraysByExpressionGUID(SparseVolumeTextureParameterValues, CompareTo->SparseVolumeTextureParameterValues))
	{
		return false;
	}
	if (!CompareValueArraysByExpressionGUID(ToonProfileParameterValues, CompareTo->ToonProfileParameterValues))
	{
		return false;
	}
	if (!CompareValueArraysByExpressionGUID(MaterialCacheFieldParameterValues, CompareTo->MaterialCacheFieldParameterValues))
	{
		return false;
	}
	if (!CompareValueArraysByExpressionGUID(FontParameterValues, CompareTo->FontParameterValues))
	{
		return false;
	}
	if (!CompareValueArraysByExpressionGUID(ParameterCollectionParameterValues, CompareTo->ParameterCollectionParameterValues))
	{
		return false;
	}
	const FStaticParameterSet LocalStaticParameters = GetStaticParameters();
	if (!LocalStaticParameters.Equivalent(CompareTo->GetStaticParameters()))
	{
		return false;
	}

	return true;
}

bool UMaterialInstance::HasAnyParameterOverride() const
{
	// Keep this array list in sync with AreParameterOverridesValueRedundant() - a type missing here reads as "no override" and the elision gate silently drops its updates.
	return
		!TextureParameterValues.IsEmpty()
		|| !ScalarParameterValues.IsEmpty()
		|| !VectorParameterValues.IsEmpty()
		|| !DoubleVectorParameterValues.IsEmpty()
		|| !RuntimeVirtualTextureParameterValues.IsEmpty()
		|| !SparseVolumeTextureParameterValues.IsEmpty()
		|| !TextureCollectionParameterValues.IsEmpty()
		|| !UserSceneTextureOverrides.IsEmpty()
		|| !FontParameterValues.IsEmpty()
		|| !ParameterCollectionParameterValues.IsEmpty()
		|| !ToonProfileParameterValues.IsEmpty()
		|| !MaterialCacheFieldParameterValues.IsEmpty();
}

bool UMaterialInstance::IsRedundant() const
{
	if (!Parent)
	{
		return false;
	}

	if (HasAnyParameterOverride())
	{
		return false;
	}

	if (!AreNonParameterOverridesRedundant())
	{
		return false;
	}

	return true;
}

bool UMaterialInstance::IsRenderRedundant() const
{
	if (!Parent)
	{
		return false;
	}

	if (HasAnyParameterOverride())
	{
		return false;
	}

	if (!AreRenderRelevantNonParameterOverridesRedundant())
	{
		return false;
	}

	return true;
}

bool UMaterialInstance::AreNonParameterOverridesRedundant() const
{
	if (!AreRenderRelevantNonParameterOverridesRedundant())
	{
		return false;
	}

	// Physical materials never reach the renderer; they only matter to the descriptor and cook consumers of IsRedundant().
	if (GetPhysicalMaterial() != Parent->GetPhysicalMaterial())
	{
		return false;
	}
	for (int32 i = 0; i < EPhysicalMaterialMaskColor::MAX; ++i)
	{
		if (GetPhysicalMaterialFromMap(i) != Parent->GetPhysicalMaterialFromMap(i))
		{
			return false;
		}
	}

	return true;
}

bool UMaterialInstance::AreRenderRelevantNonParameterOverridesRedundant() const
{
	if (!Parent)
	{
		return false;
	}

	// Post-process blendable overrides reach the renderer only through the instance proxy (InitMIParameters).
	if (bOverrideBlendableLocation || bOverrideBlendablePriority)
	{
		return false;
	}

	if (NaniteOverrideMaterial.bEnableOverride)
	{
		// Check if we resolve to a different material to our parent 
		TObjectPtr<UMaterialInterface> MyOverride = GetNaniteOverride();
		TObjectPtr<UMaterialInterface> ParentOverride = Parent->GetNaniteOverride();
		// Possible refinement: Could check if they are equivalent MIDs, or a redundant MID and its parent, but that would require loading them. 
		if (MyOverride != ParentOverride)
		{
			return false;
		}
	}

	if (HasStaticParameters())
	{
		return false;
	}
	if (GetSubsurfaceProfile_Internal() != Parent->GetSubsurfaceProfile_Internal())
	{
		return false;
	}
	// GetSpecularProfile_Internal only reports the root material's profiles; the instance override lives in GetSpecularProfileOverride_Internal, which is what the proxy reads.
	if (Substrate::IsSubstrateEnabled() && NumSpecularProfile_Internal() > 0 && GetSpecularProfileOverride_Internal() != Parent->GetSpecularProfileOverride_Internal())
	{
		return false;
	}
	if (Substrate::IsSubstrateEnabled())
	{
		const uint32 NumToonProfiles = NumToonProfile_Internal();
		if (NumToonProfiles > 0)
		{
			if (NumToonProfiles == Parent->NumToonProfile_Internal())
			{
				for (uint32 i = 0; i < NumToonProfiles; ++i)
				{
					if (GetToonProfileEntry_Internal(i)->ToonProfile != Parent->GetToonProfileEntry_Internal(i)->ToonProfile)
					{
						return false;
					}
				}
			}
			else
			{
				return false;
			}
		}
	}
	// Assume that if any properties are overridden they are different to their parent
	// Keep this list in sync with the bOverride_ flags of FMaterialInstanceBasePropertyOverrides - a flag missing here reads as "no override" and the elision gate silently drops it.
	if (
	   BasePropertyOverrides.bOverride_OpacityMaskClipValue
	|| BasePropertyOverrides.bOverride_BlendMode
	|| BasePropertyOverrides.bOverride_ShadingModel
	|| BasePropertyOverrides.bOverride_TranslucencyLightingMode
	|| BasePropertyOverrides.bOverride_DitheredLODTransition
	|| BasePropertyOverrides.bOverride_CastDynamicShadowAsMasked
	|| BasePropertyOverrides.bOverride_TwoSided
	|| BasePropertyOverrides.bOverride_bIsThinSurface
	|| BasePropertyOverrides.bOverride_OutputTranslucentVelocity
	|| BasePropertyOverrides.bOverride_bHasPixelAnimation
	|| BasePropertyOverrides.bOverride_bEnableTessellation
	|| BasePropertyOverrides.bOverride_DisplacementScaling
	|| BasePropertyOverrides.bOverride_bEnableDisplacementFade
	|| BasePropertyOverrides.bOverride_DisplacementFadeRange
	|| BasePropertyOverrides.bOverride_MaxWorldPositionOffsetDisplacement
	|| BasePropertyOverrides.bOverride_CompatibleWithLumenCardSharing
	|| BasePropertyOverrides.bOverride_UsageFlags)
	{
		return false;
	}

	return true;
}

#if !UE_BUILD_SHIPPING

static void FindRedundantMICS(const TArray<FString>& Args)
{
	TArray<UObject*> MICs;
	GetObjectsOfClass(UMaterialInstance::StaticClass(), MICs);

	int32 NumRedundant = 0;
	for (int32 OuterIndex = 0; OuterIndex < MICs.Num(); OuterIndex++)
	{
		for (int32 InnerIndex = OuterIndex + 1; InnerIndex < MICs.Num(); InnerIndex++)
		{
			if (((UMaterialInstance*)MICs[OuterIndex])->Equivalent((UMaterialInstance*)MICs[InnerIndex]))
			{
				NumRedundant++;
				break;
			}
		}
	}
	UE_LOGF(LogConsoleResponse, Display, "----------------------------- %d UMaterialInstance's %d redundant ", MICs.Num(), NumRedundant);
}

static FAutoConsoleCommand FindRedundantMICSCmd(
	TEXT("FindRedundantMICS"),
	TEXT("Looks at all loaded MICs and looks for redundant ones."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&FindRedundantMICS)
);

#endif

void UMaterialInstance::DumpDebugInfo(FOutputDevice& OutputDevice) const
{
	if (Parent)
	{
		if (bHasStaticPermutationResource)
		{
			for (FMaterialResource* CurrentResource : StaticPermutationMaterialResources)
			{
				CurrentResource->DumpDebugInfo(OutputDevice);
			}

#if WITH_EDITOR
			for (const TPair<const ITargetPlatform*, TArray<FMaterialResourceForCooking>>& It : GetPartial<FMaterialInterfaceCookData>().CachedMaterialResourcesForCooking)
			{
				for (const FMaterialResourceForCooking& CurrentResource : It.Value)
				{
					CurrentResource.Resource->DumpDebugInfo(OutputDevice);
				}
			}
#endif // WITH_EDITOR
		}
		else
		{
			UE_LOGF(LogConsoleResponse, Display, "    This MIC does not have static permulations, and is therefore is just a version of the parent.");
		}
	}
}

TObjectPtr<UObject> UMaterialInstance::GetDefaultTextureAtIdx(const int32 InIdx, TMicRecursionGuard RecursionGuard)
{
#if WITH_EDITORONLY_DATA
	const TArray<TObjectPtr<UObject>>& UsedTextures = GetDefaultTextures();
#else
	const TArray<TObjectPtr<UObject>>& UsedTextures = ReferencedDefaultTextures;
#endif

	// We also look through the Parents in case there's a texture that has been forced to 
	// remain there because it is Project Private (PKG_NotExternallyReferenceable)

	if (UsedTextures.IsValidIndex(InIdx) && UsedTextures[InIdx] != nullptr)
	{
		return UsedTextures[InIdx];
	}

	if (Parent && !RecursionGuard.Contains(this))
	{
		RecursionGuard.Set(this);
		return Parent->GetDefaultTextureAtIdx(InIdx, RecursionGuard);
	}

	return nullptr;
}

void UMaterialInstance::SaveShaderStableKeys(const class ITargetPlatform* TP)
{
#if WITH_EDITOR
	FStableShaderKeyAndValue SaveKeyVal;
	SaveKeyVal.ClassNameAndObjectPath.SetCompactFullNameFromObject(this);
	UMaterial* Base = GetMaterial();
	if (Base)
	{
		SaveKeyVal.MaterialDomain = FName(*MaterialDomainString(Base->MaterialDomain));
	}
	SaveShaderStableKeysInner(TP, SaveKeyVal);
#endif
}

void UMaterialInstance::SaveShaderStableKeysInner(const class ITargetPlatform* TP, const FStableShaderKeyAndValue& InSaveKeyVal)
{
#if WITH_EDITOR
	if (bHasStaticPermutationResource)
	{
		FStableShaderKeyAndValue SaveKeyVal(InSaveKeyVal);
		// Child material instances call this while saving their own package, possibly on a save thread
		const FMaterialInterfaceCookData& CookData = GetPartial<FMaterialInterfaceCookData>();
		UE::TSharedLock Lock(CookData.CachedMaterialResourcesForCookingMutex);
		const TArray<FMaterialResourceForCooking>* MatRes = CookData.CachedMaterialResourcesForCooking.Find(TP);
		if (MatRes)
		{
			for (const FMaterialResourceForCooking& Mat : *MatRes)
			{
				if (Mat.Resource)
				{
					Mat.Resource->SaveShaderStableKeys(SaveKeyVal);
				}
			}
		}
	}
	else if (Parent)
	{
		Parent->SaveShaderStableKeysInner(TP, InSaveKeyVal);
	}
#endif
}

#if WITH_EDITOR
void UMaterialInstance::GetShaderTypes(EShaderPlatform Platform, const ITargetPlatform* TargetPlatform, TArray<FDebugShaderTypeInfo>& OutShaderInfo)
{
	if (bHasStaticPermutationResource)
	{
		check(IsA(UMaterialInstanceConstant::StaticClass()));
		UMaterial* BaseMaterial = GetMaterial();

		uint32 FeatureLevelsToCompile = GetFeatureLevelsToCompileForRendering();
		const EMaterialQualityLevel::Type ActiveQualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;

		TArray<FMaterialResource*> ResourcesToCache;
		while (FeatureLevelsToCompile != 0)
		{
			const ERHIFeatureLevel::Type FeatureLevel = (ERHIFeatureLevel::Type)FBitSet::GetAndClearNextBit(FeatureLevelsToCompile);
			const EShaderPlatform ShaderPlatform = GShaderPlatformForFeatureLevel[FeatureLevel];

			// Only cache shaders for the quality level that will actually be used to render
			// In cooked build, there is no shader compilation but this is still needed to
			// register the loaded shadermap
			FMaterialResource* CurrentResource = FindOrCreateMaterialResource(StaticPermutationMaterialResources, BaseMaterial, this, Platform, ActiveQualityLevel);
			check(CurrentResource);
		}

		FPlatformTypeLayoutParameters LayoutParams;
		LayoutParams.InitializeForPlatform(TargetPlatform);

		for (FMaterialResource* CurrentResource : StaticPermutationMaterialResources)
		{
			CurrentResource->GetShaderTypes(LayoutParams, OutShaderInfo, FConservativeShaderParameters(CurrentResource));
		}
	}
}
#endif // WITH_EDITOR

#if WITH_EDITOR
void UMaterialInstance::BeginAllowCachingStaticParameterValues()
{
	++AllowCachingStaticParameterValuesCounter;
}

void UMaterialInstance::EndAllowCachingStaticParameterValues()
{
	check(AllowCachingStaticParameterValuesCounter > 0);
	--AllowCachingStaticParameterValuesCounter;
	if (AllowCachingStaticParameterValuesCounter == 0)
	{
		CachedStaticParameterValues.Reset();
	}
}
#endif // WITH_EDITOR

// ExistingIndexByName is scratch owned by the caller so the whole chain walk shares one allocation.
template<typename ParameterType>
static void MergeParameterOverrides(TArray<ParameterType>& ParameterValues, const TArray<ParameterType>& SourceParameterValues, TMap<FName, int32>& ExistingIndexByName)
{
	if (SourceParameterValues.IsEmpty())
	{
		return;
	}

	// Index the destination by name so the merge is O(N + M). Instances overriding thousands of
	// parameters otherwise make a single copy cost multiple frames.
	ExistingIndexByName.Reset();
	ExistingIndexByName.Reserve(ParameterValues.Num() + SourceParameterValues.Num());
	for (int32 Index = 0; Index < ParameterValues.Num(); ++Index)
	{
		const FName ExistingName = ParameterValues[Index].ParameterInfo.Name;
		if (!ExistingIndexByName.Contains(ExistingName))
		{
			ExistingIndexByName.Add(ExistingName, Index);
		}
	}

	for (const ParameterType& SourceParameter : SourceParameterValues)
	{
		const FName SourceName = SourceParameter.ParameterInfo.Name;

		// If the parameter already exists, override it
		if (const int32* ExistingIndex = ExistingIndexByName.Find(SourceName))
		{
			ParameterValues[*ExistingIndex].ParameterValue = SourceParameter.ParameterValue;
		}
		else
		{
			// Instance has introduced a new parameter via static param set
			ExistingIndexByName.Add(SourceName, ParameterValues.Num());
			ParameterValues.Add(SourceParameter);
		}
	}
}

void UMaterialInstance::CopyMaterialUniformParametersInternal(UMaterialInterface* Source)
{
	LLM_SCOPE(ELLMTag::MaterialInstance);
	SCOPE_CYCLE_COUNTER(STAT_MaterialInstance_CopyUniformParamsInternal)

	if ((Source == nullptr) || (Source == this))
	{
		return;
	}

	Source->FinishPendingShaderMaps();

	ClearParameterValuesInternal();

	if (!FPlatformProperties::IsServerOnly())
	{
		// Build the chain as we don't know which level in the hierarchy will override which parameter
		TArray<UMaterialInterface*> Hierarchy;
		UMaterialInterface* NextSource = Source;
		while (NextSource)
		{
			Hierarchy.Add(NextSource);
			if (UMaterialInstance* AsInstance = Cast<UMaterialInstance>(NextSource))
			{
				NextSource = AsInstance->Parent;
			}
			else
			{
				NextSource = nullptr;
			}
		}

		// Walk chain from material base overriding discovered values. Worst case
		// here is a long instance chain with every value overridden on every level
		TMap<FName, int32> ExistingIndexByName;
		for (int Index = Hierarchy.Num() - 1; Index >= 0; --Index)
		{
			UMaterialInterface* Interface = Hierarchy[Index];

			// For instances override existing data
			if (UMaterialInstance* AsInstance = Cast<UMaterialInstance>(Interface))
			{
				MergeParameterOverrides(ScalarParameterValues, AsInstance->ScalarParameterValues, ExistingIndexByName);
				MergeParameterOverrides(VectorParameterValues, AsInstance->VectorParameterValues, ExistingIndexByName);
				MergeParameterOverrides(DoubleVectorParameterValues, AsInstance->DoubleVectorParameterValues, ExistingIndexByName);
				MergeParameterOverrides(TextureParameterValues, AsInstance->TextureParameterValues, ExistingIndexByName);
				MergeParameterOverrides(RuntimeVirtualTextureParameterValues, AsInstance->RuntimeVirtualTextureParameterValues, ExistingIndexByName);
				MergeParameterOverrides(SparseVolumeTextureParameterValues, AsInstance->SparseVolumeTextureParameterValues, ExistingIndexByName);
				MergeParameterOverrides(ToonProfileParameterValues, AsInstance->ToonProfileParameterValues, ExistingIndexByName);
				MergeParameterOverrides(MaterialCacheFieldParameterValues, AsInstance->MaterialCacheFieldParameterValues, ExistingIndexByName);
				MergeParameterOverrides(ParameterCollectionParameterValues, AsInstance->ParameterCollectionParameterValues, ExistingIndexByName);
				// No fonts?
			}
			else if (UMaterial* AsMaterial = Cast<UMaterial>(Interface))
			{
				// A static-permutation source uses its own resources, but these defaults come from the base material.
				AsMaterial->FinishPendingShaderMaps();

				// Material should be the base and only append new parameters
				checkSlow(ScalarParameterValues.Num() == 0);
				checkSlow(VectorParameterValues.Num() == 0);
				checkSlow(DoubleVectorParameterValues.Num() == 0);
				checkSlow(TextureParameterValues.Num() == 0);
				checkSlow(RuntimeVirtualTextureParameterValues.Num() == 0);
				checkSlow(SparseVolumeTextureParameterValues.Num() == 0);
				checkSlow(ToonProfileParameterValues.Num() == 0);
				checkSlow(ParameterCollectionParameterValues.Num() == 0);

				const FMaterialResource* MaterialResource = nullptr;
				if (UWorld* World = AsMaterial->GetWorld())
				{
					MaterialResource = AsMaterial->GetMaterialResource(World->GetShaderPlatform());
				}

				if (!MaterialResource)
				{
					MaterialResource = AsMaterial->GetMaterialResource(GMaxRHIShaderPlatform);
				}

				if (MaterialResource)
				{
					// Numeric
					for (const FMaterialNumericParameterInfo& Parameter : MaterialResource->GetUniformNumericParameterExpressions())
					{
						const UE::Shader::FValue DefaultValue = MaterialResource->GetUniforms().GetDefaultParameterValue(Parameter.ParameterType, Parameter.DefaultValueOffset);
						const FMaterialParameterMetadata Meta(Parameter.ParameterType, DefaultValue);
						AddParameterValueInternal(Parameter.ParameterInfo.GetName(), Meta);
					}

					// Textures
					for (int32 TypeIndex = 0; TypeIndex < NumMaterialTextureParameterTypes; TypeIndex++)
					{
						for (const FMaterialTextureParameterInfo& Parameter : MaterialResource->GetUniformTextureExpressions((EMaterialTextureParameterType)TypeIndex))
						{
							if (!Parameter.ParameterInfo.Name.IsNone())
							{
								FTextureParameterValue* ParameterValue = new(TextureParameterValues) FTextureParameterValue;
								ParameterValue->ParameterInfo.Name = Parameter.ParameterInfo.GetName();
								Parameter.GetGameThreadTextureValue(AsMaterial, *MaterialResource, static_cast<UTexture *&>(ParameterValue->ParameterValue));
							}
						}
					}
				}
			}
		}

		InitResourcesAfterOverrideCopy();
	}

#if WITH_EDITOR
	FObjectCacheEventSink::NotifyMaterialChanged_Concurrent(this);
#endif
}

#if WITH_EDITOR
void UMaterialInstance::OverrideTextureParameterValue(const UTexture* InTextureToOverride, UTexture* OverrideTexture)
{
	int32 OverrideIndex = -1;

	// Find an existing texture parameter override if it exists
	// Iterate backwards to match ResetAllTextureParameterOverrides
	for (int32 i = TransientTextureParameterOverrides.Num() - 1; i >= 0; --i)
	{
		FTextureParameterOverride* CurrentOverride = &TransientTextureParameterOverrides[i];
		if (CurrentOverride->PreviousTexture == InTextureToOverride)
		{
			OverrideIndex = i;
			break;
		}
	}

	if (OverrideTexture == nullptr)
	{
		// Remove our entry from the overrides
		if (OverrideIndex != -1)
		{
			// Swap with previous
			OverrideTextureParameterValueInternal(TransientTextureParameterOverrides[OverrideIndex].OverrideTexture, TransientTextureParameterOverrides[OverrideIndex].PreviousTexture);
			TransientTextureParameterOverrides.RemoveAt(OverrideIndex);
		}
	}
	else
	{
		// Only cache if we actually have this texture as a parameter
		TObjectPtr<UTexture> OldTexture = OverrideTextureParameterValueInternal(InTextureToOverride, OverrideTexture);
		if (OverrideIndex == -1 && OldTexture != nullptr)
		{
			int32 NewArraySize = TransientTextureParameterOverrides.Add(FTextureParameterOverride(OldTexture, OverrideTexture));
			OverrideIndex = NewArraySize - 1;
		}
	}

	UMaterialInstance* ParentInstance = Parent.Get() ? Cast<UMaterialInstance>(Parent) : nullptr;
	if (ParentInstance)
	{
		uint32 OldParentParameterOverrideCount = ParentInstance->TransientTextureParameterOverrides.Num();
		ParentInstance->OverrideTextureParameterValue(InTextureToOverride, OverrideTexture);

		// Make sure to update ourself since the parent changed
		if (OldParentParameterOverrideCount != ParentInstance->TransientTextureParameterOverrides.Num())
		{
			FMaterialInstanceRenderProxy* LocalRenderProxy = GetInstanceRenderProxy();
			if (LocalRenderProxy)
			{
				ENQUEUE_RENDER_COMMAND(RefreshMIParameterValue)
					(
						[LocalRenderProxy](FRHICommandListImmediate& RHICmdList)
						{
							LocalRenderProxy->CacheUniformExpressions(RHICmdList, false);
						}
				);
			}
#if WITH_EDITOR
			FObjectCacheEventSink::NotifyMaterialChanged_Concurrent(this);
#endif
		}

	}
}

TObjectPtr<UTexture> UMaterialInstance::OverrideTextureParameterValueInternal(const UTexture* InTextureToOverride, UTexture* OverrideTexture)
{
	TObjectPtr<UTexture> OldTexture = nullptr;
	for (int32 i = 0; i < TextureParameterValues.Num(); ++i)
	{
		if (TextureParameterValues[i].ParameterValue == InTextureToOverride)
		{
			// Do not break early because there could be multiple references to the same texture
			TObjectPtr<class UTexture> OldParameterValue = TextureParameterValues[i].ParameterValue;
			SetTextureParameterValueInternal(TextureParameterValues[i].ParameterInfo, OverrideTexture);
			OldTexture = OldParameterValue;
		}
	}

	return OldTexture;
}

void UMaterialInstance::ResetAllTextureParameterOverrides()
{
	// Iterate backwards as textures are removed and the array is shifted
	for (int32 i = TransientTextureParameterOverrides.Num() - 1; i >= 0; --i)
	{
		OverrideTextureParameterValue(TransientTextureParameterOverrides[i].PreviousTexture, nullptr);
	}

	UMaterialInstance* ParentInstance = Parent.Get() ? Cast<UMaterialInstance>(Parent) : nullptr;
	if (ParentInstance)
	{
		ParentInstance->ResetAllTextureParameterOverrides();
	}
}
#endif

bool UMaterialInstance::GetTextureParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, class UTexture*& OutValue, bool bOveriddenOnly) const
{
	bool bResult = Super::GetTextureParameterValue(ParameterInfo, OutValue, bOveriddenOnly);
#if WITH_EDITOR
	// See if there is an override in place, if there is, replace it with the original
	if (bResult)
	{
		for (int32 i = 0; i < TransientTextureParameterOverrides.Num(); ++i)
		{
			if (TransientTextureParameterOverrides[i].OverrideTexture == OutValue)
			{
				OutValue = TransientTextureParameterOverrides[i].PreviousTexture.Get();
			}
		}
	}
#endif

	return bResult;
}

bool UMaterialInstance::GetTextureCollectionParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, class UTextureCollection*& OutValue, bool bOveriddenOnly) const
{
	bool bResult = Super::GetTextureCollectionParameterValue(ParameterInfo, OutValue, bOveriddenOnly);
	return bResult;
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "HAL/FileManager.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/CoreMisc.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectHash.h"

// A null entry in a material's expressions is an expression whose class is missing. The traversal must skip it, as
// GatherParameterGuidsByName does, or the two disagree about which expression a name matches.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialParameterFullTraversalSkipsMissingClassExpressionTest,
	"System.Engine.Materials.ParameterLookup.FullTraversalSkipsMissingClassExpression",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialParameterFullTraversalSkipsMissingClassExpressionTest::RunTest(const FString& Parameters)
{
	using namespace MaterialInstance_Private;

	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().Expressions.Add(nullptr);
	UMaterialExpressionScalarParameter* Expression = NewObject<UMaterialExpressionScalarParameter>(Material, NAME_None, RF_Transient);
	Expression->ParameterName = FName("AfterMissingClass");
	Expression->ExpressionGUID = FGuid::NewGuid();
	Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Expression);
	TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions = Material->GetPartial<FMaterialBuildData>().GetExpressions();
	UTEST_TRUE(TEXT("The missing-class entry precedes the parameter"), Expressions.Num() == 2 && !Expressions[0] && Expressions[1] == Expression);

	FScalarParameterValue Parameter;
	Parameter.ParameterInfo.Name = FName("AfterMissingClass");
	const bool bFound = UpdateParameter_FullTraversal<FScalarParameterValue, UMaterialExpressionScalarParameter>(Parameter, Material);
	UTEST_TRUE(TEXT("The parameter after the missing-class entry is found"), bFound);
	UTEST_TRUE(TEXT("The found parameter is the expression after the missing-class entry"), Parameter.ExpressionGUID == Expression->ExpressionGUID);
	return true;
}

// PostLoad's atlas-position value must not depend on whether something else loaded the atlas first. The atlas is saved
// to disk and its in-memory package renamed away, so it is loadable but not resident.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialParameterCurveAtlasPositionIndependentOfAtlasLoadStateTest,
	"System.Engine.Materials.ParameterLookup.CurveAtlasPositionIndependentOfAtlasLoadState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialParameterCurveAtlasPositionIndependentOfAtlasLoadStateTest::RunTest(const FString& Parameters)
{
	using namespace MaterialInstance_Private;

	const FString PackageName = FString::Printf(TEXT("/Temp/ParameterLookup/CurveAtlas_%s"), *FGuid::NewGuid().ToString());
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());

	UPackage* Package = CreatePackage(*PackageName);
	UCurveLinearColor* FirstCurve = NewObject<UCurveLinearColor>(Package, TEXT("FirstCurve"), RF_Public | RF_Standalone);
	UCurveLinearColor* SecondCurve = NewObject<UCurveLinearColor>(Package, TEXT("SecondCurve"), RF_Public | RF_Standalone);
	UCurveLinearColorAtlas* Atlas = NewObject<UCurveLinearColorAtlas>(Package, TEXT("Atlas"), RF_Public | RF_Standalone);
	Atlas->TextureSize = 2;
	Atlas->GradientCurves = { FirstCurve, SecondCurve };
	Atlas->UpdateTextures();

	const auto ReleasePackage = [](UPackage* PackageToRelease)
	{
		ForEachObjectWithPackage(PackageToRelease, [](UObject* Object)
			{
				Object->ClearFlags(RF_Public | RF_Standalone);
				return true;
			});
	};
	ON_SCOPE_EXIT
	{
		if (UPackage* LoadedPackage = FindPackage(nullptr, *PackageName))
		{
			ResetLoaders(LoadedPackage);
			ReleasePackage(LoadedPackage);
		}
		IFileManager::Get().Delete(*Filename, false, false, true);
	};

	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Standalone;
	SaveArgs.SaveFlags = SAVE_NoError;
	const bool bSaved = UPackage::SavePackage(Package, nullptr, *Filename, SaveArgs);
	Package->Rename(*MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName(*(PackageName + TEXT("_Unloaded")))).ToString(), nullptr,
		REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
	ReleasePackage(Package);
	UTEST_TRUE(TEXT("The atlas package is saved"), bSaved);

	const FString AtlasPath = PackageName + TEXT(".Atlas");
	UTEST_NULL(TEXT("The atlas is not resident before PostLoad's recalculation"), FindObject<UCurveLinearColorAtlas>(nullptr, *AtlasPath));

	TArray<FScalarParameterValue> ScalarParameterValues;
	FScalarParameterValue& Parameter = ScalarParameterValues.AddDefaulted_GetRef();
	Parameter.ParameterValue = 0.0f;
	Parameter.AtlasData.bIsUsedAsAtlasPosition = true;
	Parameter.AtlasData.Atlas = TSoftObjectPtr<UCurveLinearColorAtlas>(FSoftObjectPath(AtlasPath));
	Parameter.AtlasData.Curve = TSoftObjectPtr<UCurveLinearColor>(FSoftObjectPath(PackageName + TEXT(".SecondCurve")));
	UpdateAtlasPositionScalars(ScalarParameterValues);

	UTEST_EQUAL(TEXT("The atlas position is the curve's row in the atlas on disk"), ScalarParameterValues[0].ParameterValue, 1.0f);
	return true;
}

// PostLoad reads the atlas and the curve of an atlas-position scalar untracked, so OnCookEvent must declare both packages.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialParameterAtlasPositionDeclaresAtlasAndCurveTest,
	"System.Engine.Materials.ParameterLookup.AtlasPositionDeclaresAtlasAndCurve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialParameterAtlasPositionDeclaresAtlasAndCurveTest::RunTest(const FString& Parameters)
{
	ITargetPlatformManagerModule* TargetPlatformManager = GetTargetPlatformManager();
	const ITargetPlatform* TargetPlatform = TargetPlatformManager ? TargetPlatformManager->GetRunningTargetPlatform() : nullptr;
	UTEST_NOT_NULL(TEXT("The running target platform"), TargetPlatform);

	const FName AtlasPackageName("/Temp/ParameterLookup/DeclaredAtlas");
	const FName CurvePackageName("/Temp/ParameterLookup/DeclaredCurve");
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/ParameterLookup/Instance_%s"), *FGuid::NewGuid().ToString()));
	UMaterialInstanceConstant* Instance = NewObject<UMaterialInstanceConstant>(Package, NAME_None, RF_Transient);
	FScalarParameterValue& Parameter = Instance->ScalarParameterValues.AddDefaulted_GetRef();
	Parameter.AtlasData.bIsUsedAsAtlasPosition = true;
	Parameter.AtlasData.Atlas = TSoftObjectPtr<UCurveLinearColorAtlas>(FSoftObjectPath(AtlasPackageName.ToString() + TEXT(".Atlas")));
	Parameter.AtlasData.Curve = TSoftObjectPtr<UCurveLinearColor>(FSoftObjectPath(CurvePackageName.ToString() + TEXT(".Curve")));

	FObjectSaveContextData SaveContextData;
	SaveContextData.TargetPlatform = TargetPlatform;
	UE::Cook::FCookEventContext CookContext(SaveContextData);
	Instance->OnCookEvent(UE::Cook::ECookEvent::PlatformCookDependencies, CookContext);

	const TArray<UE::Cook::FCookDependency>* LoadDependencies = SaveContextData.BuildResultDependencies.Find(UE::Cook::BuildResult::NAME_Load);
	UTEST_NOT_NULL(TEXT("OnCookEvent declares load dependencies"), LoadDependencies);
	TestTrue(TEXT("The atlas package is declared"), LoadDependencies->Contains(UE::Cook::FCookDependency::Package(AtlasPackageName)));
	TestTrue(TEXT("The curve package is declared"), LoadDependencies->Contains(UE::Cook::FCookDependency::Package(CurvePackageName)));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
