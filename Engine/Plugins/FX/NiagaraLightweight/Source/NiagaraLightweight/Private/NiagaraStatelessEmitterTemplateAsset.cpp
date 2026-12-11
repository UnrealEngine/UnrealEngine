// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraStatelessEmitterTemplateAsset.h"
#include "Stateless/NiagaraStatelessModule.h"

#include "ComputeFramework/ComputeKernelPermutationSet.h"
#include "ComputeFramework/ComputeKernelPermutationVector.h"
#include "ComputeFramework/ShaderParameterMetadataAllocation.h"
#include "ComputeFramework/ComputeKernelShared.h"
#include "ComputeFramework/ComputeKernelShader.h"

#include "Misc/App.h"
#include "PipelineStateCache.h"
#include "RHI.h"
#include "ShaderParameterStruct.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"

#if WITH_EDITOR
#include "ComputeFramework/ComputeFramework.h"
#include "ComputeFramework/ComputeKernelCompileResult.h"
#include "Interfaces/ITargetPlatform.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "NiagaraSystem.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/NiagaraStatelessSimulationShader.h"
#include "RenderingAvailable.h"
#include "UObject/UObjectIterator.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraStatelessEmitterTemplateAsset)

namespace NiagaraStatelessEmitterTemplateAssetLocal
{
	static void ReleaseAfterAsyncRenderGraphWork(TRefCountPtr<FComputeKernelShaderMap> ShaderMap, TSharedPtr<FShaderParametersMetadata> ShaderParametersMetadata)
	{
		if (!ShaderMap && !ShaderParametersMetadata)
		{
			return;
		}

		ENQUEUE_RENDER_COMMAND(NiagaraStatelessReleaseKernel)(
			[ShaderMap, ShaderParametersMetadata](FRHICommandListImmediate&)
			{
				UE::Tasks::Launch(
					UE_SOURCE_LOCATION,
					[ShaderMap, ShaderParametersMetadata]()
					{
					},
					FRDGBuilder::GetAsyncExecuteTask()
				);
			}
		);
	}
}

void UNiagaraStatelessEmitterTemplateAsset::PostLoad()
{
	Super::PostLoad();
}

void UNiagaraStatelessEmitterTemplateAsset::InitModulesAndAttributes()
{
	TSharedPtr<FShaderParametersMetadata> PreviousShaderParametersMetadata = ShaderParametersMetadata;
	TRefCountPtr<FComputeKernelShaderMap> PreviousShaderMap = KernelResource ? KernelResource->GetGameThreadShaderMap() : nullptr;

	Super::InitModulesAndAttributes();
#if WITH_EDITOR
	RebuildLiveKernelResource();
#endif

	NiagaraStatelessEmitterTemplateAssetLocal::ReleaseAfterAsyncRenderGraphWork(MoveTemp(PreviousShaderMap), MoveTemp(PreviousShaderParametersMetadata));
}

void UNiagaraStatelessEmitterTemplateAsset::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	if (!bBuildComputeShader)
	{
		return;
	}

#if WITH_EDITORONLY_DATA
	if (Ar.IsSaving())
	{
		if (Ar.IsCooking())
		{
			const TArray<TUniquePtr<FComputeKernelResource>>* ResourcesPtr = CookedResources.Find(Ar.CookingTarget());
			int32 NumResources = ResourcesPtr ? ResourcesPtr->Num() : 0;
			Ar << NumResources;
			if (ResourcesPtr)
			{
				for (const TUniquePtr<FComputeKernelResource>& Resource : *ResourcesPtr)
				{
					Resource->SerializeShaderMap(Ar);
				}
			}
		}
		else
		{
			int32 NumResources = KernelResource ? 1 : 0;
			Ar << NumResources;
			if (KernelResource)
			{
				KernelResource->SerializeShaderMap(Ar);
			}
		}
		return;
	}
#endif // WITH_EDITORONLY_DATA

	if (Ar.IsLoading())
	{
		int32 NumResources = 0;
		Ar << NumResources;

		for (int32 i = 0; i < NumResources; ++i)
		{
			TUniquePtr<FComputeKernelResource> Resource = MakeUnique<FComputeKernelResource>();
			Resource->SerializeShaderMap(Ar);

			FComputeKernelShaderMap* ShaderMap = Resource->GetGameThreadShaderMap();
			if (ShaderMap && GMaxRHIShaderPlatform == ShaderMap->GetShaderPlatform())
			{
				KernelResource = MoveTemp(Resource);
			}
		}
	}
}

void UNiagaraStatelessEmitterTemplateAsset::BeginDestroy()
{
#if WITH_EDITOR
	if (KernelResource)
	{
		KernelResource->CancelCompilation();
	}
#if WITH_EDITORONLY_DATA
	for (auto& Pair : CookedResources)
	{
		for (TUniquePtr<FComputeKernelResource>& Resource : Pair.Value)
		{
			if (Resource)
			{
				Resource->CancelCompilation();
			}
		}
	}
#endif
#endif

	TRefCountPtr<FComputeKernelShaderMap> ShaderMap = KernelResource ? KernelResource->GetGameThreadShaderMap() : nullptr;
	NiagaraStatelessEmitterTemplateAssetLocal::ReleaseAfterAsyncRenderGraphWork(MoveTemp(ShaderMap), ShaderParametersMetadata);

	Super::BeginDestroy();
}

#if WITH_EDITOR

const FComputeKernelCompileResults* UNiagaraStatelessEmitterTemplateAsset::GetCompilationResults() const
{
	return KernelResource ? &KernelResource->GetCompilationResults() : nullptr;
}

bool UNiagaraStatelessEmitterTemplateAsset::IsKernelCompiling() const
{
	return bBuildComputeShader && KernelResource && !KernelResource->IsCompilationFinished();
}

TShaderRef<FComputeKernelShader> UNiagaraStatelessEmitterTemplateAsset::GetKernelShader() const
{
	if (!bBuildComputeShader || !KernelResource)
	{
		return TShaderRef<FComputeKernelShader>();
	}
	return KernelResource->GetShaderGameThread(0);
}

void UNiagaraStatelessEmitterTemplateAsset::BeginCacheForCookedPlatformData(const ITargetPlatform* TargetPlatform)
{
	Super::BeginCacheForCookedPlatformData(TargetPlatform);

	if (!bBuildComputeShader)
	{
		return;
	}

	TArray<FName> ShaderFormats;
	TargetPlatform->GetAllTargetedShaderFormats(ShaderFormats);

	TArray<TUniquePtr<FComputeKernelResource>>& Resources = CookedResources.FindOrAdd(TargetPlatform);
	Resources.Reset();

	for (const FName& ShaderFormat : ShaderFormats)
	{
		const EShaderPlatform ShaderPlatform = ShaderFormatToLegacyShaderPlatform(ShaderFormat);
		TUniquePtr<FComputeKernelResource> Resource = MakeUnique<FComputeKernelResource>();
		SetupAndCacheResource(*Resource, ShaderPlatform, TargetPlatform);
		Resources.Add(MoveTemp(Resource));
	}
}

bool UNiagaraStatelessEmitterTemplateAsset::IsCachedCookedPlatformDataLoaded(const ITargetPlatform* TargetPlatform)
{
	if (!bBuildComputeShader)
	{
		return true;
	}

	const TArray<TUniquePtr<FComputeKernelResource>>* ResourcesPtr = CookedResources.Find(TargetPlatform);
	if (!ResourcesPtr)
	{
		return true;
	}

	for (const TUniquePtr<FComputeKernelResource>& Resource : *ResourcesPtr)
	{
		if (Resource && !Resource->IsCompilationFinished())
		{
			return false;
		}
	}
	return true;
}

void UNiagaraStatelessEmitterTemplateAsset::ClearCachedCookedPlatformData(const ITargetPlatform* TargetPlatform)
{
	CookedResources.Remove(TargetPlatform);
	Super::ClearCachedCookedPlatformData(TargetPlatform);
}

void UNiagaraStatelessEmitterTemplateAsset::ClearAllCachedCookedPlatformData()
{
	CookedResources.Reset();
	Super::ClearAllCachedCookedPlatformData();
}

#endif // WITH_EDITOR

bool UNiagaraStatelessEmitterTemplateAsset::HasComputeShader() const
{
	return bBuildComputeShader && KernelResource && KernelResource->GetShaderGameThread(0).IsValid();
}

TShaderRef<FShader> UNiagaraStatelessEmitterTemplateAsset::GetComputeShader() const
{
	if (!bBuildComputeShader || !KernelResource)
	{
		return TShaderRef<FShader>();
	}

	return KernelResource->GetShader(0);
}

#if WITH_EDITOR

static FString NiagaraStatelessSanitizeVariableName(const FName VariableName)
{
	FString SanitizedName(VariableName.ToString());
	SanitizedName.ReplaceInline(TEXT("."), TEXT(""));
	return SanitizedName;
}

static const TCHAR* NiagaraStatelessGetVariableHlslType(const FNiagaraTypeDefinition& TypeDef)
{
	if (TypeDef == FNiagaraTypeDefinition::GetFloatDef())
	{
		return TEXT("float");
	}
	if (TypeDef == FNiagaraTypeDefinition::GetVec2Def())
	{
		return TEXT("float2");
	}
	if (TypeDef == FNiagaraTypeDefinition::GetVec3Def() || TypeDef == FNiagaraTypeDefinition::GetPositionDef())
	{
		return TEXT("float3");
	}
	if (TypeDef == FNiagaraTypeDefinition::GetVec4Def() || TypeDef == FNiagaraTypeDefinition::GetColorDef() || TypeDef == FNiagaraTypeDefinition::GetQuatDef())
	{
		return TEXT("float4");
	}
	if (TypeDef == FNiagaraTypeDefinition::GetIntDef())
	{
		return TEXT("int");
	}
	
	checkNoEntry();
	return TEXT("");
}

FString UNiagaraStatelessEmitterTemplateAsset::GenerateHLSLSource() const
{
	FString HlslOutput;

	HlslOutput.Append(TEXT("// Copyright Epic Games, Inc. All Rights Reserved.\n\n"));
	HlslOutput.Append(TEXT("#include \"/Plugin/FX/Niagara/Private/NiagaraQuaternionUtils.ush\"\n"));
	HlslOutput.Append(TEXT("#include \"/Plugin/FX/Niagara/Private/Stateless/NiagaraStatelessCommon.ush\"\n"));

	HlslOutput.Append(TEXT("\n"));
	HlslOutput.Append(TEXT("#define PARTICLE_ATTRIBUTES \\\n"));

	TConstArrayView<FNiagaraVariableBase> ShaderOutputVars = GetShaderOutputVariables();
	if (ShaderOutputVars.Num() > 0)
	{
		TConstArrayView<FNiagaraVariableBase> AllImplicitVariables = GetImplicitVariables();
		for (const FNiagaraVariableBase& Var : AllImplicitVariables)
		{
			const TCHAR* HlslType = NiagaraStatelessGetVariableHlslType(Var.GetType());
			const FString HlslName = NiagaraStatelessSanitizeVariableName(Var.GetName());
			HlslOutput.Appendf(TEXT("\tPARTICLE_ATTRIBUTE_OUTPUT_IMPLICIT(%s, %s) \\\n"), HlslType, *HlslName);
		}
		for (const FNiagaraVariableBase& Var : ShaderOutputVars)
		{
			if (AllImplicitVariables.Contains(Var))
			{
				continue;
			}
			const TCHAR* HlslType = NiagaraStatelessGetVariableHlslType(Var.GetType());
			const FString HlslName = NiagaraStatelessSanitizeVariableName(Var.GetName());
			HlslOutput.Appendf(TEXT("\tPARTICLE_ATTRIBUTE_OUTPUT(%s, %s) \\\n"), HlslType, *HlslName);
		}
	}

	HlslOutput.Append(TEXT("\n"));
	HlslOutput.Append(TEXT("#define PARTICLE_MODULES \\\n"));

	TConstArrayView<TObjectPtr<UClass>> AllModules = GetModules();
	for (int32 iModule = 0; iModule < AllModules.Num(); ++iModule)
	{
		const UClass* ModuleClass = AllModules[iModule];
		const UNiagaraStatelessModule* Module = ModuleClass ? ModuleClass->GetDefaultObject<UNiagaraStatelessModule>() : nullptr;
		const TCHAR* ShaderTemplatePath = Module ? Module->GetShaderTemplatePath() : nullptr;

		FString ShortClassName = ModuleClass ? ModuleClass->GetName() : TEXT("Unknown");
		ShortClassName.RemoveFromStart(TEXT("NiagaraStatelessModule_"));

		if (ShaderTemplatePath == nullptr)
		{
			HlslOutput.Appendf(TEXT("\tPARTICLE_MODULE(Null) /* %s */ \\\n"), *ShortClassName);
		}
		else
		{
			HlslOutput.Appendf(TEXT("\tPARTICLE_MODULE(%s) \\\n"), *ShortClassName);
		}
	}

	HlslOutput.Append(TEXT("\n"));
	HlslOutput.Append(TEXT("#include \"/Plugin/FX/Niagara/Private/Stateless/Template/GenerateCS_PreModules.ush\"\n"));
	HlslOutput.Append(TEXT("\n"));

	for (int32 iModule = 0; iModule < AllModules.Num(); ++iModule)
	{
		const UClass* ModuleClass = AllModules[iModule];
		const UNiagaraStatelessModule* Module = ModuleClass ? ModuleClass->GetDefaultObject<UNiagaraStatelessModule>() : nullptr;
		const TCHAR* ShaderTemplatePath = Module ? Module->GetShaderTemplatePath() : nullptr;
		if (ShaderTemplatePath)
		{
			HlslOutput.Appendf(TEXT("#include \"%s\"\n"), ShaderTemplatePath);
		}
	}

	HlslOutput.Append(TEXT("\n"));
	HlslOutput.Append(TEXT("#include \"/Plugin/FX/Niagara/Private/Stateless/Template/GenerateCS_PostModules.ush\"\n"));

	return HlslOutput;
}

void UNiagaraStatelessEmitterTemplateAsset::RebuildLiveKernelResource()
{
	if (!bBuildComputeShader || !FApp::CanEverRender() || HasAnyFlags(RF_ClassDefaultObject | RF_Transient))
	{
		return;
	}

	if (KernelResource)
	{
		KernelResource->CancelCompilation();
	}

	const EShaderPlatform ShaderPlatform = GShaderPlatformForFeatureLevel[GMaxRHIFeatureLevel];
	KernelResource = MakeUnique<FComputeKernelResource>();
	SetupAndCacheResource(*KernelResource, ShaderPlatform, nullptr);
}

UE::RenderCore::FOnRenderingAvailableRegistration UNiagaraStatelessEmitterTemplateAsset::RenderingAvailableRegistration(ERenderingAvailablePhase::Resources, &UNiagaraStatelessEmitterTemplateAsset::HandleRenderingAvailable);

// Templates initialized while the process could not render built no live kernel.
void UNiagaraStatelessEmitterTemplateAsset::HandleRenderingAvailable()
{
	TArray<UNiagaraStatelessEmitterTemplateAsset*> RebuiltTemplates;
	UE::RenderCore::RedoForAllObjects<UNiagaraStatelessEmitterTemplateAsset>([&RebuiltTemplates](UNiagaraStatelessEmitterTemplateAsset& Template)
	{
		if (!Template.bBuildComputeShader || Template.HasAnyFlags(RF_Transient) || Template.KernelResource || !Template.ShaderParametersMetadata.IsValid())
		{
			return;
		}
		Template.RebuildLiveKernelResource();
		RebuiltTemplates.Add(&Template);
	});

	if (RebuiltTemplates.IsEmpty())
	{
		return;
	}

	// The compiled kernels are applied, and the emitters using them updated, only by the Compute Framework's editor tick, which
	// a host that brings rendering up late need not run. Finishing the compiles here applies them before anything renders.
	for (UNiagaraStatelessEmitterTemplateAsset* Template : RebuiltTemplates)
	{
		Template->KernelResource->FinishCompilation();
	}

	// Each tick finalizes compiled kernels within a time budget, so it is repeated until none is outstanding. The compiles have
	// all finished, so each tick makes progress; the cap only guards against a kernel that never reports finished.
	constexpr int32 MaxCompilationTicks = 1000;
	for (int32 TickIndex = 0; TickIndex < MaxCompilationTicks; ++TickIndex)
	{
		ComputeFramework::TickCompilation(/*DeltaSeconds*/ 0.0f);
		const bool bAnyOutstanding = RebuiltTemplates.ContainsByPredicate([](const UNiagaraStatelessEmitterTemplateAsset* Template)
		{
			return Template->KernelResource && !Template->KernelResource->IsCompilationFinished();
		});
		if (!bAnyOutstanding)
		{
			break;
		}
	}
}

void UNiagaraStatelessEmitterTemplateAsset::SetupAndCacheResource(FComputeKernelResource& Resource, EShaderPlatform Platform, const ITargetPlatform* TargetPlatform)
{
	const FString HlslSource = GenerateHLSLSource();

	FSHAHash SourceHash;
	{
		FSHA1 HashState;
		HashState.UpdateWithString(*HlslSource, HlslSource.Len());
		HashState.Final();
		HashState.GetHash(&SourceHash.Hash[0]);
	}
	FString HashKey;
	SourceHash.AppendString(HashKey);

	// Create defines
	TSharedPtr<FComputeKernelDefinitionSet> DefinitionSet = MakeShared<FComputeKernelDefinitionSet>();
	DefinitionSet->Defines.Emplace(TEXT("THREADGROUP_SIZE"),                       FString::FromInt(NiagaraStateless::FSimulationShader::ThreadGroupSize));
	DefinitionSet->Defines.Emplace(TEXT("NIAGARA_STATELESS_NUM_OUTPUT_COMPONENTS"), FString::FromInt(NumShaderOutputVariables));
	DefinitionSet->Defines.Emplace(TEXT("GPU_SIMULATION"),                         TEXT("1"));

	TSharedPtr<FComputeKernelPermutationVector> PermutationVector = MakeShared<FComputeKernelPermutationVector>();
	TUniquePtr<FShaderParametersMetadataAllocations> MetadataAllocations = MakeUnique<FShaderParametersMetadataAllocations>();

	const FString FriendlyName = GetPathName();
	const FName AssetPath = GetOutermost()->GetFName();
	const ERHIFeatureLevel::Type FeatureLevel = GetMaxSupportedFeatureLevel(Platform);
	static const TMap<FString, FString> EmptySources;

	Resource.SetupResource(
		FeatureLevel,
		FriendlyName,
		TEXT("StatelessMain"),
		HashKey,
		HlslSource,
		EmptySources,
		EmptySources,
		DefinitionSet,
		PermutationVector,
		MetadataAllocations,
		ShaderParametersMetadata.Get(),
		AssetPath
	);

	if (TargetPlatform == nullptr)
	{
		Resource.OnCompilationComplete().BindWeakLambda(
			this,
			[this](FComputeKernelResource const* /*Completed*/)
			{
				{
					FNiagaraSystemUpdateContext UpdateContext;
					for (TObjectIterator<UNiagaraStatelessEmitter> It; It; ++It)
					{
						UNiagaraStatelessEmitter* Emitter = *It;
						const UNiagaraStatelessEmitterTemplate* EmitterTemplate = Emitter ? Emitter->GetEmitterTemplate() : nullptr;
						if (EmitterTemplate == this && !EmitterTemplate->IsModifyingTemplate())
						{
							if (UNiagaraSystem* System = Emitter->GetTypedOuter<UNiagaraSystem>())
							{
								UpdateContext.Add(System, true);
							}
						}
					}
				}
				OnKernelCompilationCompleteDelegate.Broadcast();
			}
		);
	}

	const bool bApplyForRendering = (TargetPlatform == nullptr);
	const bool bSynchronous = false;
	Resource.CacheShaders(Platform, TargetPlatform, bApplyForRendering, bSynchronous);
}

#endif // WITH_EDITOR
