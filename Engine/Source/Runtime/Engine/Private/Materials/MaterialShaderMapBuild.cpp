// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialShader.h"
#include "MaterialShared.h"
#include "MaterialShaderMapLayout.h"
#include "MaterialShaderCompileTimesPrivate.h"
#include "Materials/MaterialSharedPrivate.h"
#include "Materials/Material.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialInsights.h"
#include "Materials/MaterialInterface.h"
#include "MeshMaterialShader.h"
#include "MeshMaterialShaderType.h"
#include "Async/EventCount.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DerivedDataCache.h"
#include "DerivedDataRequestOwner.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Hash/Blake3.h"
#include "HLSLMaterialTranslator.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "MaterialDomain.h"
#include "Materials/Translation/MaterialTranslator.h"
#include "Misc/FileHelper.h"
#include "Misc/PathViews.h"
#include "Misc/ScopeRWLock.h"
#include "ParameterCollection.h"
#include "ProfilingDebugging/CookStats.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "RenderUtils.h"
#include "SceneInterface.h"
#include "Serialization/ShaderKeyGenerator.h"
#include "ShaderCacheSandbox.h"
#include "ShaderCompiler.h"
#include "ShaderPlatformConfig.h"
#include "ShaderSerialization.h"
#include "Stats/StatsMisc.h"
#include "Stats/StatsTrace.h"
#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif
#if WITH_EDITOR
#include "Algo/Sort.h"
#include "Containers/AnsiString.h"
#include "Cooker/CookDependency.h"
#include "Cooker/CookDependencyContext.h"
#include "Cooker/CookEvents.h"
#include "Interfaces/ITargetPlatform.h"
#include "MaterialCachedData.h"
#include "MaterialKeyGeneratorContext.h"
#include "Misc/ConfigCacheIni.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Tasks/Task.h"
#endif

// defined in the same module (Material.cpp)
bool PoolSpecialMaterialsCompileJobs();

static TAutoConsoleVariable<FString> CVarMaterialShaderMapDump(
	TEXT("r.Material.ShaderMapDump"),
	"",
	TEXT("Outputs a textual dump of all shader maps found for the given named material (specified by path).\n")
	TEXT("Note that this will include any instances of said material created by a MaterialInstance.\n")
	TEXT("Files (.txt extension) will be dumped to Saved\\MaterialShaderMaps named with the DDC key hash.\n"),
	ECVF_ReadOnly);

#if WITH_EDITOR
static TAutoConsoleVariable<FString> CVarShaderCompilerDebugDDCKeyAsset(
	TEXT("r.ShaderCompiler.DebugDDCKeyAsset"),
	FString(),
	TEXT("if set, assets containing this name will print their full DDC key hash information when requested"),
	ECVF_Default
);

static TAutoConsoleVariable<bool> CVarValidateMaterialShaderMapDDCKeys(
	TEXT("r.MaterialShaderMap.ValidateDDCKeys"),
	true,
	TEXT("If enabled, every material shader map deserialized from the derived data cache has its key recomputed ")
	TEXT("from the deserialized data and verified against the request key, to catch cache corruption. The recompute ")
	TEXT("runs asynchronously on a worker task and is joined during FShaderCompilingManager::FinishAllCompilation."),
	ECVF_Default
);

namespace MaterialShaderMapKeyValidation
{
	static std::atomic<int32> PendingCount = 0;
	static std::atomic<bool> bMismatchDetected = false;
}
#endif // WITH_EDITOR

#if ENABLE_COOK_STATS
namespace MaterialShaderCookStats
{
	static FCookStats::FDDCResourceUsageStats UsageStats;
	static FCookStatsManager::FAutoRegisterCallback RegisterCookStats([](FCookStatsManager::AddStatFuncRef AddStat)
	{
		UsageStats.LogStats(AddStat, TEXT("MaterialShader.Usage"), TEXT(""));
	});
}
#endif

#if WITH_EDITOR
/** Creates a string key for the derived data cache given a shader map id. */
FUtf8String GetMaterialShaderMapKeyString(const FMaterialShaderMapId& ShaderMapId,
	const FConservativeShaderParameters& ShaderParameters, EShaderPlatform Platform,
	bool bIncludeKeyStringShaderDependencies)
{
	TUtf8StringBuilder<2048> ShaderMapKeyBuilder;
	FMaterialKeyGeneratorContext Context(ShaderMapKeyBuilder, Platform);
	Context.SetFlags(EMaterialKeyInclude::ShaderDependencies, bIncludeKeyStringShaderDependencies);
	RecordOrEmitMaterialShaderMapKey(Context, ShaderMapId, ShaderParameters);

	return FUtf8String(ShaderMapKeyBuilder);
}

void RecordOrEmitMaterialShaderMapKey(FMaterialKeyGeneratorContext& Context,
	const FMaterialShaderMapId& ShaderMapId, const FConservativeShaderParameters& ShaderParameters)
{
	check(!Context.IsLoading());
	RecordOrEmitMaterialShaderMapKey(Context, const_cast<FMaterialShaderMapId&>(ShaderMapId),
		const_cast<FConservativeShaderParameters&>(ShaderParameters));
}

/**
 * Creates a ShaderKey for a given a shader map id, or saves and loads the fields of the ShaderMapId
 * for creating the ShaderKey later.
 */
void RecordOrEmitMaterialShaderMapKey(FMaterialKeyGeneratorContext& Context,
	FMaterialShaderMapId& ShaderMapId, FConservativeShaderParameters& ShaderParameters)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(RecordOrEmitMaterialShaderMapKey);

	FName Format = Context.GetShaderFormat();
	EShaderPlatform Platform = Context.GetShaderPlatform();

	// Emitting and recording are mutually exclusive and we rely on that
	check(!(Context.IsRecording() && Context.IsEmitting()));
	
	if (Context.IsRecording())
	{
		Context.RecordObjectStart("ShaderMapId");
		ShaderMapId.RecordAndEmit(Context);
		Context.RecordObjectEnd();

		Context.RecordObjectStart("ShaderParameters");
		ShaderParameters.Record(Context);
		Context.RecordObjectEnd();
	}
	else
	{
		FShaderKeyGenerator& KeyGen = Context.GetKeyGenIfEmittingChecked();

		KeyGen.AppendDebugText(TEXTVIEW("MATSM_"));
		KeyGen.Append(GetMaterialShaderMapDDCGuid());
		KeyGen.AppendSeparator();

		KeyGen.Append(Format);
		KeyGen.AppendSeparator();
		KeyGen.Append(GetTargetPlatformManagerRef().ShaderFormatVersion(Format));
		KeyGen.AppendSeparator();

		if (Context.HasAllFlags(EMaterialKeyInclude::Globals))
		{
			ShaderMapAppendKey(Platform, KeyGen);
		}
		ShaderMapId.RecordAndEmit(Context);

		FMemoryHasherBlake3 EnvHasher;

		// Hash any modifications applied to the compilation environment for each shadertype that will be compiled.
		// When the shadermap ID is constructed, individual shadertype dependencies are added for any pipelines, hence
		// we don't need to have equivalent hashing code for the pipeline dependencies.
		for (const FShaderTypeDependency& TypeDep : ShaderMapId.ShaderTypeDependencies)
		{
			const FShaderType* ShaderType = FindShaderTypeByName(TypeDep.ShaderTypeName);
			if (const FMaterialShaderType* MatShaderType = ShaderType->GetMaterialShaderType())
			{
				if (MatShaderType->ShouldCompilePermutation(Platform, ShaderParameters, TypeDep.PermutationId, ShaderMapId.GetPermutationFlags()))
				{
					FShaderCompilerEnvironment EnvModifications(EnvHasher);
					MatShaderType->SetupCompileEnvironment(Platform, ShaderParameters, TypeDep.PermutationId, ShaderMapId.GetPermutationFlags(), EnvModifications);
					EnvModifications.SerializeEverythingButFiles(EnvHasher);
				}
			}
			else if (const FMeshMaterialShaderType* MeshMatShaderType = ShaderType->GetMeshMaterialShaderType())
			{
				for (const FVertexFactoryTypeDependency& VFDep : ShaderMapId.VertexFactoryTypeDependencies)
				{
					const FVertexFactoryType* VFType = FindVertexFactoryType(VFDep.VertexFactoryTypeName);
					const bool bVFShouldCache = FMeshMaterialShaderType::ShouldCompileVertexFactoryPermutation(Platform, ShaderParameters, VFType, ShaderType, ShaderMapId.GetPermutationFlags());
					const bool bShaderShouldCache = MeshMatShaderType->ShouldCompilePermutation(Platform, ShaderParameters, VFType, TypeDep.PermutationId, ShaderMapId.GetPermutationFlags());
					if (bVFShouldCache && bShaderShouldCache)
					{
						FShaderCompilerEnvironment EnvModifications(EnvHasher);
						VFType->ModifyCompilationEnvironment(FVertexFactoryShaderPermutationParameters(Platform, ShaderParameters, VFType, ShaderType, ShaderMapId.GetPermutationFlags()), EnvModifications);
						MeshMatShaderType->SetupCompileEnvironment(Platform, ShaderParameters, VFType, TypeDep.PermutationId, ShaderMapId.GetPermutationFlags(), EnvModifications);
						EnvModifications.SerializeEverythingButFiles(EnvHasher);
					}
				}
			}
		}
		KeyGen.AppendDebugText(TEXTVIEW("_EMH_"));
		KeyGen.Append(EnvHasher.Finalize());
		KeyGen.AppendSeparator();

		if (Context.HasAllFlags(EMaterialKeyInclude::Globals))
		{
			FMaterialAttributeDefinitionMap::AppendDDCKey(KeyGen);
		}
		FShaderCompileUtilities::AppendGBufferDDCKey(Platform, KeyGen);
		FHLSLMaterialTranslator::AppendVersion(KeyGen, Platform);

		if (ShaderMapId.bUsingNewHLSLGenerator)
		{
			MaterialTranslation::AppendMaterialIRTranslationVersion(KeyGen);

			// Loop iterations are validated against this setting, so whether a translation succeeds depends on it.
			KeyGen.AppendDebugText(TEXTVIEW("_MaxLoopIterations_"));
			KeyGen.Append(FShaderPlatformConfig::GetMaxMaterialLoopIterations(Platform));
			KeyGen.AppendSeparator();
		}

		// Translation fails when a material uses more parameter collections than the limit, so whether it succeeds
		// depends on it. Keyed only when not the default, so projects using the default keep their keys.
		const int32 MaxNumParameterCollections = GetMaxNumParameterCollectionsPerMaterial(Platform);
		if (MaxNumParameterCollections != DefaultMaxNumParameterCollectionsPerMaterial)
		{
			KeyGen.AppendDebugText(TEXTVIEW("_MaxParameterCollections_"));
			KeyGen.Append(MaxNumParameterCollections);
			KeyGen.AppendSeparator();
		}
	}
}

static UE::DerivedData::FCacheKey GetMaterialShaderMapKey(const FUtf8StringView MaterialShaderMapKey)
{
	static UE::DerivedData::FCacheBucket Bucket = UE::Shaders::Internal::MakeCacheBucket(UTF8TEXTVIEW("MaterialShaderMap"), TEXTVIEW("MaterialShader"));
	return {Bucket, FIoHash::HashBuffer(MakeMemoryView(MaterialShaderMapKey))};
}

static UE::FSharedString GetMaterialShaderMapName(const FStringView MaterialPath, const FMaterialShaderMapId& ShaderMapId, const EShaderPlatform Platform)
{
	FName FeatureLevelName;
	GetFeatureLevelName(ShaderMapId.FeatureLevel, FeatureLevelName);
	return UE::FSharedString(WriteToString<256>(MaterialPath,
		TEXTVIEW(" ["), FDataDrivenShaderPlatformInfo::GetName(Platform),
		TEXTVIEW(", "), FeatureLevelName,
		TEXTVIEW(", "), LexToString(ShaderMapId.QualityLevel),
		TEXTVIEW("]")));
}


FCbWriter& operator<<(FCbWriter& Writer, const EShaderPermutationFlags& PermutationFlags)
{
	Writer << static_cast<uint32>(PermutationFlags);
	return Writer;
}

bool LoadFromCompactBinary(FCbFieldView Field, EShaderPermutationFlags& OutPermutationFlags)
{
	OutPermutationFlags = EShaderPermutationFlags::None;
	uint32 IntValue = Field.AsUInt32();
	if (Field.HasError())
	{
		return false;
	}
	OutPermutationFlags = static_cast<EShaderPermutationFlags>(IntValue);
	return true;
}

#endif // WITH_EDITOR

#if WITH_EDITOR

namespace UE::MaterialInterface::Private
{

void FRecordedMaterialResourceForCooking::Save(FCbWriter& Writer) const
{
	Writer.BeginArray();
	Writer << ShaderPlatform;
	Writer << ExpressionIncludes;
	Writer.BeginObject();
	FMaterialKeyGeneratorContext KeyGenContext(Writer, ShaderPlatform);
	KeyGenContext.RemoveFlags(EMaterialKeyInclude::Globals | EMaterialKeyInclude::UObjectData);
	RecordOrEmitMaterialShaderMapKey(KeyGenContext, ShaderMapId, ShaderParameters);
	Writer.EndObject();
	Writer.EndArray();
}

bool FRecordedMaterialResourceForCooking::TryLoad(FCbFieldView Field)
{
	*this = FRecordedMaterialResourceForCooking();

	FCbFieldViewIterator ElementIter = Field.CreateViewIterator();
	if (!LoadFromCompactBinary(ElementIter++, ShaderPlatform))
	{
		return false;
	}
	if (!LoadFromCompactBinary(ElementIter++, ExpressionIncludes))
	{
		return false;
	}
	FCbObjectView ObjectView = ElementIter.AsObjectView();
	if ((ElementIter++).HasError())
	{
		return false;
	}
	FMaterialKeyGeneratorContext KeyGenContext(ObjectView, ShaderPlatform);
	KeyGenContext.RemoveFlags(EMaterialKeyInclude::Globals | EMaterialKeyInclude::UObjectData);
	RecordOrEmitMaterialShaderMapKey(KeyGenContext, ShaderMapId, ShaderParameters);
	if (KeyGenContext.HasLoadError())
	{
		return false;
	}
	return true;
}

} // namespace UE::MaterialInterface::Private

bool LoadFromCompactBinary(FCbFieldView Field,
	UE::MaterialInterface::Private::FRecordedMaterialResourceForCooking& OutValue)
{
	return OutValue.TryLoad(Field);
}

namespace UE::MaterialInterface::Private
{

// DDC Key for Material structs saved in incremental cook artifacts, bump when changing related classes which
// can be loaded/saved to CompactBinary
#define MATERIAL_CLASS_INCREMENTALCOOK_VER TEXT("C5ABF32F-C64F-453B-AD7E-A5B2FD9FD64E")

TMap<EShaderPlatform, FBlake3Hash> GShaderMapPlatformHashes;
FRWLock GShaderMapPlatformHashesLock;

FBlake3Hash GetShaderPlatformIncrementalCookHash(EShaderPlatform ShaderPlatform)
{
	{
		FReadScopeLock ScopeLock(GShaderMapPlatformHashesLock);
		const FBlake3Hash* ExistingHash = GShaderMapPlatformHashes.Find(ShaderPlatform);
		if (ExistingHash)
		{
			return *ExistingHash;
		}
	}

	FBlake3 Hasher;
	FShaderKeyGenerator KeyGen([&Hasher](const void* Data, uint64 Size)
		{
			Hasher.Update(Data, Size);
		});
	ShaderMapAppendKey(ShaderPlatform, KeyGen);
	FBlake3Hash Hash = Hasher.Finalize();

	FWriteScopeLock ScopeLock(GShaderMapPlatformHashesLock);
	GShaderMapPlatformHashes.FindOrAdd(ShaderPlatform, Hash);
	return Hash;
}

void HashMaterialStaticClassDependenciesForCook(FAppendToClassSchemaContext& Context)
{
	Context.Update(&GetMaterialShaderMapDDCGuid(), sizeof(GetMaterialShaderMapDDCGuid()));

	FShaderKeyGenerator KeyGen([&Context](const void* Data, uint64 Size) { Context.Update(Data, Size); });
	FMaterialAttributeDefinitionMap::AppendDDCKey(KeyGen);

	// Record the data used by all FPlatformTypeLayoutParameters by appending a default-constructed one.
	FPlatformTypeLayoutParameters LayoutParams;
	LayoutParams.Append(KeyGen);

	bool bSupportCookedEditorConfigValue = false;
	GConfig->GetBool(TEXT("CookedEditorSettings"), TEXT("bSupportCookedEditor"), bSupportCookedEditorConfigValue, GGameIni);
	uint8 Byte = bSupportCookedEditorConfigValue ? 1 : 0;
	Context.Update(&Byte, sizeof(Byte));

	for (EMaterialQualityLevel::Type QualityLevel = static_cast<EMaterialQualityLevel::Type>(0);
		QualityLevel < EMaterialQualityLevel::Type::Num;
		QualityLevel = static_cast<EMaterialQualityLevel::Type>(static_cast<uint32>(QualityLevel) + 1))
	{
		TStringBuilder<32> QualityLevelName(InPlace, GetMaterialQualityLevelFName(QualityLevel));
		Context.Update(*QualityLevelName, QualityLevelName.Len() * sizeof((*QualityLevelName)[0]));
	}
	for (ERHIFeatureLevel::Type FeatureLevel = static_cast<ERHIFeatureLevel::Type>(0);
		FeatureLevel < ERHIFeatureLevel::Type::Num;
		FeatureLevel = static_cast<ERHIFeatureLevel::Type>(static_cast<uint32>(FeatureLevel) + 1))
	{
		FName FeatureLevelName;
		GetFeatureLevelName(FeatureLevel, FeatureLevelName);
		TStringBuilder<32> FeatureLevelNameStr(InPlace, FeatureLevelName);
		Context.Update(*FeatureLevelNameStr, FeatureLevelNameStr.Len() * sizeof((*FeatureLevelNameStr)[0]));
	}

	FStringView VersionString(MATERIAL_CLASS_INCREMENTALCOOK_VER);
	Context.Update(VersionString.GetData(), VersionString.Len() * sizeof(VersionString[0]));
	// Materials and material instances write their cached expression data through SerializeTaggedProperties rather than as a reflected member, so the struct's members are not part of the class schema and a field added to it would change every cooked material without recooking it.
	const FBlake3Hash& CachedExpressionDataSchemaHash = FMaterialCachedExpressionData::StaticStruct()->GetSchemaHash(true);
	Context.Update(&CachedExpressionDataSchemaHash, sizeof(CachedExpressionDataSchemaHash));
}

constexpr int32 HashMaterialDependenciesForCookArgsVersion = 1;
void HashMaterialDependenciesForCook(FCbFieldViewIterator Args, UE::Cook::FCookDependencyContext& Context)
{
	int32 ArgsVersion = -1;
	bool bValid = false;

	TArray<FRecordedMaterialResourceForCooking> CookResources;
	FCbFieldViewIterator ArgField(Args);
	ArgsVersion = (ArgField++).AsInt32();
	if (ArgsVersion == HashMaterialDependenciesForCookArgsVersion)
	{
		bValid = LoadFromCompactBinary(ArgField++, CookResources);
	}
	if (!bValid)
	{
		Context.LogError(FString::Printf(TEXT("Unsupported arguments version %d."), ArgsVersion));
		return;
	}

	// A cook with material shader compilation skipped (-NoMaterialShaderCompile) writes empty shader maps.
	// The cooked package differs from a normal cook and an incremental cook must not reuse one for the other.
	const uint8 bShaderCompilationSkipped = GShaderCompilingManager->IsShaderCompilationSkipped() ? 1 : 0;
	Context.Update(&bShaderCompilationSkipped, sizeof(bShaderCompilationSkipped));

	for (FRecordedMaterialResourceForCooking& Resource : CookResources)
	{
		FMaterialKeyGeneratorContext KeyGenContext([&Context](const void* Data, uint64 Size)
			{
				Context.Update(Data, Size);
			}, Resource.ShaderPlatform);
		KeyGenContext.RemoveFlags(EMaterialKeyInclude::Globals | EMaterialKeyInclude::UObjectData);
		RecordOrEmitMaterialShaderMapKey(KeyGenContext, Resource.ShaderMapId, Resource.ShaderParameters);
		for (const FString& FileName : Resource.ExpressionIncludes)
		{
			const FShaderHash* Hash = TryGetShaderFileHash(*FileName, Resource.ShaderPlatform);
			if (!Hash)
			{
				Context.LogError(FString::Printf(TEXT("Could not find file %s for hashing."), *FileName));
				continue;
			}
			Context.Update(&Hash->Hash, sizeof(Hash->Hash));
		}
		const FMaterialShaderMapLayout& Layout = AcquireMaterialShaderMapLayout(Resource.ShaderPlatform,
			GetShaderPermutationFlags(Resource.ShaderMapId.LayoutParams), Resource.ShaderParameters);
		Context.Update(&Layout.ShaderCompileHash.Hash, sizeof(Layout.ShaderCompileHash.Hash));

		FBlake3Hash ShaderMapPlatformHash = GetShaderPlatformIncrementalCookHash(Resource.ShaderPlatform);
		Context.Update(&ShaderMapPlatformHash.GetBytes(), sizeof(ShaderMapPlatformHash.GetBytes()));
	}
}

UE_COOK_DEPENDENCY_FUNCTION(HashMaterialDependenciesForCook, UE::MaterialInterface::Private::HashMaterialDependenciesForCook);

void RecordMaterialDependenciesForCook(UE::Cook::FCookEventContext CookContext,
	TConstArrayView<FMaterialResourceForCooking> Resources)
{
	const ITargetPlatform* TargetPlatform = CookContext.GetTargetPlatform();
	check(TargetPlatform); // Caller should call only when cooking

	TArray<FRecordedMaterialResourceForCooking> RecordedResources;
	RecordedResources.Reserve(Resources.Num());

	// Sort the array of resources for determinism
	TArray<FMaterialResourceForCooking> SortedResources(Resources);
	Algo::Sort(SortedResources, [](const FMaterialResourceForCooking& A, const FMaterialResourceForCooking& B)
		{
			return static_cast<uint32>(A.Platform) < static_cast<uint32>(B.Platform);
		});

	// Calculate the ShaderMapId for each resource and save it into an array of FRecordedMaterialResourceForCooking
	// that is suitable for persistent saving as parameters of HashMaterialDependenciesForCook.
	for (const FMaterialResourceForCooking& ResourceForCooking : SortedResources)
	{
		const FMaterialResource& Resource = *ResourceForCooking.Resource;

		FRecordedMaterialResourceForCooking& RecordedResource = RecordedResources.Emplace_GetRef();
		RecordedResource.ShaderPlatform = ResourceForCooking.Platform;
		RecordedResource.ShaderParameters = FConservativeShaderParameters(&Resource);

		EMaterialKeyInclude IncludeFlags = EMaterialKeyInclude::All & ~EMaterialKeyInclude::Globals;
		Resource.BuildShaderMapId(RecordedResource.ShaderMapId, TargetPlatform,
			IncludeFlags);

		TSet<FString>& ExpressionIncludes = Resource.GetCachedExpressionData().EditorOnlyData->ExpressionIncludeFilePaths;
		// ExpressionIncludeFilePaths is already deterministically sorted, so no need to sort it here.
		RecordedResource.ExpressionIncludes.Reserve(ExpressionIncludes.Num());
		for (const FString& FilePath : ExpressionIncludes)
		{
			RecordedResource.ExpressionIncludes.Add(FilePath);
		}
	}

	// Store the FRecordedMaterialResourceForCooking in compact binary and pass them to the cooker to save in 
	// CookContext's list of dependencies for our package.
	FCbWriter Writer;
	Writer << HashMaterialDependenciesForCookArgsVersion;
	Writer << RecordedResources;

	CookContext.AddLoadBuildDependency(
		UE::Cook::FCookDependency::Function(
			UE_COOK_DEPENDENCY_FUNCTION_CALL(HashMaterialDependenciesForCook), Writer.Save()));
}

} // namespace UE::MaterialInterface::Private


#endif // WITH_EDITOR

/** Called for every material shader to update the appropriate stats. */
void UpdateMaterialShaderCompilingStats(const FMaterial* Material)
{
	INC_DWORD_STAT_BY(STAT_ShaderCompiling_NumTotalMaterialShaders,1);

	switch(Material->GetBlendMode())
	{
		case BLEND_Opaque: INC_DWORD_STAT_BY(STAT_ShaderCompiling_NumOpaqueMaterialShaders,1); break;
		case BLEND_Masked: INC_DWORD_STAT_BY(STAT_ShaderCompiling_NumMaskedMaterialShaders,1); break;
		default: INC_DWORD_STAT_BY(STAT_ShaderCompiling_NumTransparentMaterialShaders,1); break;
	}

	FMaterialShadingModelField ShadingModels = Material->GetShadingModels();
	
	if (ShadingModels.HasOnlyShadingModel(MSM_Unlit))
	{
		INC_DWORD_STAT_BY(STAT_ShaderCompiling_NumUnlitMaterialShaders, 1);
	}
	else if (ShadingModels.HasAnyShadingModel({ MSM_DefaultLit, MSM_Subsurface, MSM_PreintegratedSkin, MSM_ClearCoat, MSM_Cloth, MSM_SubsurfaceProfile, MSM_TwoSidedFoliage, MSM_SingleLayerWater, MSM_ThinTranslucent }))
	{
		INC_DWORD_STAT_BY(STAT_ShaderCompiling_NumLitMaterialShaders, 1);
	}


	if (Material->IsSpecialEngineMaterial())
	{
		INC_DWORD_STAT_BY(STAT_ShaderCompiling_NumSpecialMaterialShaders,1);
	}
	if (Material->IsUsedWithParticleSystem())
	{
		INC_DWORD_STAT_BY(STAT_ShaderCompiling_NumParticleMaterialShaders,1);
	}
	if (Material->IsUsedWithSkeletalMesh())
	{
		INC_DWORD_STAT_BY(STAT_ShaderCompiling_NumSkinnedMaterialShaders,1);
	}
}

void FStaticParameterBase::AppendKeyString(FUtf8StringBuilderBase& KeyString) const
{
	FShaderKeyGenerator KeyGen(KeyString);
	Append(KeyGen);
}

void FStaticParameterBase::Append(FShaderKeyGenerator& KeyGen) const
{
	ParameterInfo.Append(KeyGen);
	KeyGen.AppendBoolInt(bOverride);
	KeyGen.Append(ExpressionGUID);
}

void FStaticSwitchParameter::AppendKeyString(FUtf8StringBuilderBase& KeyString) const
{
	FShaderKeyGenerator KeyGen(KeyString);
	Append(KeyGen);
}

void FStaticSwitchParameter::Append(FShaderKeyGenerator& KeyGen) const
{
	FStaticParameterBase::Append(KeyGen);
	KeyGen.Append(Value);
}

void FStaticComponentMaskParameter::AppendKeyString(FUtf8StringBuilderBase& KeyString) const
{
	FShaderKeyGenerator KeyGen(KeyString);
	Append(KeyGen);
}

void FStaticComponentMaskParameter::Append(FShaderKeyGenerator& KeyGen) const
{
	FStaticParameterBase::Append(KeyGen);
	KeyGen.AppendBoolInt(R);
	KeyGen.AppendBoolInt(G);
	KeyGen.AppendBoolInt(B);
	KeyGen.AppendBoolInt(A);
}

void FStaticTerrainLayerWeightParameter::AppendKeyString(FUtf8StringBuilderBase& KeyString) const
{
	FShaderKeyGenerator KeyGen(KeyString);
	Append(KeyGen);
}

void FStaticTerrainLayerWeightParameter::Append(FShaderKeyGenerator& KeyGen) const
{
	KeyGen.Append(LayerName);
	KeyGen.Append(WeightmapIndex);
}

#if WITH_EDITOR
FString FSubstrateCompilationConfig::GetShaderMapKeyString() const
{
	TUtf8StringBuilder<256> SubStrateCompBuilder;
	FShaderKeyGenerator KeyGen(SubStrateCompBuilder);
	Append(KeyGen);
	return FString(SubStrateCompBuilder);
}
void FSubstrateCompilationConfig::Append(FShaderKeyGenerator& KeyGen) const
{
	if (bFullSimplify)
	{
		KeyGen.AppendSeparator();
		KeyGen.Append(TEXT("SBSTRFS"));
	}
	if (BytesPerPixelOverride >= 0)
	{
		KeyGen.AppendSeparator();
		KeyGen.Append(TEXT("SBSTRBS"));
	}
	if (ClosuresPerPixelOverride >= 0)
	{
		KeyGen.AppendSeparator();
		KeyGen.Append(TEXT("SBSTRCS"));
	}
}

void FSubstrateCompilationConfig::UpdateHash(FXxHash64Builder& Hasher) const
{
	Hasher.Update((const uint8*)(&bFullSimplify), sizeof(bFullSimplify));
	Hasher.Update((const uint8*)(&BytesPerPixelOverride), sizeof(BytesPerPixelOverride));
	Hasher.Update((const uint8*)(&ClosuresPerPixelOverride), sizeof(ClosuresPerPixelOverride));
}

void FSubstrateCompilationConfig::Serialize(FArchive& Ar)
{
	Ar << bFullSimplify;
	Ar << BytesPerPixelOverride;
	Ar << ClosuresPerPixelOverride;
}
#endif

#if WITH_EDITOR
/** Hashes the material-specific part of this shader map Id. */
uint64 FMaterialShaderMapId::GetMaterialHash(bool bWithStaticParameters) const
{
	check(IsContentValid());
	FXxHash64Builder HashState;

	HashState.Update((const uint8*)&Usage, sizeof(Usage));
	if (Usage == EMaterialShaderMapUsage::MaterialExportCustomOutput)
	{
		HashState.Update(*UsageCustomOutput, UsageCustomOutput.NumBytesWithoutNull());
	}

	HashState.Update((const uint8*)&BaseMaterialId, sizeof(BaseMaterialId));

	FString QualityLevelString;
	GetMaterialQualityLevelName(QualityLevel, QualityLevelString);
	HashState.Update(*QualityLevelString, QualityLevelString.NumBytesWithoutNull());

	HashState.Update((const uint8*)&FeatureLevel, sizeof(FeatureLevel));


	//Hash the static parameters
	if (bWithStaticParameters)
	{
		for (const FStaticSwitchParameter& StaticSwitchParameter : StaticSwitchParameters)
		{
			StaticSwitchParameter.UpdateHash(HashState);
		}
	}
	for (const FStaticComponentMaskParameter& StaticComponentMaskParameter : StaticComponentMaskParameters)
	{
		StaticComponentMaskParameter.UpdateHash(HashState);
	}
	for (const FStaticTerrainLayerWeightParameter& StaticTerrainLayerWeightParameter : TerrainLayerWeightParameters)
	{
		StaticTerrainLayerWeightParameter.UpdateHash(HashState);
	}
	if (MaterialLayersId)
	{
		MaterialLayersId->UpdateHash(HashState);
	}

	for (int32 FunctionIndex = 0; FunctionIndex < ReferencedFunctions.Num(); FunctionIndex++)
	{
		HashState.Update((const uint8*)&ReferencedFunctions[FunctionIndex], sizeof(ReferencedFunctions[FunctionIndex]));
	}

	for (int32 CollectionIndex = 0; CollectionIndex < ReferencedParameterCollections.Num(); CollectionIndex++)
	{
		HashState.Update((const uint8*)&ReferencedParameterCollections[CollectionIndex], sizeof(ReferencedParameterCollections[CollectionIndex]));
	}

	for (int32 VertexFactoryIndex = 0; VertexFactoryIndex < VertexFactoryTypeDependencies.Num(); VertexFactoryIndex++)
	{
		HashState.Update((const uint8*)&VertexFactoryTypeDependencies[VertexFactoryIndex].VFSourceHash, sizeof(VertexFactoryTypeDependencies[VertexFactoryIndex].VFSourceHash));
	}

	HashState.Update((const uint8*)&TextureReferencesHash, sizeof(TextureReferencesHash));

	HashState.Update((const uint8*)&ExpressionIncludesHash, sizeof(ExpressionIncludesHash));

	HashState.Update((const uint8*)&BasePropertyOverridesHash, sizeof(BasePropertyOverridesHash));

	HashState.Update((const uint8*)&bUsingNewHLSLGenerator, sizeof(bUsingNewHLSLGenerator));

	HashState.Update((const uint8*)&bSimplifiedRayTracingMaterial, sizeof(bSimplifiedRayTracingMaterial));

	if (PreferredShaderCodeFormat != NAME_None)
	{
		const FString PreferredShaderCodeFormatString = PreferredShaderCodeFormat.ToString();
		HashState.Update((const uint8*)*PreferredShaderCodeFormatString, PreferredShaderCodeFormatString.NumBytesWithNull());
	}

	HashState.Update((const uint8*)&ExternalCodeReferencesHash, sizeof(ExternalCodeReferencesHash));

	SubstrateCompilationConfig.UpdateHash(HashState);

	return HashState.Finalize().Hash;
}
#endif // WITH_EDITOR

#if WITH_EDITOR
void FMaterialShaderMapId::UpdateFromParameterSet(const FStaticParameterSet& StaticParameters)
{
	struct FStaticParameterCompare
	{
		bool operator()(const FStaticParameterBase& Lhs, const FStaticParameterBase& Rhs) const
		{
			if (Lhs.ParameterInfo.Association != Rhs.ParameterInfo.Association) return Lhs.ParameterInfo.Association < Rhs.ParameterInfo.Association;
			else if (Lhs.ParameterInfo.Index != Rhs.ParameterInfo.Index) return Lhs.ParameterInfo.Index < Rhs.ParameterInfo.Index;
			else return Lhs.ParameterInfo.Name.LexicalLess(Rhs.ParameterInfo.Name);
		}
	};

	struct FStaticTerrainLayerWeightParameterCompare
	{
		bool operator()(const FStaticTerrainLayerWeightParameter& Lhs, const FStaticTerrainLayerWeightParameter& Rhs) const
		{
			return Lhs.LayerName.LexicalLess(Rhs.LayerName);
		}
	};

	StaticSwitchParameters = StaticParameters.StaticSwitchParameters;
	StaticComponentMaskParameters = StaticParameters.EditorOnly.StaticComponentMaskParameters;
	TerrainLayerWeightParameters = StaticParameters.EditorOnly.TerrainLayerWeightParameters;
	if (StaticParameters.bHasMaterialLayers)
	{
		MaterialLayersId = StaticParameters.MaterialLayers.GetID(StaticParameters.EditorOnly.MaterialLayers);
	}

	// Sort the arrays by parameter name, ensure the ID is not influenced by the order
	StaticSwitchParameters.Sort(FStaticParameterCompare());
	StaticComponentMaskParameters.Sort(FStaticParameterCompare());
	TerrainLayerWeightParameters.Sort(FStaticTerrainLayerWeightParameterCompare());

	//since bOverrides aren't used to check id matches, make sure they're consistently set to false in the static parameter set as part of the id.
	//this ensures deterministic cook results, rather than allowing bOverride to be set in the shader map's copy of the id based on the first id used.
	for (FStaticSwitchParameter& StaticSwitchParameter : StaticSwitchParameters)
	{
		StaticSwitchParameter.bOverride = false;
	}
	for (FStaticComponentMaskParameter& StaticComponentMaskParameter : StaticComponentMaskParameters)
	{
		StaticComponentMaskParameter.bOverride = false;
	}
}	

void FMaterialShaderMapId::AppendStaticParameters(FShaderKeyGenerator& KeyGen) const
{
	for (const FStaticSwitchParameter& StaticSwitchParameter : StaticSwitchParameters)
	{
		StaticSwitchParameter.Append(KeyGen);
	}
	for (const FStaticComponentMaskParameter& StaticComponentMaskParameter : StaticComponentMaskParameters)
	{
		StaticComponentMaskParameter.Append(KeyGen);
	}
	for (const FStaticTerrainLayerWeightParameter& StaticTerrainLayerWeightParameter : TerrainLayerWeightParameters)
	{
		StaticTerrainLayerWeightParameter.Append(KeyGen);
	}
}

void FMaterialShaderMapId::AppendKeyString(FUtf8StringBuilderBase& KeyString, bool bIncludeSourceAndMaterialState, bool bIncludeKeyStringShaderDependencies) const
{
	FMaterialKeyGeneratorContext Context(KeyString, EShaderPlatform::SP_NumPlatforms);
	Context.SetFlags(EMaterialKeyInclude::SourceAndMaterialState, bIncludeSourceAndMaterialState);
	Context.SetFlags(EMaterialKeyInclude::ShaderDependencies, bIncludeKeyStringShaderDependencies);
	const_cast<FMaterialShaderMapId&>(*this).RecordAndEmit(Context);
}

extern bool GAllowSkipAlphaComputationForMaterialBlend;

void FMaterialShaderMapId::RecordAndEmit(FMaterialKeyGeneratorContext& Context)
{
	check(Context.IsLoading() || IsContentValid());
	if (Context.HasAllFlags(EMaterialKeyInclude::SourceAndMaterialState | EMaterialKeyInclude::UObjectData))
	{
		Context.RecordAndEmit("BaseMaterialId", BaseMaterialId);
		Context.EmitSeparator();
	}

	if (Context.HasAllFlags(EMaterialKeyInclude::UObjectData))
	{
		Context.Record("QualityLevel", QualityLevel);
		Context.Emit(GetMaterialQualityLevelFName(QualityLevel));
		Context.EmitSeparator();

		Context.Record("FeatureLevel", FeatureLevel);
		FName FeatureLevelName;
		GetFeatureLevelName(FeatureLevel, FeatureLevelName);
		Context.Emit(FeatureLevelName);
		Context.EmitSeparator();
	}

	Context.RecordAndEmit("LayoutParams", LayoutParams);
	Context.RecordAndEmit("BaseMaterialPathHash", BaseMaterialPathHash);

	// Recording of some fields necessary for IncludeUObjectData is not yet implemented; we only support emitting them
	check(!Context.HasAllFlags(EMaterialKeyInclude::UObjectData) || !Context.IsRecording());
	if (Context.HasAllFlags(EMaterialKeyInclude::UObjectData) && Context.IsEmitting())
	{
		FShaderKeyGenerator& KeyGen = Context.GetKeyGenIfEmittingChecked();
		AppendStaticParameters(KeyGen);

		if (MaterialLayersId)
		{
			MaterialLayersId->Append(KeyGen);
		}

		KeyGen.AppendSeparator();
		KeyGen.Append(static_cast<int32>(Usage));
		KeyGen.AppendSeparator();

		if (Usage == EMaterialShaderMapUsage::MaterialExportCustomOutput)
		{
			KeyGen.Append(UsageCustomOutput);
			KeyGen.AppendSeparator();
		}

		if (Context.HasAllFlags(EMaterialKeyInclude::SourceAndMaterialState))
		{
			// Add any referenced functions to the key so that we will recompile when they are changed
			::Append(KeyGen, ReferencedFunctions);
		}
	}

	if (Context.HasAllFlags(EMaterialKeyInclude::Globals))
	{
		const FSHAHash LayoutHash = GetShaderTypeLayoutHash(StaticGetTypeLayoutDesc<FMaterialShaderMapContent>(), LayoutParams);
		Context.EmitSeparator();
		Context.Emit(LayoutHash);
		Context.EmitSeparator();
	}

	Context.EmitSeparator();

	if (Context.HasAllFlags(EMaterialKeyInclude::SourceAndMaterialState | EMaterialKeyInclude::UObjectData))
	{
		Context.RecordAndEmit("ReferencedParameterCollections", ReferencedParameterCollections);
	}

	// Add the inputs for any shaders that are stored inline in the shader map
	// Callers can use the Dependencies arrays, so record them all even if not HasAllFlags(ShaderDependencies)
	Context.Record("ShaderTypeDependencies", ShaderTypeDependencies);
	Context.Record("ShaderPipelineTypeDependencies", ShaderPipelineTypeDependencies);
	Context.Record("VertexFactoryTypeDependencies", VertexFactoryTypeDependencies);
	Context.PostLoad([this, ShaderPlatform=Context.GetShaderPlatform()]()
		{
			for (FShaderTypeDependency& Value : ShaderTypeDependencies)
			{
				Value.RefreshCachedSourceHash(ShaderPlatform);
			}
			for (FShaderPipelineTypeDependency& Value : ShaderPipelineTypeDependencies)
			{
				Value.RefreshCachedSourceHash(ShaderPlatform);
			}
			for (FVertexFactoryTypeDependency& Value : VertexFactoryTypeDependencies)
			{
				Value.RefreshCachedSourceHash(ShaderPlatform);
			}
		});
	if (Context.HasAllFlags(EMaterialKeyInclude::ShaderDependencies) && Context.IsEmitting())
	{
		FShaderKeyGenerator& KeyGen = Context.GetKeyGenIfEmittingChecked();
		AppendShaderDependencies(
			KeyGen,
			MakeArrayView(ShaderTypeDependencies),
			MakeArrayView(ShaderPipelineTypeDependencies),
			MakeArrayView(VertexFactoryTypeDependencies),
			LayoutParams,
			Context.GetShaderPlatform(),
			Context.HasAllFlags(EMaterialKeyInclude::SourceAndMaterialState));
	}

	// Recording of these hashes is not useful, because the hashes do not include the list of files that contributed
	// to the hash.
	check(!Context.HasAllFlags(EMaterialKeyInclude::UObjectData) || !Context.IsRecording());
	if (Context.HasAllFlags(EMaterialKeyInclude::UObjectData))
	{
		Context.RecordAndEmit("TextureReferencesHash", TextureReferencesHash);
		Context.RecordAndEmit("ExpressionIncludesHash", ExpressionIncludesHash);
		Context.RecordAndEmit("BasePropertyOverridesHash", BasePropertyOverridesHash);
		Context.RecordAndEmit("ExternalCodeReferencesHash", ExternalCodeReferencesHash);
	}

	Context.RecordAndEmit("bUsingNewHLSLGenerator", bUsingNewHLSLGenerator);
	Context.RecordAndEmit("bSimplifiedRayTracingMaterial", bSimplifiedRayTracingMaterial);

	if (PreferredShaderCodeFormat != NAME_None)
	{
		Context.RecordAndEmit("PreferredShaderCodeFormat", PreferredShaderCodeFormat);
	}

	// Recording of some fields necessary for IncludeUObjectData is not yet implemented; we only support emitting them
	check(!Context.HasAllFlags(EMaterialKeyInclude::UObjectData) || !Context.IsRecording());
	if (Context.HasAllFlags(EMaterialKeyInclude::UObjectData) && Context.IsEmitting())
	{
		FShaderKeyGenerator& KeyGen = Context.GetKeyGenIfEmittingChecked();
		SubstrateCompilationConfig.Append(KeyGen);
	}

	// Changing these CVar should trigger a re-translate operation
	{
		uint32 MiscFlags = 0;
		if (UseMaterialVSUniformBuffer())
		{
			MiscFlags |= 1 << 0;
		}

		if (GAllowSkipAlphaComputationForMaterialBlend)
		{
			MiscFlags |= 1 << 1;
		}

		Context.Emit(MiscFlags);
	}
}

void FMaterialShaderMapId::SetShaderDependencies(const TArray<FShaderType*>& ShaderTypes, const TArray<const FShaderPipelineType*>& ShaderPipelineTypes, const TArray<FVertexFactoryType*>& VFTypes, EShaderPlatform ShaderPlatform)
{
	if (!FPlatformProperties::RequiresCookedData() && AllowShaderCompiling())
	{
		for (const FShaderType* ShaderType : ShaderTypes)
		{
			FShaderTypeDependency Dependency;
			Dependency.ShaderTypeName = ShaderType->GetHashedName();
			Dependency.SourceHash = ShaderType->GetSourceHash(ShaderPlatform);
			for (int32 Id = 0; Id < ShaderType->GetPermutationCount(); ++Id)
			{
				Dependency.PermutationId = Id;
				ShaderTypeDependencies.Add(Dependency);
			}
		}

		for (const FVertexFactoryType* VFType : VFTypes)
		{
			FVertexFactoryTypeDependency Dependency;
			Dependency.VertexFactoryTypeName = VFType->GetHashedName();
			Dependency.VFSourceHash = VFType->GetSourceHash(ShaderPlatform);
			VertexFactoryTypeDependencies.Add(Dependency);
		}

		for (const FShaderPipelineType* Pipeline : ShaderPipelineTypes)
		{
			FShaderPipelineTypeDependency Dependency;
			Dependency.ShaderPipelineTypeName = Pipeline->GetHashedName();
			Dependency.StagesSourceHash = Pipeline->GetSourceHash(ShaderPlatform);
			ShaderPipelineTypeDependencies.Add(Dependency);
		}
	}
}

static void PrepareMaterialShaderCompileJob(EShaderPlatform Platform,
	EShaderPermutationFlags PermutationFlags,
	const FMaterial* Material,
	const FMaterialCompilationOutput& CompilationOutput,
	FSharedShaderCompilerEnvironment* MaterialEnvironment,
	const FShaderPipelineType* ShaderPipeline,
	const FString& DebugGroupName,
	const FString& DebugDescription,
	const FString& DebugExtension,
	FShaderCompileJob* NewJob)
{
	const FShaderCompileJobKey& Key = NewJob->Key;
	const FMaterialShaderType* ShaderType = Key.ShaderType->AsMaterialShaderType();

	NewJob->bBypassCache = Material->IsPreview() || !Material->IsPersistent();
	NewJob->Input.SharedEnvironment = MaterialEnvironment;
	FShaderCompilerEnvironment& ShaderEnvironment = NewJob->Input.Environment;

	UE_LOGF(LogShaders, Verbose, "			%ls", ShaderType->GetName());

	//update material shader stats
	UpdateMaterialShaderCompilingStats(Material);

	Material->SetupExtraCompilationSettings(NewJob->Input.ExtraSettings);

	// Allow the shader type to modify the compile environment.
	ShaderType->SetupCompileEnvironment(Platform, FCompilationShaderParameters(Material, CompilationOutput), Key.PermutationId, PermutationFlags, ShaderEnvironment);

	// Compile the shader environment passed in with the shader type's source code.
	::GlobalBeginCompileShader(
		DebugGroupName,
		nullptr,
		ShaderType,
		ShaderPipeline,
		Key.PermutationId,
		ShaderType->GetShaderFilename(),
		ShaderType->GetFunctionName(),
		FShaderTarget(ShaderType->GetFrequency(), Platform),
		NewJob->Input,
		true,
		DebugDescription,
		DebugExtension
	);
}

/**
 * Enqueues a compilation for a new shader of this type.
 * @param Material - The material to link the shader with.
 */
void FMaterialShaderType::BeginCompileShader(
	EShaderCompileJobPriority Priority,
	uint32 ShaderMapJobId,
	int32 PermutationId,
	const FMaterial* Material,
	const FMaterialCompilationOutput& CompilationOutput,
	FSharedShaderCompilerEnvironment* MaterialEnvironment,
	EShaderPlatform Platform,
	EShaderPermutationFlags PermutationFlags,
	TArray<FShaderCommonCompileJobPtr>& NewJobs,
	const FString& DebugGroupName,
	const TCHAR* DebugDescription,
	const TCHAR* DebugExtension
	) const
{
	FShaderCompileJob* NewJob = GShaderCompilingManager->PrepareShaderCompileJob(ShaderMapJobId, FShaderCompileJobKey(this, Platform, nullptr, PermutationId), Priority);
	if (NewJob)
	{
		PrepareMaterialShaderCompileJob(Platform, PermutationFlags, Material, CompilationOutput, MaterialEnvironment, nullptr, DebugGroupName, DebugDescription, DebugExtension, NewJob);
		NewJobs.Add(FShaderCommonCompileJobPtr(NewJob));
	}
}

void FMaterialShaderType::BeginCompileShaderPipeline(
	EShaderCompileJobPriority Priority,
	uint32 ShaderMapJobId,
	EShaderPlatform Platform,
	EShaderPermutationFlags PermutationFlags,
	const FMaterial* Material,
	const FMaterialCompilationOutput& CompilationOutput,
	FSharedShaderCompilerEnvironment* MaterialEnvironment,
	const FShaderPipelineType* ShaderPipeline,
	TArray<FShaderCommonCompileJobPtr>& NewJobs,
	const FString& DebugGroupName,
	const TCHAR* DebugDescription,
	const TCHAR* DebugExtension)
{
	check(ShaderPipeline);
	UE_LOGF(LogShaders, Verbose, "	Pipeline: %ls", ShaderPipeline->GetName());

	// Add all the jobs as individual first, then add the dependencies into a pipeline job
	auto* NewPipelineJob = GShaderCompilingManager->PreparePipelineCompileJob(ShaderMapJobId, FShaderPipelineCompileJobKey(ShaderPipeline, Platform, nullptr, kUniqueShaderPermutationId), Priority);
	if (NewPipelineJob)
	{
		for (FShaderCompileJob* StageJob : NewPipelineJob->StageJobs)
		{
			PrepareMaterialShaderCompileJob(Platform, PermutationFlags, Material, CompilationOutput, MaterialEnvironment, ShaderPipeline, DebugGroupName, DebugDescription, DebugExtension, StageJob);
		}
		NewJobs.Add(FShaderCommonCompileJobPtr(NewPipelineJob));
	}
}

/**
 * Either creates a new instance of this type or returns an equivalent existing shader.
 * @param Material - The material to link the shader with.
 * @param CurrentJob - Compile job that was enqueued by BeginCompileShader.
 */
FShader* FMaterialShaderType::FinishCompileShader(
	const FMaterialUniformView& Uniforms,
	uint64 MaterialShaderMapHash,
	const FShaderCompileJob& CurrentJob,
	const FShaderPipelineType* ShaderPipelineType,
	const FString& InDebugDescription
	) const
{
	check(CurrentJob.bSucceeded);

	if (ShaderPipelineType && !ShaderPipelineType->ShouldOptimizeUnusedOutputs(CurrentJob.Input.Target.GetPlatform()))
	{
		// If sharing shaders in this pipeline, remove it from the type/id so it uses the one in the shared shadermap list
		ShaderPipelineType = nullptr;
	}

	FShader* Shader = ConstructCompiled(CompiledShaderInitializerType(this, CurrentJob.Key.PermutationId, CurrentJob.Output, Uniforms, MaterialShaderMapHash, ShaderPipelineType, nullptr, InDebugDescription));
	CurrentJob.Output.ParameterMap.VerifyBindingsAreComplete(GetName(), CurrentJob.Output.Target, CurrentJob.Key.VFType);

	return Shader;
}
#endif // WITH_EDITOR

#if WITH_EDITOR
void FMaterialShaderType::SetupCompileEnvironment(EShaderPlatform Platform, const FMaterialShaderParameters& MaterialParameters, int32 PermutationId, EShaderPermutationFlags PermutationFlags, FShaderCompilerEnvironment& Environment) const
{
	// Set precision environment first, so shader type has a chance to override it
	MaterialParameters.SetupPrecisionCompileEnvironment(Platform, Environment);

	// Allow the shader type to modify its compile environment.
	ModifyCompilationEnvironment(FMaterialShaderPermutationParameters(Platform, MaterialParameters, PermutationId, PermutationFlags), Environment);
}
#endif // WITH_EDITOR

#if WITH_EDITOR
/** Set while FMaterialShaderMapAsyncLoadContext deserializes a shader map on the thread completing its DDC request. */
static thread_local bool GIsDeserializingMaterialShaderMapOnCompletion = false;

/** Shader maps being deserialized on the threads completing their DDC request, notified when it drops to zero. */
static std::atomic<int32> GNumMaterialShaderMapsDeserializingOnCompletion{0};
static UE::FEventCount GMaterialShaderMapsDeserializedOnCompletionEvent;
/** Cleared while the shader compilers shut down the symbol exporters, during which Get deserializes. */
static std::atomic<bool> GDeserializeMaterialShaderMapsOnCompletion{true};

void StopDeserializingMaterialShaderMapsOnCompletion()
{
	// Sequentially consistent with the counting in DeserializeLoadedData: either it sees the flag cleared, or it is counted
	// here and this waits for it.
	GDeserializeMaterialShaderMapsOnCompletion.store(false);
	for (;;)
	{
		const UE::FEventCountToken Token = GMaterialShaderMapsDeserializedOnCompletionEvent.PrepareWait();
		if (GNumMaterialShaderMapsDeserializingOnCompletion.load() == 0)
		{
			break;
		}
		GMaterialShaderMapsDeserializedOnCompletionEvent.Wait(Token);
	}
}

void ResumeDeserializingMaterialShaderMapsOnCompletion()
{
	GDeserializeMaterialShaderMapsOnCompletion.store(true);
}

#if ALLOW_SHADERMAP_DEBUG_DATA
/**
 * Held shared by the threads completing DDC requests while they construct and deserialize a shader map, which is in
 * AllMaterialShaderMaps from its constructor on. Held exclusive by the code that reads the maps of that list, so it does
 * not read one being deserialized.
 */
static FRWLock GDeserializingMaterialShaderMapsLock;
#endif


bool IsDeserializingMaterialShaderMapOnCompletion()
{
	return GIsDeserializingMaterialShaderMapOnCompletion;
}

#if ALLOW_SHADERMAP_DEBUG_DATA
FRWLock& GetDeserializingMaterialShaderMapsLock()
{
	return GDeserializingMaterialShaderMapsLock;
}
#endif

void FMaterialShaderMap::GetAllOutdatedTypes(TArray<const FShaderType*>& OutdatedShaderTypes, TArray<const FShaderPipelineType*>& OutdatedShaderPipelineTypes, TArray<const FVertexFactoryType*>& OutdatedFactoryTypes)
{
#if ALLOW_SHADERMAP_DEBUG_DATA
	FWriteScopeLock DeserializingLock(GDeserializingMaterialShaderMapsLock);
	FScopeLock AllMatSMAccess(&AllMaterialShaderMapsGuard);
	for (const FMaterialShaderMap* ShaderMap : AllMaterialShaderMaps)
	{
		ShaderMap->GetOutdatedTypes(OutdatedShaderTypes, OutdatedShaderPipelineTypes, OutdatedFactoryTypes);
	}
#endif
}

TRACE_DECLARE_INT_COUNTER(Shaders_FMaterialShaderMapDDCRequests, TEXT("Shaders/FMaterialShaderMap/DDCRequests"));
TRACE_DECLARE_INT_COUNTER(Shaders_FMaterialShaderMapDDCHits, TEXT("Shaders/FMaterialShaderMap/DDCHits"));
TRACE_DECLARE_MEMORY_COUNTER(Shaders_FMaterialShaderMapDDCBytesReceived, TEXT("Shaders/FMaterialShaderMap/DDCBytesReceived"));
TRACE_DECLARE_MEMORY_COUNTER(Shaders_FMaterialShaderMapDDCBytesSent, TEXT("Shaders/FMaterialShaderMap/DDCBytesSent"));

void FMaterialShaderMap::LoadFromDerivedDataCache(const FMaterial* Material, const FMaterialShaderMapId& ShaderMapId, EShaderPlatform InPlatform, const ITargetPlatform* TargetPlatform, TRefCountPtr<FMaterialShaderMap>& InOutShaderMap, FString& OutDDCKeyDesc)
{
	InOutShaderMap = BeginLoadFromDerivedDataCache(Material, ShaderMapId, InPlatform, TargetPlatform, InOutShaderMap, OutDDCKeyDesc)->Get();
}

struct FMaterialShaderMapAsyncLoadContext : public FMaterialShaderMap::FAsyncLoadContext
{
	explicit FMaterialShaderMapAsyncLoadContext(EShaderPlatform InPlatform)
		: LoadContext(LegacyShaderPlatformToShaderFormat(InPlatform))
		, Platform(InPlatform)
	{}

	FUtf8String							DataKey;
	FShaderCacheLoadContext				LoadContext;
	EShaderPlatform						Platform;
	const FMaterial*					Material = nullptr;
	UE::DerivedData::FRequestOwner		RequestOwner{ UE::DerivedData::EPriority::Normal };
	TRefCountPtr<FMaterialShaderMap>	ShaderMap;
	/** Shader map deserialized from LoadContext by the thread completing the request, consumed by Get. */
	TRefCountPtr<FMaterialShaderMap>	LoadedShaderMap;

	/** Deserializes the received data, called when the request completes so the thread waiting in Get does not. */
	void DeserializeLoadedData()
	{
		// Shader map serialization uses no UObjects; inline shader maps are deserialized on the loading thread as well.
		// It resolves shader and vertex factory types by name, and late shader registration adds types on the game thread
		// without waiting for DDC requests, so with late registration Get deserializes on the waiting thread as before.
		if (LoadContext.HasData() && !GAllowLateShaderRegistration)
		{
			// Counted before testing the flag, see StopDeserializingMaterialShaderMapsOnCompletion.
			GNumMaterialShaderMapsDeserializingOnCompletion.fetch_add(1);
			ON_SCOPE_EXIT
			{
				if (GNumMaterialShaderMapsDeserializingOnCompletion.fetch_sub(1) == 1)
				{
					GMaterialShaderMapsDeserializedOnCompletionEvent.Notify();
				}
			};
			if (!GDeserializeMaterialShaderMapsOnCompletion.load())
			{
				return;
			}
			TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialShaderMap::DeserializeOnCompletion);
			TGuardValue<bool> DeserializingOnCompletion(GIsDeserializingMaterialShaderMapOnCompletion, true);
#if ALLOW_SHADERMAP_DEBUG_DATA
			FReadScopeLock DeserializingLock(GDeserializingMaterialShaderMapsLock);
#endif
			LoadedShaderMap = new FMaterialShaderMap();
			LoadedShaderMap->Serialize(LoadContext);
		}
	}

	bool IsReady() const override
	{
		return RequestOwner.Poll();
	}

	TRefCountPtr<FMaterialShaderMap> Get() override
	{
		// Wait for the async RequestOwner to complete; this covers both the main shadermap request
		// and any potential additional symbols requests that are submitted.
		if (!RequestOwner.Poll())
		{
			COOK_STAT(auto Timer = MaterialShaderCookStats::UsageStats.TimeAsyncWait());
			COOK_STAT(Timer.TrackCyclesOnly());
			RequestOwner.Wait();
		}

		TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialShaderMap::FinishLoadFromDerivedDataCache);
		COOK_STAT(auto Timer = MaterialShaderCookStats::UsageStats.TimeSyncWork());

		// LoadContext.HasData returns false on a DDC miss of any needed records
		if (LoadContext.HasData())
		{
			TRACE_COUNTER_INCREMENT(Shaders_FMaterialShaderMapDDCHits);

			int64 BytesReceived = LoadContext.GetSerializedSize();
			TRACE_COUNTER_ADD(Shaders_FMaterialShaderMapDDCBytesReceived, BytesReceived);
			COOK_STAT(Timer.AddHit(BytesReceived));

			if (LoadedShaderMap)
			{
				ShaderMap = MoveTemp(LoadedShaderMap);
			}
			else
			{
				ShaderMap = new FMaterialShaderMap();
				// Deserialize from the cached data
				ShaderMap->Serialize(LoadContext);
			}

			check(Material != nullptr);

			if (CVarValidateMaterialShaderMapDDCKeys.GetValueOnAnyThread())
			{
				// Recompute the key from the deserialized data and compare it to the request key, to catch cache
				// corruption. The rebuild (RecordOrEmit / AppendShaderDependencies) is expensive, so snapshot the
				// inputs by value and run it on a worker task; the result is joined in FinishAllCompilation. All
				// captures are self-contained values (FConservativeShaderParameters snapshots the material), so the
				// task touches no live UObject.

				FMaterialShaderMapId ShaderMapIdSnapshot = ShaderMap->GetShaderMapId();
				FConservativeShaderParameters ParametersSnapshot(Material);
				const EShaderPlatform PlatformSnapshot = Platform;
				FUtf8String ExpectedKey = DataKey;
				FString AssetName = Material->GetAssetName();

				// Launched task tracked only via the atomic PendingCount, joined in FinishAllCompilation.

				MaterialShaderMapKeyValidation::PendingCount.fetch_add(1, std::memory_order_relaxed);
			
				UE::Tasks::Launch(UE_SOURCE_LOCATION,
					[ShaderMapIdSnapshot = MoveTemp(ShaderMapIdSnapshot), ParametersSnapshot = MoveTemp(ParametersSnapshot),
					 PlatformSnapshot, ExpectedKey = MoveTemp(ExpectedKey), AssetName = MoveTemp(AssetName)]() mutable
					{
						const FUtf8String RecomputedKey = GetMaterialShaderMapKeyString(ShaderMapIdSnapshot, ParametersSnapshot, PlatformSnapshot, true);
						if (RecomputedKey != ExpectedKey)
						{
							UE_LOGF(LogMaterial, Error, "DDC key recomputed from deserialized shadermap does not match request key for %ls.\n  Recomputed: %s\n  Request:    %s", *AssetName, *RecomputedKey, *ExpectedKey);
							MaterialShaderMapKeyValidation::bMismatchDetected.store(true, std::memory_order_relaxed);
						}
						MaterialShaderMapKeyValidation::PendingCount.fetch_sub(1, std::memory_order_release);
					});
			}

			// Register in the global map
			ShaderMap->Register(Platform);

			GShaderCompilerStats->AddDDCHit(1);

			UE::DerivedData::FCacheKey DdcKey = GetMaterialShaderMapKey(DataKey);
			UE_LOGF(LogMaterial, Verbose, "Loaded shaders for %ls from DDC (key hash: %ls)", *Material->GetAssetName(), *LexToString(DdcKey.Hash));
		}
		else
		{
			TRACE_COUNTER_INCREMENT(Shaders_FMaterialShaderMapDDCRequests);
			// We should be build the data later, and we can track that the resource was built there when we push it to the DDC.
			COOK_STAT(Timer.TrackCyclesOnly());

			GShaderCompilerStats->AddDDCMiss(1);
		}

		return ShaderMap;
	}
};

void WaitForPendingMaterialShaderMapDDCKeyValidations()
{
	// Spin until every launched validation task has decremented the count, sleeping briefly so the game
	// thread yields rather than busy-waits. The acquire load pairs with each task's release decrement, so
	// on observing zero this thread sees every task's mismatch store.
	while (MaterialShaderMapKeyValidation::PendingCount.load(std::memory_order_acquire) > 0)
	{
		FPlatformProcess::Sleep(0.001f);
	}
	checkf(!MaterialShaderMapKeyValidation::bMismatchDetected.load(std::memory_order_relaxed), TEXT("A material shader map DDC key recomputed from deserialized data did not match its request key; see the log for the mismatching asset(s)."));
}

TSharedRef<FMaterialShaderMap::FAsyncLoadContext> FMaterialShaderMap::BeginLoadFromDerivedDataCache(const FMaterial* Material, const FMaterialShaderMapId& ShaderMapId, EShaderPlatform InPlatform, const ITargetPlatform* TargetPlatform, TRefCountPtr<FMaterialShaderMap>& InShaderMap, FString& OutDDCKeyDesc)
{
	using namespace UE::DerivedData;

	TSharedRef<FMaterialShaderMapAsyncLoadContext> Result = MakeShared<FMaterialShaderMapAsyncLoadContext>(InPlatform);

	if (InShaderMap != nullptr)
	{
		check(InShaderMap->GetShaderPlatform() == InPlatform);
		Result->ShaderMap = InShaderMap;
	}
	else
	{
		// Shader map was not found in memory, try to load it from the DDC
		STAT(double MaterialDDCTime = 0);
		{
			SCOPE_SECONDS_COUNTER(MaterialDDCTime);
			COOK_STAT(auto Timer = MaterialShaderCookStats::UsageStats.TimeSyncWork());
			COOK_STAT(Timer.TrackCyclesOnly());
			Result->DataKey = GetMaterialShaderMapKeyString(ShaderMapId, FConservativeShaderParameters(Material), InPlatform);
			FCacheKey CacheKey = GetMaterialShaderMapKey(Result->DataKey);
			OutDDCKeyDesc = LexToString(CacheKey.Hash);

			FString DebugDDCKeyAsset = CVarShaderCompilerDebugDDCKeyAsset.GetValueOnAnyThread();
			if (UNLIKELY(ShouldDumpShaderDDCKeys()) ||
				(Material->IsDefaultMaterial() && Material->GetMaterialDomain() == EMaterialDomain::MD_Surface) ||
				UNLIKELY(!DebugDDCKeyAsset.IsEmpty() && Material->GetAssetName().Contains(DebugDDCKeyAsset)))
			{	
				DumpShaderDDCKeyToFile(InPlatform, ShaderMapId.LayoutParams.WithEditorOnly(), *Material->GetDebugGroupName(), FString(Result->DataKey));
			}

			bool bCheckCache = true;

			// If NoShaderDDC then don't check for a material the first time we encounter it to simulate
			// a cold DDC
			static bool bNoShaderDDC =
				FParse::Param(FCommandLine::Get(), TEXT("noshaderddc")) || 
				FParse::Param(FCommandLine::Get(), TEXT("nomaterialshaderddc"));

			if (bNoShaderDDC)
			{
				static TSet<uint32> SeenKeys;

				const uint32 KeyHash = GetTypeHash(Result->DataKey);

				if (!SeenKeys.Contains(KeyHash))
				{
					bCheckCache = false;
					SeenKeys.Add(KeyHash);
				}
			}

			// Do not check the DDC if the material isn't persistent, because
			//   - this results in a lot of DDC requests when editing materials which are almost always going to return nothing.
			//   - since the get call is synchronous, this can cause a hitch if there's network latency
			if (Material->IsPersistent())
			{
				FCacheGetRequest Request;
				Request.Name = GetMaterialShaderMapName(Material->GetFullPath(), ShaderMapId, InPlatform);
				Request.Key = CacheKey;
				Request.Policy = UE::Shaders::Internal::ApplyCachePolicy(ECachePolicy::Default);
				Result->Material = Material;
				Result->Platform = InPlatform;

				GetCache().Get({ Request }, Result->RequestOwner, [Result, bCheckCache](FCacheGetResponse&& Response)
					{
						if (bCheckCache)
						{
							if (Response.Status == EStatus::Ok)
							{
								Result->LoadContext.ReadFromRecord(Response.Record, Result->RequestOwner.GetPriority());

								// On symbol fetch miss skip the move-back; LoadContext stays moved-from
								// (HasData() == false) so Get() below treats this as a cache miss and the
								// shaders recompile and re-upload the missing symbol payload.
								FShaderCacheLoadContext::OnSymbolFetchesComplete(MoveTemp(Result->LoadContext),
									Result->RequestOwner,
									[Result](bool bValid, FShaderCacheLoadContext& LoadCtx)
									{
										if (bValid)
										{
											Result->LoadContext = MoveTemp(LoadCtx);
											Result->DeserializeLoadedData();
										}
									});
							}

							// This callback might hold the last reference to Result, which owns RequestOwner, so
							// we must not cancel in the Owner's destructor; Canceling in a callback will deadlock.
							Result->RequestOwner.KeepAlive();
						}
					});
			}
		}
		INC_FLOAT_STAT_BY(STAT_ShaderCompiling_DDCLoading,(float)MaterialDDCTime);
	}

	return Result;
}

void FMaterialShaderMap::SaveToDerivedDataCache(const FConservativeShaderParameters& ShaderParameters)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialShaderMap::SaveToDerivedDataCache);
	COOK_STAT(auto Timer = MaterialShaderCookStats::UsageStats.TimeSyncWork());

#if WITH_EDITOR
	// A map with shaders imported from a cooked one doesn't hold their code, so it can't be saved.
	if (!GetResourceCode()->ImportedShaders.IsEmpty())
	{
		return;
	}
#endif

	FShaderCacheSaveContext Ctx(LegacyShaderPlatformToShaderFormat(GetShaderPlatform()));
	Serialize(Ctx);

	const FUtf8String DataKey = GetMaterialShaderMapKeyString(ShaderMapId, ShaderParameters, GetShaderPlatform());

	using namespace UE::DerivedData;
	FCacheKey Key = GetMaterialShaderMapKey(DataKey);

	UE::FSharedString RequestName = GetMaterialShaderMapName(GetFriendlyName(), ShaderMapId, GetShaderPlatform());
	UE_LOGF(LogMaterial, Verbose, "Saved shaders for %ls to DDC (key hash: %ls)", *RequestName, *LexToString(Key.Hash));
	UE_LOGF(LogMaterial, VeryVerbose, "Full DDC data key for %ls: %s", *RequestName, *DataKey);

	if (!CVarMaterialShaderMapDump->GetString().IsEmpty() && CVarMaterialShaderMapDump->GetString() == GetFriendlyName())
	{
		TStringBuilder<256> Path;
		FPathViews::Append(Path, FPaths::ProjectSavedDir(), TEXT("MaterialShaderMaps"), TEXT(""));
		Path << Key.Hash << ".txt";
		FArchive* DumpAr = IFileManager::Get().CreateFileWriter(*Path, FILEWRITE_Silent);
		if (DumpAr)
		{
			FTCHARToUTF8 Converter(*ToString());
			DumpAr->Serialize(const_cast<UTF8CHAR*>(reinterpret_cast<const UTF8CHAR*>(Converter.Get())), Converter.Length());
		}
	}

	FRequestOwner AsyncOwner(EPriority::Normal);
	FRequestBarrier AsyncBarrier(AsyncOwner);
	GetCache().Put({ { RequestName, Ctx.BuildCacheRecord(Key), UE::Shaders::Internal::ApplyCachePolicy(ECachePolicy::Default | ECachePolicy::SkipData) } }, AsyncOwner);

	uint64 SerializedSize = Ctx.GetSerializedSize();
	TRACE_COUNTER_ADD(Shaders_FMaterialShaderMapDDCBytesSent, SerializedSize);
	COOK_STAT(Timer.AddMiss(SerializedSize));

	AsyncOwner.KeepAlive();
}
#endif // WITH_EDITOR

#if WITH_EDITOR

static TMap<uint32, TRefCountPtr<FMaterialShaderMap>>& GetCompilingShaderMapLookup()
{
	static TMap<uint32, TRefCountPtr<FMaterialShaderMap>> Map;
	return Map;
}

static FRWLock GCompilingShaderMapLock;

FMaterialShaderMap* FMaterialShaderMap::FindCompilingShaderMap(uint32 CompilingId)
{
	FReadScopeLock Locker(GCompilingShaderMapLock);
	return GetCompilingShaderMapLookup().FindRef(CompilingId);
}

uint32 FMaterialShaderMap::AcquireCompilingId(const TRefCountPtr<FSharedShaderCompilerEnvironment>& InMaterialEnvironment)
{
	check(IsInGameThread());
	if (CompilingId == 0u)
	{
		PendingCompilerEnvironment = InMaterialEnvironment;
		FWriteScopeLock Locker(GCompilingShaderMapLock);
		CompilingId = FShaderCommonCompileJob::GetNextJobId();
		GetCompilingShaderMapLookup().Add(CompilingId, this);
	}

	check(PendingCompilerEnvironment == InMaterialEnvironment);

	return CompilingId;
}

void FMaterialShaderMap::ReleaseCompilingId()
{
	check(IsInGameThread());
	if (CompilingId != 0u)
	{
		FWriteScopeLock Locker(GCompilingShaderMapLock);
		check(CompilingMaterialDependencies.Num() == 0);
		check(CompilingMaterialNumExternalDependencies == 0);
#if ALLOW_SHADERMAP_DEBUG_DATA
		if (IsRunningCookCommandlet())
		{
			InFlightJobs.Empty();
		}
#endif
		verify(GetCompilingShaderMapLookup().Remove(CompilingId) == 1);
		CompilingId = 0;
	}

	PendingCompilerEnvironment.SafeRelease();
}

void FMaterialShaderMap::AddCompilingDependency(FMaterial* Material)
{
	CompilingMaterialDependencies.AddUnique(Material);
	// if any of our dependencies is persistent, we're persistent
	bIsPersistent |= Material->IsPersistent();
}

void FMaterialShaderMap::RemoveCompilingDependency(FMaterial* Material)
{
	check(CompilingId != 0u);
	const int32 NumRemoved = CompilingMaterialDependencies.RemoveSingle(Material);
	check(NumRemoved == 1);
	checkSlow(!CompilingMaterialDependencies.Contains(Material));
	CheckReleaseCompilingId();
}

void FMaterialShaderMap::CheckReleaseCompilingId()
{
	if (CompilingMaterialDependencies.Num() == 0 && CompilingMaterialNumExternalDependencies==0)
	{
		const TArray<int32> CompilingIdsToCancel = { (int32)CompilingId };
		GShaderCompilingManager->CancelCompilation(GetFriendlyName(), CompilingIdsToCancel);

		ReleaseCompilingId();
	}
}

int32 FMaterialShaderMap::SubmitCompileJobs(uint32 CompilingShaderMapId,
	const FMaterial* Material,
	const TRefCountPtr<FSharedShaderCompilerEnvironment>& MaterialEnvironment,
	EShaderCompileJobPriority InPriority) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialShaderMap::SubmitCompileJobs);

	check(CompilingShaderMapId != 0u);
	check(MaterialEnvironment);

	TArray<FShaderCommonCompileJobPtr> CompileJobs;

	uint32 NumShaders = 0;
	uint32 NumVertexFactories = 0;

	const EShaderPlatform ShaderPlatform = GetShaderPlatform();
	const EShaderPermutationFlags LocalPermutationFlags = ShaderMapId.GetPermutationFlags();

	const FMaterialCompilationOutput& CompilationOutput = GetCompilationOutput();
	const FCompilationShaderParameters MaterialParameters(Material, CompilationOutput);

	const FMaterialShaderMapLayout& Layout = AcquireMaterialShaderMapLayout(ShaderPlatform, LocalPermutationFlags, MaterialParameters);

#if ALLOW_SHADERMAP_DEBUG_DATA
	FString DebugExtensionStr;
	FString DebugDescriptionStr;

	DebugExtensionStr = FString::Printf(TEXT("_%08x%08x"), ShaderMapId.BaseMaterialId.A, ShaderMapId.BaseMaterialId.B);
	DebugDescriptionStr = GetDebugDescription();

	const TCHAR* DebugExtension = *DebugExtensionStr;
	const TCHAR* DebugDescription = *DebugDescriptionStr;
#else
	const TCHAR* DebugExtension = nullptr;
	const TCHAR* DebugDescription = nullptr;
#endif // ALLOW_SHADERMAP_DEBUG_DATA

	UE::MaterialDebug::ReportShaderDebugInfoPath(*Material, ShaderPlatform);

	// Dump translated Material.ush and Material IR (if it exists) to the shader debug directory for this material.
	if (GShaderCompilingManager->GetDumpShaderDebugInfo() == FShaderCompilingManager::EDumpShaderDebugInfo::Always)
	{
		const FString MaterialDebugDir = GShaderCompilingManager->GetAbsoluteShaderDebugInfoDirectory() / FDataDrivenShaderPlatformInfo::GetName(ShaderPlatform).ToString() / Material->GetDebugGroupName();
		if (const FString* MaterialUsh = MaterialEnvironment->IncludeVirtualPathToContentsMap.Find(TEXT("/Engine/Generated/Material.ush")))
		{
			IFileManager::Get().MakeDirectory(*MaterialDebugDir, true);
			FFileHelper::SaveStringToFile(*MaterialUsh, *(MaterialDebugDir / TEXT("Material.ush")));
		}

		if (const FMaterialInsights* Insights = Material->GetMaterialInsights())
		{
			if (!Insights->IRString.IsEmpty())
			{
				IFileManager::Get().MakeDirectory(*MaterialDebugDir, true);
				FFileHelper::SaveStringToFile(Insights->IRString, *(MaterialDebugDir / TEXT("MaterialIR.txt")));
			}
		}
	}

	// Iterate over all vertex factory types.
	for (const FMeshMaterialShaderMapLayout& MeshLayout : Layout.MeshShaderMaps)
	{
		const FMeshMaterialShaderMap* MeshShaderMap = GetMeshShaderMap(MeshLayout.VertexFactoryType);

		uint32 NumShadersPerVF = 0;
		TSet<FString> ShaderTypeNames;

		// Do not submit jobs for the shader types that are included in some pipeline stages if that pipeline is optimzing unused outputs.
		// In such a case, these shaders should not be used runtime anymore
		FPipelinedShaderFilter PipelinedShaderFilter(ShaderPlatform, MeshLayout.ShaderPipelines, ShaderMapId);

		// Iterate over all mesh material shader types.
		TMap<TShaderTypePermutation<const FShaderType>, FShaderCompileJob*> SharedShaderJobs;
		for (const FShaderLayoutEntry& Shader : MeshLayout.Shaders)
		{
			FMeshMaterialShaderType* ShaderType = static_cast<FMeshMaterialShaderType*>(Shader.ShaderType);
			if (!Material->ShouldCache(ShaderType, MeshLayout.VertexFactoryType))
			{
				continue;
			}

			if (QueueRecompileIfMissingLateType(ShaderMapId, Material, MeshLayout.VertexFactoryType) || QueueRecompileIfMissingLateType(ShaderMapId, Material, ShaderType))
			{
				continue;
			}

			// Verify that the shader map Id contains inputs for any shaders that will be put into this shader map
			checkf(ShaderMapId.ContainsVertexFactoryType(MeshLayout.VertexFactoryType), TEXT("Material shader map %s from material %s is missing expected vertex factory type %s. Parameters Differences:\n%s"),
				GetFriendlyName(), *Material->GetAssetPath().ToString(), MeshLayout.VertexFactoryType->GetName(), *DescribeCompilationShaderParametersDifferences(Material, MaterialParameters));

			checkf(ShaderMapId.ContainsShaderType(ShaderType, kUniqueShaderPermutationId), TEXT("Material shader map %s from material %s is missing expected shader type %s. Parameters Differences:\n%s"),
				GetFriendlyName(), *Material->GetAssetPath().ToString(), ShaderType->GetName(), *DescribeCompilationShaderParametersDifferences(Material, MaterialParameters));

			NumShadersPerVF++;
			// only compile the shader if we don't already have it and it is not a pipelined one
			if (!PipelinedShaderFilter.IsPipelinedType(ShaderType) && (!MeshShaderMap || !MeshShaderMap->HasShader(ShaderType, Shader.PermutationId)))
			{
				// Compile this mesh material shader for this material and vertex factory type.
				ShaderType->BeginCompileShader(InPriority,
					CompilingShaderMapId,
					Shader.PermutationId,
					ShaderPlatform,
					LocalPermutationFlags,
					Material,
					CompilationOutput,
					MaterialEnvironment,
					MeshLayout.VertexFactoryType,
					CompileJobs,
					Material->GetDebugGroupName(),
					DebugDescription,
					DebugExtension
				);
			}
		}

		// Now the pipeline jobs; if it's a shareable pipeline, do not add duplicate jobs
		for (FShaderPipelineType* Pipeline : MeshLayout.ShaderPipelines)
		{
			if (!Material->ShouldCachePipeline(Pipeline, MeshLayout.VertexFactoryType))
			{
				continue;
			}

			auto& StageTypes = Pipeline->GetStages();

			if (QueueRecompileIfMissingLateType(ShaderMapId, Material, MeshLayout.VertexFactoryType) || QueueRecompileIfMissingLateType(ShaderMapId, Material, Pipeline))
			{
				continue;
			}

			// Verify that the shader map Id contains inputs for any shaders that will be put into this shader map
			checkf(ShaderMapId.ContainsShaderPipelineType(Pipeline), TEXT("Material shader map %s from material %s missing expected pipeline type %s. Parameters Differences:\n%s"),
				GetFriendlyName(), *Material->GetAssetPath().ToString(), Pipeline->GetName(), *DescribeCompilationShaderParametersDifferences(Material, MaterialParameters));

			checkf(ShaderMapId.ContainsVertexFactoryType(MeshLayout.VertexFactoryType), TEXT("Material shader map %s from material %s missing expected Vertex Factory type %s. Parameters Differences:\n%s"),
				GetFriendlyName(), *Material->GetAssetPath().ToString(), MeshLayout.VertexFactoryType->GetName(), *DescribeCompilationShaderParametersDifferences(Material, MaterialParameters));

			if (Pipeline->ShouldOptimizeUnusedOutputs(ShaderPlatform))
			{
				NumShadersPerVF += StageTypes.Num();

				for (auto* ShaderType : StageTypes)
				{
					// Verify that the shader map Id contains inputs for any shaders that will be put into this shader map
					checkf(ShaderMapId.ContainsShaderType(ShaderType, kUniqueShaderPermutationId), TEXT("Material shader map %s from material %s missing expected shader type %s. Parameters Differences:\n%s"),
						GetFriendlyName(), *Material->GetAssetPath().ToString(), ShaderType->GetName(), *DescribeCompilationShaderParametersDifferences(Material, MaterialParameters));
				}

				// Make a pipeline job with all the stages
				FMeshMaterialShaderType::BeginCompileShaderPipeline(InPriority,
					CompilingShaderMapId,
					kUniqueShaderPermutationId,
					ShaderPlatform,
					LocalPermutationFlags,
					Material,
					CompilationOutput,
					MaterialEnvironment,
					MeshLayout.VertexFactoryType,
					Pipeline,
					CompileJobs,
					Material->GetDebugGroupName(),
					DebugDescription,
					DebugExtension);
			}
			else
			{
				// If sharing shaders amongst pipelines, add this pipeline as a dependency of an existing job
				for (const FShaderType* ShaderType : StageTypes)
				{
					TShaderTypePermutation<const FShaderType> ShaderTypePermutation(ShaderType, kUniqueShaderPermutationId);
					FShaderCompileJob** Job = SharedShaderJobs.Find(ShaderTypePermutation);
					checkf(Job, TEXT("Couldn't find existing shared job for mesh shader %s on pipeline %s!"), ShaderType->GetName(), Pipeline->GetName());
					auto* SingleJob = (*Job)->GetSingleShaderJob();
					auto& PipelinesToShare = SingleJob->SharingPipelines.FindOrAdd(MeshLayout.VertexFactoryType);
					check(!PipelinesToShare.Contains(Pipeline));
					PipelinesToShare.Add(Pipeline);
				}
			}
		}

		NumShaders += NumShadersPerVF;
		if (NumShadersPerVF > 0)
		{
			UE_LOGF(LogShaders, Verbose, "			%ls - %u shaders", MeshLayout.VertexFactoryType->GetName(), NumShadersPerVF);
			NumVertexFactories++;
		}
	}

	// Do not submit jobs for the shader types that are included in some pipeline stages if that pipeline is optimzing unused outputs.
	// In such a case, these shaders should not be used runtime anymore
	FPipelinedShaderFilter PipelinedShaderFilter(ShaderPlatform, Layout.ShaderPipelines, ShaderMapId);

	// Iterate over all material shader types.
	TMap<TShaderTypePermutation<const FShaderType>, FShaderCompileJob*> SharedShaderJobs;
	for (const FShaderLayoutEntry& Shader : Layout.Shaders)
	{
		FMaterialShaderType* ShaderType = static_cast<FMaterialShaderType*>(Shader.ShaderType);
		if (!Material->ShouldCache(ShaderType, nullptr))
		{
			continue;
		}

		if (QueueRecompileIfMissingLateType(ShaderMapId, Material, ShaderType))
		{
			continue;
		}

		// Verify that the shader map Id contains inputs for any shaders that will be put into this shader map
		checkf(ShaderMapId.ContainsShaderType(ShaderType, kUniqueShaderPermutationId), TEXT("Material shader map %s from Material %s missing expected shader type %s. Parameters Differences:\n%s"),
			GetFriendlyName(), *Material->GetAssetPath().ToString(), ShaderType->GetName(), *DescribeCompilationShaderParametersDifferences(Material, MaterialParameters));

		// Compile this material shader for this material.
		TArray<FString> ShaderErrors;

		// Only compile the shader if we don't already have it
		if (!PipelinedShaderFilter.IsPipelinedType(ShaderType) && !GetContent()->HasShader(ShaderType, Shader.PermutationId))
		{
			ShaderType->BeginCompileShader(InPriority,
				CompilingShaderMapId,
				Shader.PermutationId,
				Material,
				CompilationOutput,
				MaterialEnvironment,
				ShaderPlatform,
				LocalPermutationFlags,
				CompileJobs,
				Material->GetDebugGroupName(),
				DebugDescription,
				DebugExtension
			);
		}
		NumShaders++;
	}

	if (ShouldCompileShaderPipelines(ShaderPlatform))
	{
		for (FShaderPipelineType* Pipeline : Layout.ShaderPipelines)
		{
			if (!Material->ShouldCachePipeline(Pipeline, nullptr))
			{
				continue;
			}

			auto& StageTypes = Pipeline->GetStages();

			if (QueueRecompileIfMissingLateType(ShaderMapId, Material, Pipeline))
			{
				continue;
			}

			// Verify that the shader map Id contains inputs for any shaders that will be put into this shader map
			checkf(ShaderMapId.ContainsShaderPipelineType(Pipeline), TEXT("Material shader map %s from material %s missing expected pipeline type %s. Parameters Differences:\n%s"),
				GetFriendlyName(), *Material->GetAssetPath().ToString(), Pipeline->GetName(), *DescribeCompilationShaderParametersDifferences(Material, MaterialParameters));

			if (Pipeline->ShouldOptimizeUnusedOutputs(ShaderPlatform))
			{
				NumShaders += StageTypes.Num();
				FMaterialShaderType::BeginCompileShaderPipeline(InPriority,
					CompilingShaderMapId,
					ShaderPlatform,
					LocalPermutationFlags,
					Material,
					CompilationOutput,
					MaterialEnvironment,
					Pipeline,
					CompileJobs,
					Material->GetDebugGroupName(),
					DebugDescription,
					DebugExtension);
			}
			else
			{
				// If sharing shaders amongst pipelines, add this pipeline as a dependency of an existing job
				for (const FShaderType* ShaderType : StageTypes)
				{
					TShaderTypePermutation<const FShaderType> ShaderTypePermutation(ShaderType, kUniqueShaderPermutationId);
					FShaderCompileJob** Job = SharedShaderJobs.Find(ShaderTypePermutation);
					checkf(Job, TEXT("Couldn't find existing shared job for material shader %s on pipeline %s!"), ShaderType->GetName(), Pipeline->GetName());
					auto* SingleJob = (*Job)->GetSingleShaderJob();
					auto& PipelinesToShare = SingleJob->SharingPipelines.FindOrAdd(nullptr);
					check(!PipelinesToShare.Contains(Pipeline));
					PipelinesToShare.Add(Pipeline);
				}
			}
		}
	}

	UE_LOGF(LogShaders, Verbose, "		%u Shaders among %u VertexFactories", NumShaders, NumVertexFactories);

#if ALLOW_SHADERMAP_DEBUG_DATA
	if (IsRunningCookCommandlet())
	{
		for (const FShaderCommonCompileJobPtr& Job : CompileJobs)
		{
			TStringBuilder<2048> JobName;
			Job->AppendDebugName(JobName);
			InFlightJobs.Add(Job->Hash, { JobName.ToString(), Job->JobStatusPtr });
		}
	}
#endif

	GShaderCompilingManager->SubmitJobs(CompileJobs, Material->GetBaseMaterialPathName(), GetDebugDescription());

	return CompileJobs.Num();
}

/**
* Compiles the shaders for a material and caches them in this shader map.
* @param Material - The material to compile shaders for.
* @param InShaderMapId - the set of static parameters to compile for
* @param Platform - The platform to compile to
*/
void FMaterialShaderMap::Compile(
	FMaterial* Material,
	const FMaterialShaderMapId& InShaderMapId,
	const TRefCountPtr<FSharedShaderCompilerEnvironment>& MaterialEnvironment,
	const FMaterialCompilationOutput& InMaterialCompilationOutput,
	EShaderPlatform InPlatform,
	EMaterialShaderPrecompileMode PrecompileMode)
{
	if (FPlatformProperties::RequiresCookedData())
	{
		UE_LOGF(LogMaterial, Fatal, "Trying to compile %ls at run-time, which is not supported on consoles!", *Material->GetFriendlyName());
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialShaderMap::Compile);
	check(!Material->bContainsInlineShaders);

	// Assign a unique identifier so that shaders from this shader map can be associated with it after a deferred compile
	AcquireCompilingId(MaterialEnvironment); 

	FMaterialShaderMapContent* NewContent = new FMaterialShaderMapContent(InPlatform);
	NewContent->MaterialCompilationOutput = InMaterialCompilationOutput;
	AssignContent(NewContent);

	ShaderMapId = InShaderMapId;
	bIsPersistent = Material->IsPersistent();

	// Fill in UserSceneTextureOutput -- only supported for post process domain, and not supported for BL_ReplacingTonemapper
	const UMaterial* MaterialObject = Material->GetMaterialInterface()->GetMaterial();
	if (MaterialObject && MaterialObject->MaterialDomain == EMaterialDomain::MD_PostProcess && MaterialObject->BlendableLocation != EBlendableLocation::BL_ReplacingTonemapper)
	{
		NewContent->UserSceneTextureOutput = FScriptName(MaterialObject->UserSceneTexture);
		NewContent->UserTextureDivisorX = MaterialObject->UserTextureDivisor.X;
		NewContent->UserTextureDivisorY = MaterialObject->UserTextureDivisor.Y;
		NewContent->ResolutionRelativeToInput = FScriptName(MaterialObject->ResolutionRelativeToInput);
	}

#if ALLOW_SHADERMAP_DEBUG_DATA
	// Store the material name for debugging purposes.
	// Note: Material instances with static parameters will have the same FriendlyName for their shader maps!
	NewContent->FriendlyName = Material->GetFriendlyName();

	// Log debug information about the material being compiled.
	const FString MaterialUsage = Material->GetMaterialUsageDescription();
	FString WorkingDebugDescription = FString::Printf(
		TEXT("Compiling %s: Platform=%s, Usage=%s"),
		*NewContent->FriendlyName,
		*FDataDrivenShaderPlatformInfo::GetName(InPlatform).ToString(),
		*MaterialUsage
	);
	for (int32 StaticSwitchIndex = 0; StaticSwitchIndex < ShaderMapId.GetStaticSwitchParameters().Num(); ++StaticSwitchIndex)
	{
		const FStaticSwitchParameter& StaticSwitchParameter = ShaderMapId.GetStaticSwitchParameters()[StaticSwitchIndex];
		WorkingDebugDescription += FString::Printf(
			TEXT(", StaticSwitch'%s'=%s"),
			*StaticSwitchParameter.ParameterInfo.ToString(),
			StaticSwitchParameter.Value ? TEXT("True") : TEXT("False")
		);
	}
	for (int32 StaticMaskIndex = 0; StaticMaskIndex < ShaderMapId.GetStaticComponentMaskParameters().Num(); ++StaticMaskIndex)
	{
		const FStaticComponentMaskParameter& StaticComponentMaskParameter = ShaderMapId.GetStaticComponentMaskParameters()[StaticMaskIndex];
		WorkingDebugDescription += FString::Printf(
			TEXT(", StaticMask'%s'=%s%s%s%s"),
			*StaticComponentMaskParameter.ParameterInfo.ToString(),
			StaticComponentMaskParameter.R ? TEXT("R") : TEXT(""),
			StaticComponentMaskParameter.G ? TEXT("G") : TEXT(""),
			StaticComponentMaskParameter.B ? TEXT("B") : TEXT(""),
			StaticComponentMaskParameter.A ? TEXT("A") : TEXT("")
		);
	}
	for (int32 StaticLayerIndex = 0; StaticLayerIndex < ShaderMapId.GetTerrainLayerWeightParameters().Num(); ++StaticLayerIndex)
	{
		const FStaticTerrainLayerWeightParameter& StaticTerrainLayerWeightParameter = ShaderMapId.GetTerrainLayerWeightParameters()[StaticLayerIndex];
		WorkingDebugDescription += FString::Printf(
			TEXT(", StaticTerrainLayer'%s'=%s"),
			*StaticTerrainLayerWeightParameter.LayerName.ToString(),
			*FString::Printf(TEXT("Weightmap%u"), StaticTerrainLayerWeightParameter.WeightmapIndex)
		);
	}

	if (ShaderMapId.GetMaterialLayersId())
	{
		const FMaterialLayersFunctions::ID& MaterialLayersId = *ShaderMapId.GetMaterialLayersId();
		WorkingDebugDescription += TEXT("Layers:");
		bool StartWithComma = false;
		for (const auto &Layer : MaterialLayersId.LayerIDs)
		{
			WorkingDebugDescription += (StartWithComma ? TEXT(", ") : TEXT("")) + Layer.ToString();
			StartWithComma = true;
		}
		WorkingDebugDescription += TEXT(", Blends:");
		StartWithComma = false;
		for (const auto &Blend : MaterialLayersId.BlendIDs)
		{
			WorkingDebugDescription += (StartWithComma ? TEXT(", ") : TEXT("")) + Blend.ToString();
			StartWithComma = true;
		}
		WorkingDebugDescription += TEXT(", LayerStates:");
		StartWithComma = false;
		for (bool State : MaterialLayersId.LayerStates)
		{
			WorkingDebugDescription += (StartWithComma ? TEXT(", ") : TEXT(""));
			WorkingDebugDescription += (State ? TEXT("1") : TEXT("0"));
			StartWithComma = true;
		}
	}

	// If we aren't actually compiling shaders don't print the debug message that we are compiling shaders.
	if (PrecompileMode != EMaterialShaderPrecompileMode::None)
	{
		UE_LOGF(LogShaders, Verbose, "	%ls", *WorkingDebugDescription);
	}
	NewContent->DebugDescription = *WorkingDebugDescription;
#else
	FString DebugExtension;
#endif 

	Material->SetCompilingShaderMap(this);

	// Register this shader map in the global map with the material's ID.
	Register(InPlatform);

	// Mark the shader map as not having been finalized with ProcessCompilationResults
	bCompilationFinalized = false;

	// Mark as not having been compiled
	bCompiledSuccessfully = false;

	if (PrecompileMode != EMaterialShaderPrecompileMode::None)
	{
		EShaderCompileJobPriority CompilePriority = EShaderCompileJobPriority::Low;
		if (PrecompileMode == EMaterialShaderPrecompileMode::Synchronous)
		{
			CompilePriority = EShaderCompileJobPriority::High;
		}
		else if (!Material->IsPersistent())
		{
			// Note: using Material->IsPersistent() to detect whether this is a preview material which should have higher priority over background compiling
			CompilePriority = EShaderCompileJobPriority::Normal;
		}

		// Material can filter out all our shader types, essentially preventing the compilation from happening, which can make the shadermap stuck in
		// "always being compiled" mode. If we find out that we submitted 0 jobs, consider compilation finished.
		// Note that the shader map can be shared between FMaterials. Here we assume that they all will filter the shader types the same
		// (and have no good way to check this).
		if (SubmitCompileJobs(CompilingId, Material, MaterialEnvironment, CompilePriority) == 0)
		{
			RemoveCompilingDependency(Material);
			if (CompilingId == 0u)
			{
				bCompilationFinalized = true;
				bCompiledSuccessfully = true;
				// create resource code even if it's empty (needed during the serialization and possibly other places).
				GetResourceCode();

#if WITH_EDITOR
				if (bIsPersistent)
				{
					SaveToDerivedDataCache(FConservativeShaderParameters(Material));
				}
#endif
			}
		}
	}

	// Compile the shaders for this shader map now if the material is not deferring and deferred compiles are not enabled globally
	// If we're early in the startup we can save some time by compiling all special/default materials asynchronously, even if normally they are synchronous
	if (CompilingId != 0u && PrecompileMode == EMaterialShaderPrecompileMode::Synchronous && !PoolSpecialMaterialsCompileJobs())
	{
		TArray<int32> CurrentShaderMapId;
		CurrentShaderMapId.Add(CompilingId);
		GShaderCompilingManager->FinishCompilation(
			GetFriendlyName(),
			CurrentShaderMapId);
	}
}

static FHashedName GetPreprocessedSourceKey(const FVertexFactoryType* VertexFactoryType, const FShaderType* ShaderType, int32 PermutationId)
{
	if (VertexFactoryType)
	{
		return FHashedName(FString::Printf(TEXT("%s/%s/%d"), VertexFactoryType->GetName(), ShaderType->GetName(), PermutationId));
	}
	else
	{
		return FHashedName(FString::Printf(TEXT("%s/%d"), ShaderType->GetName(), PermutationId));
	}
}

/**
 * Adds the code of a finished job to the map's code if the job's shader is in the map.
 * A map can receive several results for one shader and keeps the first. In the exceptional case that the code 
 * of a later result differs from an already present one, we do not add it and just log it.
 */
static void AddShaderCode(FShaderMapResourceCode& Code, const FShaderCompileJob& Job, const FShader& KeptShader, const TCHAR* ShaderMapName)
{
	if (KeptShader.GetOutputHash() == Job.Output.OutputHash)
	{
		Code.AddShaderCompilerOutput(Job.Output, Job.Key, Job.Input.GenerateDebugInfo(), Job.Input.GetPipelineUsage());
	}
	else
	{
		UE_LOGF(LogMaterial, Log, "%ls: discarded a compile result for %ls whose code differs from the shader the map already has", ShaderMapName, *Job.Key.ToString());
	}
}

FShader* FMaterialShaderMap::ProcessCompilationResultsForSingleJob(FShaderCompileJob* SingleJob, const FShaderPipelineType* ShaderPipeline, uint64 MaterialShaderMapHash)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialShaderMap::ProcessCompilationResultsForSingleJob);

	check(SingleJob);
	const FShaderCompileJob& CurrentJob = *SingleJob;
	check(CurrentJob.Id == CompilingId);
	checkf(CurrentJob.Input.Target.Platform == GetShaderPlatform(), TEXT("Job %s platform %s does not match shader map platform %s"), 
		*CurrentJob.Input.ShaderName,
		*LexToString(CurrentJob.Input.Target.GetPlatform()),
		*LexToString(GetShaderPlatform()));

#if ALLOW_SHADERMAP_DEBUG_DATA
	CompileTime += SingleJob->Output.CompileTime;
#endif
	const FMaterialUniformView Uniforms = GetUniforms();
	FShader* Shader = nullptr;
	if (CurrentJob.Key.VFType)
	{
		const FVertexFactoryType* VertexFactoryType = CurrentJob.Key.VFType;
		check(VertexFactoryType->IsUsedWithMaterials());
		FMeshMaterialShaderMap* MeshShaderMap = AcquireMeshShaderMap(VertexFactoryType);

		check(MeshShaderMap);
		const FMeshMaterialShaderType* MeshMaterialShaderType = CurrentJob.Key.ShaderType->GetMeshMaterialShaderType();
		check(MeshMaterialShaderType);
		Shader = MeshMaterialShaderType->FinishCompileShader(Uniforms, MaterialShaderMapHash, CurrentJob, ShaderPipeline, GetFriendlyName());
		check(Shader);
		if (!ShaderPipeline)
		{
			//check(!MeshShaderMap->HasShader(MeshMaterialShaderType, CurrentJob.PermutationId));
			Shader = MeshShaderMap->FindOrAddShader(MeshMaterialShaderType->GetHashedName(), CurrentJob.Key.PermutationId, Shader);
		}
	}
	else
	{
		const FMaterialShaderType* MaterialShaderType = CurrentJob.Key.ShaderType->GetMaterialShaderType();
		check(MaterialShaderType);
		Shader = MaterialShaderType->FinishCompileShader(Uniforms, MaterialShaderMapHash, CurrentJob, ShaderPipeline, GetFriendlyName());

		check(Shader);
		if (!ShaderPipeline)
		{
			//check(!GetContent()->HasShader(MaterialShaderType, CurrentJob.PermutationId));
			Shader = GetMutableContent()->FindOrAddShader(MaterialShaderType->GetHashedName(), CurrentJob.Key.PermutationId, Shader);
		}
	}

	// A pipeline stage's code is added by the caller, once the pipeline has kept or discarded the stage.
	if (!ShaderPipeline)
	{
		AddShaderCode(*GetResourceCode(), CurrentJob, *Shader, GetFriendlyName());
	}

	// add shader source
	{
		// Keep the preprocessed source list sorted by a name constructed from VF/ShaderType/PermutationId and deduplicate entries
		const FHashedName Key = GetPreprocessedSourceKey(CurrentJob.Key.VFType, CurrentJob.Key.ShaderType, CurrentJob.Key.PermutationId);

		const int32 Index = Algo::LowerBoundBy(GetMutableContent()->ShaderProcessedSource, Key, [](const FMaterialProcessedSource& Value) { return Value.Name; });
		if (Index >= GetMutableContent()->ShaderProcessedSource.Num() || GetMutableContent()->ShaderProcessedSource[Index].Name != Key)
		{
			GetMutableContent()->ShaderProcessedSource.EmplaceAt(Index, Key, CurrentJob.GetFinalSourceView().GetData());
		}
	}

	return Shader;
}

void FMaterialShaderMap::AppendCompileStateDebugInfo(FStringBuilderBase& OutDebugInfo) const
{
#if ALLOW_SHADERMAP_DEBUG_DATA
	check(IsRunningCookCommandlet()); 
	for (const TPair<uint32, TPair<FString, TSharedPtr<FShaderCompileJobStatus>>>& StatusPair : InFlightJobs)
	{
		TSharedPtr<FShaderCompileJobStatus> Status = StatusPair.Value.Value;
		OutDebugInfo << "Waiting on job [" << StatusPair.Value.Key << "]";
		if (!Status->GetInputHash().IsZero())
		{
			OutDebugInfo << " (input hash " << LexToString(Status->GetInputHash()) << ")";
		}
		OutDebugInfo << "; current status is: " << LexToString(Status->GetStatus()) << ", completion method is: " << LexToString(Status->GetCompletionMethod()) << "\n";
	}
#endif
}

void FMaterialShaderMap::ProcessCompilationResults(const TArray<FShaderCommonCompileJobPtr>& InCompilationResults, int32& InOutJobIndex, float& TimeBudget)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialShaderMap::ProcessCompilationResults);

	check(!bCompilationFinalized);

	double StartTime = FPlatformTime::Seconds();

	uint64 MaterialShaderMapHash = ShaderMapId.GetMaterialHash();

	do
	{
		auto& BaseJob = InCompilationResults[InOutJobIndex++];
#if ALLOW_SHADERMAP_DEBUG_DATA
		if (IsRunningCookCommandlet())
		{
			InFlightJobs.Remove(BaseJob->Hash);
		}
#endif

		FShaderCompileJob* SingleJob = BaseJob->GetSingleShaderJob();
		if (SingleJob)
		{
			FShader* Shader = ProcessCompilationResultsForSingleJob(SingleJob, nullptr, MaterialShaderMapHash);
			UE::MaterialShaderCompileTimes::RecordJob(CompilingId, *SingleJob, nullptr);
			for (const auto& Pair : SingleJob->SharingPipelines)
			{
				const FVertexFactoryType* VFType = Pair.Key;
				FShaderMapContent* ShaderMapForPipeline = GetMutableContent();
				if (VFType)
				{
					ShaderMapForPipeline = AcquireMeshShaderMap(VFType->GetHashedName());
				}

				for (const FShaderPipelineType* PipelineType : Pair.Value)
				{
					FShaderPipeline* Pipeline = ShaderMapForPipeline->GetShaderPipeline(PipelineType);
					if (!Pipeline)
					{
						Pipeline = new FShaderPipeline(PipelineType);
						ShaderMapForPipeline->AddShaderPipeline(Pipeline);
					}
					Pipeline->AddShader(Shader, SingleJob->Key.PermutationId);
					UE::MaterialShaderCompileTimes::RecordJob(CompilingId, *SingleJob, PipelineType);
				}
			}
		}
		else
		{
			auto* PipelineJob = BaseJob->GetShaderPipelineJob();
			check(PipelineJob);

			const FShaderPipelineCompileJob& CurrentJob = *PipelineJob;
			check(CurrentJob.Id == CompilingId);

			const FVertexFactoryType* VertexFactoryType = CurrentJob.StageJobs[0]->GetSingleShaderJob()->Key.VFType;
			FShaderPipeline* ShaderPipeline = new FShaderPipeline(CurrentJob.Key.ShaderPipeline);
			if (VertexFactoryType)
			{
				check(VertexFactoryType->IsUsedWithMaterials());
				FMeshMaterialShaderMap* MeshShaderMap = AcquireMeshShaderMap(VertexFactoryType);
				check(MeshShaderMap);
				ShaderPipeline = MeshShaderMap->FindOrAddShaderPipeline(ShaderPipeline);
			}
			else
			{
				ShaderPipeline = GetMutableContent()->FindOrAddShaderPipeline(ShaderPipeline);
			}

			for (int32 Index = 0; Index < CurrentJob.StageJobs.Num(); ++Index)
			{
				SingleJob = CurrentJob.StageJobs[Index]->GetSingleShaderJob();
				FShader* Shader = ProcessCompilationResultsForSingleJob(SingleJob, PipelineJob->Key.ShaderPipeline, MaterialShaderMapHash);
				UE::MaterialShaderCompileTimes::RecordJob(CompilingId, *SingleJob, PipelineJob->Key.ShaderPipeline);
				Shader = ShaderPipeline->FindOrAddShader(Shader, SingleJob->Key.PermutationId);
				AddShaderCode(*GetResourceCode(), *SingleJob, *Shader, GetFriendlyName());
				check(VertexFactoryType == CurrentJob.StageJobs[Index]->GetSingleShaderJob()->Key.VFType);
			}
			ShaderPipeline->Validate(CurrentJob.Key.ShaderPipeline);
		}

		double NewStartTime = FPlatformTime::Seconds();
		TimeBudget -= NewStartTime - StartTime;
		StartTime = NewStartTime;
	}
	while ((TimeBudget > 0.0f) && InOutJobIndex < InCompilationResults.Num());
}

#endif // WITH_EDITOR

#if WITH_EDITOR
const FMemoryImageString* FMaterialShaderMap::GetShaderSource(const FVertexFactoryType* VertexFactoryType, const FShaderType* ShaderType, int32 PermutationId) const
{
	FHashedName Key = GetPreprocessedSourceKey(VertexFactoryType, ShaderType, PermutationId);
	for (const FMaterialProcessedSource& Source : GetContent()->ShaderProcessedSource)
	{
		if (Source.Name == Key)
		{
			return &Source.Source;
		}
	}

	return nullptr;
}
#endif // WITH_EDITOR

#if WITH_EDITOR
FMaterialShaderMap* FMaterialShaderMap::AcquireFinalizedClone()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMaterialShaderMap::AcquireFinalizedClone);

	checkSlow(IsInGameThread());

	const FMaterialShaderMapContent* LocalContent = GetContent();
	FShaderMapResourceCode* LocalCode = GetResourceCode();

	checkf(LocalContent, TEXT("Can't clone shader map %s"), GetFriendlyName());
	checkf(LocalCode, TEXT("Can't clone shader map %s"), GetFriendlyName());

	if (GetFrozenContentSize() == 0u)
	{
		// If content isn't frozen yet, make sure to finalize it before making clone
		const_cast<FMaterialShaderMapContent*>(LocalContent)->Finalize(LocalCode);
	}

	LocalContent->Validate(*this);

	if (FinalizedClone && FinalizedClone->GetShaderContentHash() == GetShaderContentHash())
	{
		// Re-used existing clone if it's still valid
		return FinalizedClone;
	}

	FMaterialShaderMap* Clone = new FMaterialShaderMap();
	Clone->ShaderMapId = ShaderMapId;
	Clone->bCompilationFinalized = bCompilationFinalized;
	Clone->bCompiledSuccessfully = bCompiledSuccessfully;
	Clone->bIsPersistent = bIsPersistent;
	Clone->AssignCopy(*this);
	Clone->AssociateWithAssets(CopyAssociatedAssets());

	FinalizedClone = Clone;
	return Clone;
}

FMaterialShaderMap* FMaterialShaderMap::GetFinalizedClone() const
{
	return FinalizedClone;
}

void FMaterialShaderMap::ImportShaders(const FMaterialShaderMap& Source)
{
	check(IsInGameThread());
	check(CompilingId != 0u);
	
	FMaterialShaderMapContent* LocalContent = GetMutableContent();
	FShaderMapResourceCode* LocalCode = GetResourceCode();
	LocalContent->ImportShaders(*Source.GetContent(), Source, *LocalCode);
	for (const FMeshMaterialShaderMap* SourceMeshShaderMap : Source.GetContent()->OrderedMeshShaderMaps)
	{
		if (SourceMeshShaderMap)
		{
			LocalContent->AcquireMeshShaderMap(SourceMeshShaderMap->GetVertexFactoryTypeName())->ImportShaders(*SourceMeshShaderMap, Source, *LocalCode);
		}
	}
}
#endif // WITH_EDITOR

#if WITH_EDITOR
uint32 FMaterialShaderMap::GetMaxTextureSamplers() const
{
	uint32 MaxTextureSamplers = GetContent()->GetMaxTextureSamplersShaderMap(*this);

	for (int32 Index = 0;Index < GetContent()->OrderedMeshShaderMaps.Num();Index++)
	{
		const FMeshMaterialShaderMap* MeshShaderMap = GetContent()->OrderedMeshShaderMaps[Index];
		if (MeshShaderMap)
		{
			MaxTextureSamplers = FMath::Max(MaxTextureSamplers, MeshShaderMap->GetMaxTextureSamplersShaderMap(*this));
		}
	}

	return MaxTextureSamplers;
}
#endif // WITH_EDITOR

#if WITH_EDITOR
void FMaterialShaderMap::GetEstimatedLWCFuncUsageComplexity(uint32& LWCComplexityVS, uint32& LWCComplexityPS, uint32& LWCComplexityCS) const
{
	auto GetLWCComplexity = [](const uint16 (&Usages)[(int)ELWCFunctionKind::Max]) {
		int Complexity = 0;
		for (int Idx = 0; Idx < (int)ELWCFunctionKind::Max; Idx++)
		{
			int CurUsages = Usages[Idx];
			int Cost;
			switch ((ELWCFunctionKind)Idx)
			{
				// Somewhat arbitrary, but broadly assigns cost classes compared to working in a local/translated space instead.
				case ELWCFunctionKind::Constructor:
				case ELWCFunctionKind::Promote:
					Cost = 0;
					break;
				case ELWCFunctionKind::Demote:
					Cost = 10;
					break;
				case ELWCFunctionKind::Add:
				case ELWCFunctionKind::Subtract:
					Cost = 20;
					break;
				case ELWCFunctionKind::MultiplyVectorVector:
				case ELWCFunctionKind::MultiplyVectorMatrix:
				case ELWCFunctionKind::MultiplyMatrixMatrix:
				case ELWCFunctionKind::Divide:
					Cost = 30;
					break;
				default:
					Cost = 40;
			}
			Complexity += Cost * CurUsages;
		}
		return Complexity;
	};
	LWCComplexityVS = GetLWCComplexity(GetContent()->MaterialCompilationOutput.EstimatedLWCFuncUsagesVS);
	LWCComplexityPS = GetLWCComplexity(GetContent()->MaterialCompilationOutput.EstimatedLWCFuncUsagesPS);
	LWCComplexityCS = GetLWCComplexity(GetContent()->MaterialCompilationOutput.EstimatedLWCFuncUsagesCS);
}
#endif

#if WITH_EDITOR
void FMaterialShaderMap::InitializeForODSC(EShaderPlatform TargetShaderPlatform, const FMaterialCompilationOutput& NewCompilationOutput)
{
	// Empty Content
	FMaterialShaderMapContent* NewContent = new FMaterialShaderMapContent(TargetShaderPlatform);
	NewContent->MaterialCompilationOutput = NewCompilationOutput;
	AssignContent(NewContent);

	// Empty Code
	GetResourceCode();
}
#endif // WITH_EDITOR

#if WITH_EDITOR
void FMaterialShaderMap::GetOutdatedTypes(TArray<const FShaderType*>& OutdatedShaderTypes, TArray<const FShaderPipelineType*>& OutdatedShaderPipelineTypes, TArray<const FVertexFactoryType*>& OutdatedFactoryTypes) const
{
	FShaderMapBase::GetOutdatedTypes(OutdatedShaderTypes, OutdatedShaderPipelineTypes, OutdatedFactoryTypes);

	for (FMeshMaterialShaderMap* MeshShaderMap : GetContent()->OrderedMeshShaderMaps)
	{
		if (MeshShaderMap)
		{
			MeshShaderMap->GetOutdatedTypes(*this, OutdatedShaderTypes, OutdatedShaderPipelineTypes, OutdatedFactoryTypes);
		}
	}
}

void FMaterialShaderMap::SaveShaderStableKeys(EShaderPlatform TargetShaderPlatform, const FStableShaderKeyAndValue& SaveKeyVal)
{
	FShaderMapBase::SaveShaderStableKeys(TargetShaderPlatform, SaveKeyVal);
	for (FMeshMaterialShaderMap* MeshShaderMap : GetContent()->OrderedMeshShaderMaps)
	{
		if (MeshShaderMap)
		{
			MeshShaderMap->SaveShaderStableKeys(*this, TargetShaderPlatform, SaveKeyVal);
		}
	}
}
#endif // WITH_EDITOR

