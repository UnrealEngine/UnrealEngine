// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaMaterialCacheHelper.h"
#include "AvaDataView.h"
#include "AvaMaterialBridge.h"
#include "AvaMaterialBridgeRegistry.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "ShaderCompiler.h"

DEFINE_LOG_CATEGORY_STATIC(LogAvaMaterialCache, Log, All);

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

void CacheMaterial(FMaterialUpdateContext& InContext, TNotNull<UMaterialInterface*> InMaterial)
{
	constexpr EMaterialShaderPrecompileMode PrecompileMode = EMaterialShaderPrecompileMode::Background;

	// This is needed because CacheShaders blindly recreates uniform buffers
	// which can only be done if the draw command is going to be re-cached.
	InContext.AddMaterialInterface(InMaterial);
	InMaterial->CacheShaders(PrecompileMode);
}

} // UE::Ava::Private

FMaterialCacheHelper& FMaterialCacheHelper::Get()
{
	static TSharedRef<FMaterialCacheHelper> MaterialCacheHelper = MakeShared<FMaterialCacheHelper>();
	return *MaterialCacheHelper;
}

bool FMaterialCacheHelper::RequestCacheMaterials(const UObject* InObject)
{
	if (!InObject)
	{
		return false;
	}

	const bool bMaterialsGathered = GatherMaterialData(InObject);
	RegisterTick();
	return bMaterialsGathered;
}

void FMaterialCacheHelper::Tick()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialCacheHelper::Tick);

	constexpr float MaxTimeBudget = 0.001f;
	RemainingTimeBudget = MaxTimeBudget;

	ProcessMaterials();

	if (IsCaching())
	{
		ProcessShadersCompiling();
		RemoveCompletedMaterials();
	}
	else
	{
		Reset();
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

	for (TObjectKey<UMaterialInterface> Material : ObjectData->IncompleteMaterials)
	{
		if (Materials.Contains(Material))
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
	for (const TPair<TObjectKey<UMaterialInterface>, FMaterialData>& Pair : Materials)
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
	for (TPair<TObjectKey<UMaterialInterface>, FMaterialData>& Pair : Materials)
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
	if (!TickHandle.IsValid())
	{
		TickHandle = FCoreDelegates::OnEndFrame.AddSP(this, &FMaterialCacheHelper::Tick);
	}
}

void FMaterialCacheHelper::UnregisterTick()
{
	if (TickHandle.IsValid())
	{
		FCoreDelegates::OnEndFrame.Remove(TickHandle);
		TickHandle.Reset();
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

	for (TMap<TObjectKey<UMaterialInterface>, FMaterialData>::TIterator Iter(Materials); Iter; ++Iter)
	{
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
			Private::CacheMaterial(*UpdateContext, MaterialData.Material);
			MaterialData.CacheStatus = EMaterialCacheStatus::Caching;
			break;

		case EMaterialCacheStatus::Caching:
			if (MaterialData.Material->IsComplete())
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

void FMaterialCacheHelper::RemoveCompletedMaterials()
{
	if (RemainingTimeBudget <= 0.f)
	{
		return;
	}

	const double StartTime = FPlatformTime::Seconds();

	for (TPair<FObjectKey, FObjectData>& Object : Objects)
	{
		for (TSet<TObjectKey<UMaterialInterface>>::TIterator MaterialIter(Object.Value.IncompleteMaterials); MaterialIter; ++MaterialIter)
		{
			if (!Materials.Contains(*MaterialIter))
			{
				MaterialIter.RemoveCurrent();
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

bool FMaterialCacheHelper::GatherMaterialData(const UObject* InObject)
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
		[&Materials = Materials, &ObjectData](TNotNull<UMaterialInterface*> InMaterial)
		{
			FMaterialData* MaterialData = Materials.Find(InMaterial);
			if (!MaterialData)
			{
				MaterialData = &Materials.Add(InMaterial);
				MaterialData->Material = InMaterial;
				MaterialData->CacheStatus = EMaterialCacheStatus::Waiting;
			}
			ObjectData.IncompleteMaterials.Add(InMaterial);
		};

	// Gather all materials for object
	MaterialBridge->VisitMaterials(FConstDataView(InObject),
		[&AddIncompleteMaterial](const FMaterialBridge::FVisitedContext& InContext)
		{
			if (!InContext.Material)
			{
				return;
			}

			UMaterial* const Material = InContext.Material->GetMaterial();

			// Add interface's material if it is different from the interface
			if (Material && Material != InContext.Material && !Material->IsComplete())
			{
				AddIncompleteMaterial(Material);
			}
			if (!InContext.Material->IsComplete())
			{
				AddIncompleteMaterial(InContext.Material);
			}
		});

	return true;
}

} // UE::Ava