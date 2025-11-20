// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaMaterialCacheHelper.h"
#include "AvaDataView.h"
#include "AvaMaterialBridge.h"
#include "AvaMaterialBridgeRegistry.h"
#include "AvaMaterialCacheLog.h"
#include "AvaMaterialCacheSettings.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "ShaderCompiler.h"
#include "UnrealEngine.h"

DEFINE_LOG_CATEGORY(LogAvaMaterialCache);

namespace UE::Ava
{

namespace Private
{

FAutoConsoleCommand MaterialCacheDumpMaterials(TEXT("MotionDesign.MaterialCache.DumpMaterials")
	, TEXT("Dumps all the materials that are currently being processed in the Material Cache Helper")
	, FConsoleCommandDelegate::CreateLambda([]
		{
			FMaterialCacheHelper::Get().DumpMaterials();
		}));

TAutoConsoleVariable<float> CVarMaterialCacheFrameTimeStarveThreshold(TEXT("MotionDesign.MaterialCache.FrameTimeStarveThreshold")
	, 1.f / 10.f
	, TEXT("The frame time threshold for starving tick. If the current duration of the frame surpasses this, FMaterialCacheHelper::Tick will be skipped and starve.")
	);

TAutoConsoleVariable<int32> CVarMaterialCacheTickMaxStarveFrames(TEXT("MotionDesign.MaterialCache.TickMaxStarveFrames")
	, 8
	, TEXT("The maximum number of consecutive frames that FMaterialCacheHelper::Tick can starve for. After this, tick will be forced to execute.")
	);

TAutoConsoleVariable<float> CVarMaterialCacheTickTimeBudget(TEXT("MotionDesign.MaterialCache.TickTimeBudget")
	, 0.002f
	, TEXT("The time budget FMaterialCacheHelper::Tick has to process its pending elements.")
	);

#if WITH_EDITOR
void ForEachMaterialResource(TNotNull<UMaterialInterface*> InMaterial, TFunctionRef<bool(FMaterialResource*)> InFunc)
{
	const EMaterialQualityLevel::Type ActiveQualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;
	uint32 FeatureLevelsToCompile = UMaterial::GetFeatureLevelsToCompileForAllMaterials();

	while (FeatureLevelsToCompile != 0)
	{
		const ERHIFeatureLevel::Type FeatureLevel = static_cast<ERHIFeatureLevel::Type>(FBitSet::GetAndClearNextBit(FeatureLevelsToCompile));
		const EShaderPlatform ShaderPlatform = GShaderPlatformForFeatureLevel[FeatureLevel];

		// Only cache shaders for the quality level that will actually be used to render
		// In cooked build, there is no shader compilation but this is still needed to register the loaded shadermap
		FMaterialResource* CurrentResource = InMaterial->GetMaterialResource(ShaderPlatform, ActiveQualityLevel);
		if (ensure(CurrentResource) && !InFunc(CurrentResource))
		{
			break;
		}
	}
}
#endif

} // UE::Ava::Private

FMaterialCacheHelper& FMaterialCacheHelper::Get()
{
	static TSharedRef<FMaterialCacheHelper> MaterialCacheHelper = MakeShared<FMaterialCacheHelper>();
	return *MaterialCacheHelper;
}

bool FMaterialCacheHelper::RequestCacheMaterials(const UObject* InObject, FName InShaderProfile)
{
	if (!InObject)
	{
		return false;
	}

	if (!GatherMaterialData(InObject, InShaderProfile))
	{
		return false;
	}

	RegisterTick();
	return true;
}

void FMaterialCacheHelper::Tick()
{
	if (bResetRequested)
	{
		bResetRequested = false;
		Reset();
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialCacheHelper::Tick);

	// Duration of current frame
	const float CurrentFrameTime = (FPlatformTime::Seconds() - BeginFrameTime);

	// If the current frame time is already past the threshold, tick should be skipped unless it has been starving for a while already.
	if (CurrentFrameTime >= Private::CVarMaterialCacheFrameTimeStarveThreshold.GetValueOnGameThread())
	{
		if (FramesStarved < Private::CVarMaterialCacheTickMaxStarveFrames.GetValueOnGameThread())
		{
			++FramesStarved;
			return;
		}
		UE_LOG(LogAvaMaterialCache, Verbose, TEXT("FMaterialCacheHelper::Tick was starved for %d frames. Forcing tick..."), FramesStarved);
	}

	FramesStarved = 0;
	RemainingTimeBudget = Private::CVarMaterialCacheTickTimeBudget.GetValueOnGameThread();

	ProcessMaterials();

	if (IsCaching())
	{
		ProcessShadersCompiling();
		RemoveCompletedMaterials();
	}
	else
	{
		bResetRequested = true;
	}
}

bool FMaterialCacheHelper::IsCaching() const
{
	return !Materials.IsEmpty();
}

bool FMaterialCacheHelper::IsCaching(const UObject* InObject) const
{
	if (!IsCaching())
	{
		return false;
	}

	const FObjectData* ObjectData = Objects.Find(InObject);
	if (!ObjectData)
	{
		return false;
	}

	for (const FMaterialKey& MaterialKey : ObjectData->IncompleteMaterialKeys)
	{
		if (Materials.Contains(MaterialKey))
		{
			return true;
		}
	}
	return false;
}

void FMaterialCacheHelper::DumpMaterials()
{
	constexpr const TCHAR* CacheStatusDisplays[] =
		{
			TEXT("Waiting"),
			TEXT("Caching"),
		};

	UE_LOG(LogAvaMaterialCache, Log, TEXT("----- DUMP MATERIALS--------------------------------------------"));
	for (const TPair<FMaterialKey, FMaterialData>& Pair : Materials)
	{
		const FMaterialData& MaterialData = Pair.Value;

		UE_LOG(LogAvaMaterialCache, Log, TEXT("\t'%s' --> [%s]")
			, MaterialData.Material ? *MaterialData.Material->GetFullName() : TEXT("(invalid)")
			, CacheStatusDisplays[static_cast<uint8>(MaterialData.CacheStatus)]);
	}
	UE_LOG(LogAvaMaterialCache, Log, TEXT("----------------------------------------------------------------"));
}

void FMaterialCacheHelper::AddReferencedObjects(FReferenceCollector& InCollector)
{
	for (TPair<FMaterialKey, FMaterialData>& Pair : Materials)
	{
		InCollector.AddReferencedObject(Pair.Value.Material);
	}
}

FString FMaterialCacheHelper::GetReferencerName() const
{
	return TEXT("UE::Ava::FMaterialCacheHelper");
}

void FMaterialCacheHelper::Reset()
{
	Materials.Empty();
	Objects.Empty();
	UnregisterTick();
}

void FMaterialCacheHelper::RegisterTick()
{
	if (!BeginFrameHandle.IsValid())
	{
		BeginFrameHandle = FCoreDelegates::OnBeginFrame.AddSPLambda(this, [this]
			{
				BeginFrameTime = FPlatformTime::Seconds();
			});
	}

	if (!EndFrameHandle.IsValid())
	{
		EndFrameHandle = FCoreDelegates::OnEndFrame.AddSP(this, &FMaterialCacheHelper::Tick);
	}
}

void FMaterialCacheHelper::UnregisterTick()
{
	if (BeginFrameHandle.IsValid())
	{
		FCoreDelegates::OnBeginFrame.Remove(BeginFrameHandle);
		BeginFrameHandle.Reset();
	}

	if (EndFrameHandle.IsValid())
	{
		FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
		EndFrameHandle.Reset();
	}
}

void FMaterialCacheHelper::ProcessMaterials()
{
	if (RemainingTimeBudget <= 0.f || Materials.IsEmpty())
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialCacheHelper::ProcessMaterials);

	// Time when budget runs out
	const double EndBudgetTime = FPlatformTime::Seconds() + RemainingTimeBudget;

	TOptional<FMaterialUpdateContext> UpdateContext;

	for (TMap<FMaterialKey, FMaterialData>::TIterator Iter(Materials); Iter; ++Iter)
	{
		const FMaterialKey& MaterialKey = Iter.Key();
		FMaterialData& MaterialData = Iter.Value();

		if (!MaterialData.Material)
		{
			Iter.RemoveCurrent();
			continue;
		}

		switch (MaterialData.CacheStatus)
		{
		case EMaterialCacheStatus::Waiting:
			if (!UpdateContext.IsSet())
			{
				UpdateContext.Emplace(0);
			}
			UpdateContext->AddMaterialInterface(MaterialData.Material);
			CacheMaterial(MaterialData.Material, MaterialKey.ShaderProfile);
			MaterialData.CacheStatus = EMaterialCacheStatus::Caching;
			break;

		case EMaterialCacheStatus::Caching:
			if (IsMaterialComplete(MaterialData.Material, MaterialKey.ShaderProfile))
			{
				Iter.RemoveCurrent();
			}
			break;
		}

		// Check if time is past end budget time
		if (FPlatformTime::Seconds() >= EndBudgetTime)
		{
			break;
		}
	}

	RemainingTimeBudget = EndBudgetTime - FPlatformTime::Seconds();
}

const FResolvedShaderProfile* FMaterialCacheHelper::FindShaderProfile(FName InShaderProfile) const
{
	if (const UAvaMaterialCacheSettings* MaterialCacheSettings = GetDefault<UAvaMaterialCacheSettings>())
	{
		return MaterialCacheSettings->FindResolvedShaderProfile(InShaderProfile);
	}
	return nullptr;
}

void FMaterialCacheHelper::CacheMaterial(TNotNull<UMaterialInterface*> InMaterial, FName InShaderProfile)
{
#if WITH_EDITOR
	// CacheGivenTypes is EditorOnly
	if (const FResolvedShaderProfile* const ShaderProfile = FindShaderProfile(InShaderProfile))
	{
		InMaterial->CacheShaders(EMaterialShaderPrecompileMode::None);

		Private::ForEachMaterialResource(InMaterial,
			[ShaderProfile](FMaterialResource* InMaterialResource)->bool
			{
				
				InMaterialResource->CacheGivenTypes(ShaderProfile->VertexFactoryTypes, ShaderProfile->PipelineTypes, ShaderProfile->ShaderTypes);
				return true; // continue
			});
	}
	else
#endif
	{
		InMaterial->CacheShaders(EMaterialShaderPrecompileMode::Background);
	}
}

bool FMaterialCacheHelper::IsMaterialComplete(TNotNull<UMaterialInterface*> InMaterial, FName InShaderProfile) const
{
#if WITH_EDITOR
	if (const FResolvedShaderProfile* const ShaderProfile = FindShaderProfile(InShaderProfile))
	{
		bool bIsComplete = true;

		Private::ForEachMaterialResource(InMaterial, 
			[&bIsComplete](FMaterialResource* InMaterialResource)->bool
			{
				if (InMaterialResource->IsCachingShaders())
				{
					bIsComplete = false;
					return false; // break
				}
				return true; // continue
			});

		return bIsComplete;
	}
#endif
	return InMaterial->IsComplete();
}

void FMaterialCacheHelper::RemoveCompletedMaterials()
{
	if (RemainingTimeBudget <= 0.f)
	{
		return;
	}

	const double StartTime = FPlatformTime::Seconds();

	for (TPair<FObjectKey, FObjectData>& Object : Objects)
	{
		for (TSet<FMaterialKey>::TIterator MaterialKeyIter(Object.Value.IncompleteMaterialKeys); MaterialKeyIter; ++MaterialKeyIter)
		{
			if (!Materials.Contains(*MaterialKeyIter))
			{
				MaterialKeyIter.RemoveCurrent();
			}
		}
	}

	RemainingTimeBudget -= (FPlatformTime::Seconds() - StartTime);
}

void FMaterialCacheHelper::ProcessShadersCompiling()
{
	if (RemainingTimeBudget <= 0.f || !GShaderCompilingManager || !GShaderCompilingManager->IsCompiling())
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialCacheHelper::ProcessShadersCompiling);

	const double StartTime = FPlatformTime::Seconds();

	constexpr bool bBlockOnGlobalShaderCompletion = false;
	GShaderCompilingManager->ProcessAsyncResults(RemainingTimeBudget, bBlockOnGlobalShaderCompletion);

	RemainingTimeBudget -= (FPlatformTime::Seconds() - StartTime);
}

bool FMaterialCacheHelper::GatherMaterialData(const UObject* InObject, FName InShaderProfile)
{
	if (!InObject || Objects.Contains(InObject))
	{
		return false;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialCacheHelper::GatherMaterialData);

	const FMaterialBridge* MaterialBridge = FMaterialBridgeRegistry::Get().GetMaterialBridgeForObject(InObject);
	if (!MaterialBridge)
	{
		UE_LOG(LogAvaMaterialCache, Verbose, TEXT("Object '%s' does not have a valid bridge to cache materials!"), *GetNameSafe(InObject));
		return false;
	}

	FObjectData& ObjectData = Objects.Add(InObject);

	auto AddIncompleteMaterial =
		[&Materials = Materials, &ObjectData, InShaderProfile](TNotNull<UMaterialInterface*> InMaterial)
		{
			FMaterialKey MaterialKey;
			MaterialKey.Material = InMaterial;
			MaterialKey.ShaderProfile = InShaderProfile;

			FMaterialData* MaterialData = Materials.Find(MaterialKey);
			if (!MaterialData)
			{
				MaterialData = &Materials.Add(MaterialKey);
				MaterialData->Material = InMaterial;
				MaterialData->CacheStatus = EMaterialCacheStatus::Waiting;
			}
			ObjectData.IncompleteMaterialKeys.Add(MaterialKey);
		};

	// Gather all materials for object
	MaterialBridge->VisitMaterials(FMaterialBridgeVisitContext(InObject),
		[&AddIncompleteMaterial](const FMaterialBridgeVisitContext& InContext, UMaterialInterface* InMaterial)
		{
			if (!InMaterial)
			{
				return;
			}

			UMaterial* const Material = InMaterial->GetMaterial();

			// Add interface's material if it is different from the interface
			if (Material && Material != InMaterial && !Material->IsComplete())
			{
				AddIncompleteMaterial(Material);
			}
			if (!InMaterial->IsComplete())
			{
				AddIncompleteMaterial(InMaterial);
			}
		});

	return true;
}

} // UE::Ava