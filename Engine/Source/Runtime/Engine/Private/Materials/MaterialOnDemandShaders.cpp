// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialOnDemandShaders.h"

#include "MaterialShaderType.h"
#include "MaterialShared.h"
#include "Shader.h"

#if WITH_ODSC
#include "ODSC/ODSCManager.h"
#endif

#if WITH_EDITOR
#include "ComponentRecreateRenderStateContext.h"
#include "Components/PrimitiveComponent.h"
#include "Containers/Queue.h"
#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"
#include "MaterialCachedData.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "ObjectCacheContext.h"
#include "ShaderCompiler.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"
#endif

#if WITH_ODSC
/** Forwards the shaders that cooked shader maps lack to the ODSC server. */
class FODSCOnDemandShaderProvider final : public IMaterialOnDemandShaderProvider
{
public:
	virtual bool ShouldForceRecompile(const FMaterialShaderMap& ShaderMap, const FMaterial& Material) const override
	{
		return FODSCManager::ShouldForceRecompile(&ShaderMap, &Material);
	}

	virtual bool FallBackWhileRequestPending() const override
	{
		return FODSCManager::UseDefaultMaterialOnRecompile();
	}

	virtual bool IsRequestPending(const FMaterialOnDemandShaderRequest& Request) const override
	{
		return GODSCManager->CheckIfRequestAlreadySent(MakeShaderIds(Request), &Request.Material);
	}

	virtual void RequestShaders(const FMaterialOnDemandShaderRequest& Request) override
	{
		const FMaterial& Material = Request.Material;
		TArray<FString> ShaderTypeNames;
		for (const FShaderType* ShaderType : Request.ShaderTypes)
		{
			ShaderTypeNames.Add(ShaderType->GetName());
		}
		const FString VertexFactoryName(Request.VertexFactoryType ? Request.VertexFactoryType->GetName() : TEXT(""));
		const FString PipelineName(Request.PipelineType ? Request.PipelineType->GetName() : TEXT(""));
		GODSCManager->AddThreadedShaderPipelineRequest(Material.GetShaderPlatform(), Material.GetFeatureLevel(), Material.GetQualityLevel(), &Material,
			VertexFactoryName, PipelineName, ShaderTypeNames, Request.PermutationId, MakeShaderIds(Request));
	}

private:
	static TArray<FShaderId> MakeShaderIds(const FMaterialOnDemandShaderRequest& Request)
	{
		const uint64 ShaderMapHash = Request.ShaderMap.GetShaderMapId().RuntimeShaderMapIdHash;
		const FHashedName PipelineName = Request.PipelineType ? Request.PipelineType->GetHashedName() : FHashedName();
		const EShaderPlatform ShaderPlatform = Request.Material.GetShaderPlatform();
		TArray<FShaderId> ShaderIds;
		for (const FShaderType* ShaderType : Request.ShaderTypes)
		{
			ShaderIds.Emplace(ShaderType, ShaderMapHash, PipelineName, Request.VertexFactoryType, Request.PermutationId, ShaderPlatform);
		}
		return ShaderIds;
	}
};

static FODSCOnDemandShaderProvider GODSCOnDemandShaderProvider;
#endif // WITH_ODSC

#if WITH_EDITOR
namespace UE::MaterialOnDemandShaders::Private
{
	static IMaterialOnDemandShaderProvider* GetCookedEditorProvider();
}
#endif

namespace UE::MaterialOnDemandShaders
{
	IMaterialOnDemandShaderProvider* GetProvider()
	{
#if WITH_ODSC
		if (FODSCManager::IsODSCActive())
		{
			return &GODSCOnDemandShaderProvider;
		}
#endif
#if WITH_EDITOR
		return Private::GetCookedEditorProvider();
#else
		return nullptr;
#endif
	}

#if WITH_EDITOR
	void RequestRecompileOfCookedShaders(const FMaterial& Material, const FVertexFactoryType* VertexFactoryType, const FMaterialShaders& Shaders)
	{
		if (const TOptional<FMaterialRecompileRequest> Request = MakeRecompileRequestForCookedShaders(Material, VertexFactoryType, Shaders))
		{
			if (IMaterialOnDemandShaderProvider* Provider = GetProvider())
			{
				Provider->RequestRecompile(Material, VertexFactoryType, Request->ShaderTypes);
			}
		}
	}

	TOptional<FMaterialRecompileRequest> MakeRecompileRequestForCookedShaders(const FMaterial& Material, const FVertexFactoryType* VertexFactoryType,
		const FMaterialShaders& Shaders)
	{
		if (!Shaders.ShaderMap)
		{
			return {};
		}
		const FMaterialShaderMap& ShaderMap = static_cast<const FMaterialShaderMap&>(*Shaders.ShaderMap);
		const bool bCookedShaderMap = ShaderMap.GetShaderMapId().IsCookedId();
		const FShaderMapResource* Resource = ShaderMap.GetResource();

		// Imported code is only ever cooked shaders': removing an imported shader removes all shaders with its code, and the code
		// (FMaterial::RemoveImportedShaders), so a compiled shader never shares it.
		FMaterialRecompileRequest Request{ FWeakObjectPtr(Material.GetMaterialInterface()), &Material, Material.GetShaderPlatform(), VertexFactoryType };
		bool bHasCookedShader = false;
		for (const FShader* Shader : Shaders.Shaders)
		{
			if (Shader)
			{
				// The shaders are compiled together, as their stages are.
				Request.ShaderTypes.Add(Shader->GetType(ShaderMap.GetPointerTable()));
				bHasCookedShader |= bCookedShaderMap || (Resource && Resource->IsImportedShader(Shader->GetResourceIndex()));
			}
		}
		if (!bHasCookedShader)
		{
			return {};
		}
		return Request;
	}
#endif
}

#if WITH_EDITOR
namespace UE::MaterialOnDemandShaders::Private
{
static TAutoConsoleVariable<bool> CVarCookedEditorOnDemandShaders(
	TEXT("r.CookedEditor.OnDemandShaders"),
	true,
	TEXT("Whether the cooked editor should compile at runtime shaders the cooked shadermaps lack(HitProxy Shaders, Visualize Shaders, ...)\n")
	TEXT("Read at startup."),
	ECVF_ReadOnly);

static TAutoConsoleVariable<bool> CVarCookedEditorOnDemandShadersCompile(
	TEXT("r.CookedEditor.OnDemandShaders.Compile"),
	true,
	TEXT("Whether the cooked editor missing shader requests are accepted and processed.\n"),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
	{
		// Draw commands cached while it was off use the fallback and won't request the shaders again: recreate them.
		static bool bWasEnabled = true;
		const bool bEnabled = Variable->GetBool();
		if (bEnabled && !bWasEnabled)
		{
			FGlobalComponentRecreateRenderStateContext RecreateRenderStates;
		}
		bWasEnabled = bEnabled;
	}),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarCookedEditorOnDemandShadersBudgetMs(
	TEXT("r.CookedEditor.OnDemandShaders.BudgetMs"),
	2.0f,
	TEXT("Game thread time per frame spent on queued on-demand shader requests, in milliseconds."),
	ECVF_Default);

/**
 * Why this editor can't compile the material, or nothing if it can: it needs the material graph (editor-optional data)
 * and every file its custom expressions include.
 */
static TOptional<FString> CheckCanCompile(const UMaterialInterface& MaterialInterface, const FMaterial& Resource)
{
	if (Resource.IsSpecialEngineMaterial())
	{
		return FString(TEXT("special engine material"));
	}
	if (!AllowShaderCompiling())
	{
		return FString(TEXT("shader compiling disabled"));
	}
	// Instances need theirs too: it holds their static parameters.
	for (const UMaterialInterface* Current = &MaterialInterface; Current; )
	{
		if (!Current->GetEditorOnlyData())
		{
			return TEXT("missing editor-only data: ") + Current->GetPathName();
		}
		const UMaterialInstance* Instance = Cast<UMaterialInstance>(Current);
		Current = Instance ? Instance->Parent.Get() : nullptr;
	}
	const FMaterialCachedExpressionData& CachedExpressionData = MaterialInterface.GetCachedExpressionData();
	if (!CachedExpressionData.EditorOnlyData)
	{
		return FString(TEXT("missing editor-only data: cached expression data"));
	}
	// The functions it calls need theirs too: it holds their graphs, which translating walks (UMaterialFunction::GetExpressions doesn't check).
	for (const FMaterialFunctionInfo& FunctionInfo : CachedExpressionData.FunctionInfos)
	{
		const UMaterialFunctionInterface* Function = FunctionInfo.Function ? FunctionInfo.Function->GetBaseFunction() : nullptr;
		if (Function && !Function->GetEditorOnlyData())
		{
			return TEXT("missing editor-only data: ") + Function->GetPathName();
		}
	}
	// Reading a missing file while compiling is fatal (GetShaderFileHash), e.g. an include from a plugin whose shaders aren't staged.
	for (const FString& IncludeFilePath : CachedExpressionData.EditorOnlyData->ExpressionIncludeFilePaths)
	{
		if (!TryGetShaderFileHash(*IncludeFilePath, Resource.GetShaderPlatform()))
		{
			return TEXT("missing include file: ") + IncludeFilePath;
		}
	}
	return {};
}

/**
* Serves the editor-only shaders that cooked maps lack: makes the material's cooked shader map compilable
* so that it compiles them on demand like an uncooked material's does.
*/
class FCookedEditorOnDemandShaderProvider final : public IMaterialOnDemandShaderProvider
{
public:
	FCookedEditorOnDemandShaderProvider()
	{
		// The requests are processed on the game thread, which the eligibility checks and the replacement need.
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
		{
			ProcessQueue();
			return true;
		}));
	}

	virtual bool IsRequestPending(const FMaterialOnDemandShaderRequest& Request) const override
	{
		return Request.Material.GetOnDemandShadersRequested().load(std::memory_order_relaxed);
	}

	virtual void RequestShaders(const FMaterialOnDemandShaderRequest& Request) override
	{
		if (!CVarCookedEditorOnDemandShadersCompile.GetValueOnAnyThread())
		{
			return;
		}

		// Only permutations used in cooked editor are allowed
		for (const FShaderType* ShaderType : Request.ShaderTypes)
		{
			if (!ShouldCompileInCookedEditor(Request.Material, Request.ShaderMap, ShaderType, Request.VertexFactoryType, Request.PermutationId))
			{
				return;
			}
		}
		// Queued and logged once, by the first thread to set the flag; the material's result is logged when processed.
		if (!Request.Material.GetOnDemandShadersRequested().exchange(true, std::memory_order_relaxed))
		{
			TStringBuilder<256> RequestedShaders;
			for (const FShaderType* ShaderType : Request.ShaderTypes)
			{
				if (RequestedShaders.Len() > 0)
				{
					RequestedShaders << TEXT(", ");
				}
				RequestedShaders << ShaderType->GetName();
			}
			if (Request.PipelineType)
			{
				RequestedShaders << TEXT(" (pipeline ") << Request.PipelineType->GetName() << TEXT(")");
			}
			UE_LOGF(LogMaterial, Log, "Cooked editor on-demand shaders: %ls requests %ls for %ls.",
				*Request.Material.GetAssetPath().ToString(), RequestedShaders.ToString(),
				Request.VertexFactoryType ? Request.VertexFactoryType->GetName() : TEXT("no vertex factory"));
			Queue.Enqueue(FQueuedRequest{ FWeakObjectPtr(Request.Material.GetMaterialInterface()), &Request.Material, Request.Material.GetShaderPlatform() });
		}
	}

	virtual void RequestRecompile(const FMaterial& Material, const FVertexFactoryType* VertexFactoryType, TConstArrayView<const FShaderType*> ShaderTypes) override
	{
		if (!CVarCookedEditorOnDemandShadersCompile.GetValueOnAnyThread() || ShaderTypes.IsEmpty())
		{
			return;
		}
		// The caller keeps rendering with the cooked shaders, so it requests them every frame: queue one request at a time.
		if (!Material.GetOnDemandRecompileRequested().exchange(true, std::memory_order_relaxed))
		{
			Queue.Enqueue(FQueuedRequest{ FWeakObjectPtr(Material.GetMaterialInterface()), &Material, Material.GetShaderPlatform(), VertexFactoryType,
				TArray<const FShaderType*, TInlineAllocator<2>>(ShaderTypes) });
		}
	}

	virtual void RequestRecompile(const FMaterialRecompileRequest& Request) override
	{
		if (!CVarCookedEditorOnDemandShadersCompile.GetValueOnAnyThread() || Request.ShaderTypes.IsEmpty())
		{
			return;
		}
		Queue.Enqueue(FQueuedRequest{ Request.MaterialInterface, Request.Material, Request.ShaderPlatform, Request.VertexFactoryType, Request.ShaderTypes });
	}

private:
	struct FQueuedRequest
	{
		FWeakObjectPtr MaterialInterface;
		/** Only compared, never dereferenced: the resource may be gone by the time the request is processed. */
		const FMaterial* Material = nullptr;
		EShaderPlatform ShaderPlatform = SP_NumPlatforms;
		/** For a recompile request (RequestRecompile). */
		const FVertexFactoryType* VertexFactoryType = nullptr;
		TArray<const FShaderType*, TInlineAllocator<2>> RecompileShaderTypes;
	};

	/**
	 * The queued resource, if the material still has it. The default quality Level (Num) could have requested shaders but GetMaterialResource(Num) returns
	 * current quality level, so if quality levels have changed in the meantime, it can return another, causing a pointer mismatch and leaving the default
	 * in a forever waiting state. This is why we look through all QualityLevels.
	 */
	static FMaterialResource* FindQueuedResource(UMaterialInterface& MaterialInterface, const FQueuedRequest& QueuedRequest)
	{
		for (int32 QualityLevel = 0; QualityLevel < EMaterialQualityLevel::Num; ++QualityLevel)
		{
			FMaterialResource* Resource = MaterialInterface.GetMaterialResource(QueuedRequest.ShaderPlatform, static_cast<EMaterialQualityLevel::Type>(QualityLevel));
			if (Resource && static_cast<const FMaterial*>(Resource) == QueuedRequest.Material)
			{
				return Resource;
			}
		}
		return nullptr;
	}

	/** Would a client ShaderMap already contain this shader. If not, we compile it on demand. */
	static bool ShouldCompileInCookedEditor(const FMaterial& Material, const FMaterialShaderMap& ShaderMap, const FShaderType* ShaderType,
		const FVertexFactoryType* VertexFactoryType, int32 PermutationId)
	{
		const EShaderPermutationFlags ClientFlags = ShaderMap.GetPermutationFlags() & ~(EShaderPermutationFlags::HasEditorOnlyData | EShaderPermutationFlags::IsODSCOnly);
		return !Material.ShouldCacheShaderType(ShaderType, VertexFactoryType, PermutationId, ClientFlags, ShaderMap.GetCompilationOutput());
	}

	void ProcessQueue()
	{
		const double EndSeconds = FPlatformTime::Seconds() + CVarCookedEditorOnDemandShadersBudgetMs.GetValueOnGameThread() / 1000.0;
		TArray<UMaterialInterface*> ReplacedMaterials;
		FQueuedRequest QueuedRequest;
		while (Queue.Dequeue(QueuedRequest))
		{
			Process(QueuedRequest, ReplacedMaterials);
			if (FPlatformTime::Seconds() >= EndSeconds)
			{
				break;
			}
		}

		if (!ReplacedMaterials.IsEmpty())
		{
			// Recreate render states of primitives' cached draw commands which hold cooked map's shaders.
			FObjectCacheContextScope ObjectCacheScope;
			for (IPrimitiveComponent* PrimitiveComponent : ObjectCacheScope.GetContext().GetPrimitivesAffectedByMaterials(ReplacedMaterials))
			{
				PrimitiveComponent->MarkRenderStateDirty();
			}
		}
	}

	void Process(const FQueuedRequest& QueuedRequest, TArray<UMaterialInterface*>& ReplacedMaterials)
	{
		UMaterialInterface* MaterialInterface = Cast<UMaterialInterface>(QueuedRequest.MaterialInterface.Get());
		FMaterialResource* Resource = MaterialInterface ? FindQueuedResource(*MaterialInterface, QueuedRequest) : nullptr;
		if (!Resource)
		{
			// The resource was released or replaced since; a live replacement requests again.
			return;
		}
		if (!QueuedRequest.RecompileShaderTypes.IsEmpty())
		{
			ProcessRecompile(QueuedRequest, *MaterialInterface, *Resource, ReplacedMaterials);
			return;
		}

		const FMaterialShaderMap* ShaderMap = Resource->GetGameThreadShaderMap();
		if (ShaderMap && !ShaderMap->GetShaderMapId().IsCookedId())
		{
			return;
		}

		if (!CVarCookedEditorOnDemandShadersCompile.GetValueOnGameThread())
		{
			Resource->GetOnDemandShadersRequested().store(false, std::memory_order_relaxed);
			return;
		}

		// The material compiles the shaders that only editors use as uncooked ones do: the requested ones, and the others as they're requested.
		TryMakeCompilable(*MaterialInterface, *Resource, ReplacedMaterials);
	}

	/** Makes the resource's cooked shader map compilable, once: if it can't be, the material falls back to the default one. */
	static bool TryMakeCompilable(UMaterialInterface& MaterialInterface, FMaterialResource& Resource, TArray<UMaterialInterface*>& ReplacedMaterials)
	{
		Resource.GetOnDemandShadersRequested().store(true, std::memory_order_relaxed);
		const FString MaterialPath = MaterialInterface.GetPathName();

		if (const TOptional<FString> Reason = CheckCanCompile(MaterialInterface, Resource))
		{
			UE_LOGF(LogMaterial, Log, "Cooked editor on-demand shaders: can't compile %ls: %ls. Material will use default fallback.",
				*MaterialPath, **Reason);
			return false;
		}

		const double StartSeconds = FPlatformTime::Seconds();
		FString FailureReason;
		if (!Resource.TryMakeCookedShaderMapCompilable(FailureReason))
		{
			UE_LOGF(LogMaterial, Warning, "Cooked editor on-demand shaders: couldn't make the cooked shader map of %ls compilable: %ls. Material will use default fallback.",
				*MaterialPath, *FailureReason);
			return false;
		}

		ReplacedMaterials.AddUnique(&MaterialInterface);
		UE_LOGF(LogMaterial, Log, "Cooked editor on-demand shaders: made the cooked shader map of %ls compilable, translated in %.1f ms.",
			*MaterialPath, (FPlatformTime::Seconds() - StartSeconds) * 1000.0);
		return true;
	}

	/** Removes the requested cooked shaders from the material's compilable map, so that rendering compiles them like an uncooked material's missing shaders. */
	static void ProcessRecompile(const FQueuedRequest& QueuedRequest, UMaterialInterface& MaterialInterface, FMaterialResource& Resource, TArray<UMaterialInterface*>& ReplacedMaterials)
	{
		std::atomic<bool>& bRecompileRequested = Resource.GetOnDemandRecompileRequested();
		if (!CVarCookedEditorOnDemandShadersCompile.GetValueOnGameThread())
		{
			bRecompileRequested.store(false, std::memory_order_relaxed);
			return;
		}

		const FMaterialShaderMap* ShaderMap = Resource.GetGameThreadShaderMap();
		if (ShaderMap && ShaderMap->GetShaderMapId().IsCookedId() && !TryMakeCompilable(MaterialInterface, Resource, ReplacedMaterials))
		{
			// Not requested again: the material keeps its cooked shaders.
			return;
		}

		// Requested again for the shaders of other vertex factories, or by frames that still render with the previous map, which removes nothing.
		bRecompileRequested.store(false, std::memory_order_relaxed);
		if (Resource.RemoveImportedShaders(QueuedRequest.VertexFactoryType, QueuedRequest.RecompileShaderTypes))
		{
			ReplacedMaterials.AddUnique(&MaterialInterface);

			TStringBuilder<256> ShaderTypeNames;
			for (const FShaderType* ShaderType : QueuedRequest.RecompileShaderTypes)
			{
				ShaderTypeNames << (ShaderTypeNames.Len() > 0 ? TEXT(", ") : TEXT("")) << ShaderType->GetName();
			}
			UE_LOGF(LogMaterial, Log, "Cooked editor on-demand shaders: compiling %ls of %ls for %ls again, replacing the cooked ones.",
				ShaderTypeNames.ToString(), *MaterialInterface.GetPathName(),
				QueuedRequest.VertexFactoryType ? QueuedRequest.VertexFactoryType->GetName() : TEXT("no vertex factory"));
		}
	}

	TQueue<FQueuedRequest, EQueueMode::Mpsc> Queue;
};

static IMaterialOnDemandShaderProvider* GetCookedEditorProvider()
{
	static FCookedEditorOnDemandShaderProvider* const Provider = []() -> FCookedEditorOnDemandShaderProvider*
	{
		if (!GIsEditor || !FApp::CanEverRender() || !CVarCookedEditorOnDemandShaders.GetValueOnAnyThread())
		{
			return nullptr;
		}

		ensureMsgf(ShouldCompileODSCOnlyShaders(), TEXT("Cooked editor: ODSC-only shaders aren't compiled (r.ShaderCompiler.JobCacheDDC is off), "
			"so the editor-only shaders that cooked maps lack won't be compiled on demand."));

		return new FCookedEditorOnDemandShaderProvider();
	}();
	return Provider;
}

} // namespace UE::MaterialOnDemandShaders::Private
#endif // WITH_EDITOR
