// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicWindProvider.h"
#include "DynamicWindData.h"
#include "DynamicWindSkeletalData.h"
#include "DynamicWindLog.h"
#include "Animation/Skeleton.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "UObject/UObjectIterator.h"
#include "Engine/Texture.h"
#include "ComponentRecreateRenderStateContext.h"
#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "SkinningSceneExtensionProxy.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RenderGraphUtils.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderingThread.h"
#include "RenderUtils.h"
#include "ScenePrivate.h"
#include "SkeletalMeshTypes.h"
#include "SkeletalRenderPublic.h"
#include "SkinningDefinitions.h"
#include "TextureResource.h"

#if !UE_BUILD_SHIPPING
#include "Dom/JsonObject.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
	// Debug telemetry: per-bone JSON dump emitted by WriteBoneDataForSkeleton when
	// `DynamicWind.LogBoneDerivation` is non-zero. Files land in <ProjectSavedDir>/DynamicWind/<AssetName>.json.
	// Useful for inspecting derived physics values (mass, inertia, frequency, damping ratio,
	// shedding scale) and sanity-checking the analyzer's mesh integration.
	namespace BoneJsonDump
	{
		inline TArray<TSharedPtr<FJsonValue>> Vec3Array(const FVector3f& V)
		{
			return {
				MakeShared<FJsonValueNumber>(V.X),
				MakeShared<FJsonValueNumber>(V.Y),
				MakeShared<FJsonValueNumber>(V.Z)
			};
		}

		struct FBoneRecord
		{
			int32 BoneIndex = INDEX_NONE;
			FName BoneName;
			int32 ParentIndex = INDEX_NONE;
			bool bIsTrunkBone = false;
			FVector3f BindPosePosition = FVector3f::ZeroVector;
			FVector4f BindPoseRotation = FVector4f(0, 0, 0, 1);
			float MassKg = 0.0f;
			float InertiaKgM2 = 0.0f;
			float DragArea = 0.0f;
			float DragCoeff = 0.0f;
			float Stiffness = 0.0f;
			float Damping = 0.0f;
			float FrequencyHz = 0.0f;
			float DampingRatio = 0.0f;
			float MaxBendRad = 0.0f;
			float SheddingCoefficient = 0.0f;
			float SheddingFrequencyScale = 0.0f;
			const FDynamicWindMeshBoneData* MeshBone = nullptr;
		};

		TSharedRef<FJsonObject> BuildBoneObject(const FBoneRecord& R)
		{
			TSharedRef<FJsonObject> BoneObj = MakeShared<FJsonObject>();
			BoneObj->SetNumberField(TEXT("index"), R.BoneIndex);
			BoneObj->SetStringField(TEXT("name"), R.BoneName.ToString());
			BoneObj->SetNumberField(TEXT("parent"), R.ParentIndex);
			BoneObj->SetBoolField  (TEXT("is_trunk"), R.bIsTrunkBone);
			BoneObj->SetArrayField (TEXT("bind_pos_cm"), Vec3Array(R.BindPosePosition));

			const TArray<TSharedPtr<FJsonValue>> Rot = {
				MakeShared<FJsonValueNumber>(R.BindPoseRotation.X),
				MakeShared<FJsonValueNumber>(R.BindPoseRotation.Y),
				MakeShared<FJsonValueNumber>(R.BindPoseRotation.Z),
				MakeShared<FJsonValueNumber>(R.BindPoseRotation.W) };
			BoneObj->SetArrayField(TEXT("bind_rot_quat"), Rot);

			BoneObj->SetNumberField(TEXT("mass_kg"),                  R.MassKg);
			BoneObj->SetNumberField(TEXT("inertia_kgm2"),             R.InertiaKgM2);
			BoneObj->SetNumberField(TEXT("drag_area_m2"),             R.DragArea);
			BoneObj->SetNumberField(TEXT("drag_coeff"),               R.DragCoeff);
			BoneObj->SetNumberField(TEXT("stiffness"),                R.Stiffness);
			BoneObj->SetNumberField(TEXT("damping"),                  R.Damping);
			BoneObj->SetNumberField(TEXT("frequency_hz"),             R.FrequencyHz);
			BoneObj->SetNumberField(TEXT("damping_ratio"),            R.DampingRatio);
			BoneObj->SetNumberField(TEXT("max_bend_rad"),             R.MaxBendRad);
			BoneObj->SetNumberField(TEXT("shedding_coefficient"),     R.SheddingCoefficient);
			BoneObj->SetNumberField(TEXT("shedding_frequency_scale"), R.SheddingFrequencyScale);

			if (R.MeshBone != nullptr)
			{
				const FDynamicWindMeshBoneData& M = *R.MeshBone;

				TSharedRef<FJsonObject> SubtreeObj = MakeShared<FJsonObject>();
				SubtreeObj->SetNumberField(TEXT("mass_kg"),                M.SubtreeMass);
				SubtreeObj->SetNumberField(TEXT("drag_area_m2"),           M.SubtreeDragArea);
				SubtreeObj->SetNumberField(TEXT("inertia_about_com_kgm2"), M.SubtreeInertiaAboutCOM);
				SubtreeObj->SetArrayField (TEXT("com_offset_cm"),          Vec3Array(M.SubtreeCenterOfMassOffset));
				SubtreeObj->SetArrayField (TEXT("cop_offset_cm"),          Vec3Array(M.SubtreeCenterOfPressureOffset));
				BoneObj->SetObjectField(TEXT("subtree"), SubtreeObj);

				TSharedRef<FJsonObject> IncrementalObj = MakeShared<FJsonObject>();
				IncrementalObj->SetNumberField(TEXT("mass_kg"),                  M.IncrementalMass);
				IncrementalObj->SetNumberField(TEXT("drag_area_m2"),             M.IncrementalDragArea);
				IncrementalObj->SetNumberField(TEXT("inertia_about_joint_kgm2"), M.IncrementalInertiaAboutJoint);
				IncrementalObj->SetArrayField (TEXT("com_offset_cm"),            Vec3Array(M.IncrementalCenterOfMassOffset));
				IncrementalObj->SetArrayField (TEXT("cop_offset_cm"),            Vec3Array(M.IncrementalCenterOfPressureOffset));
				BoneObj->SetObjectField(TEXT("incremental"), IncrementalObj);

				TSharedRef<FJsonObject> SelfObj = MakeShared<FJsonObject>();
				SelfObj->SetNumberField(TEXT("length_m"),                M.LengthInMeters);
				SelfObj->SetNumberField(TEXT("inertia_about_com_kgm2"),  M.InertiaAboutCenterOfMass);
				SelfObj->SetArrayField (TEXT("com_offset_cm"),           Vec3Array(M.CenterOfMassOffset));
				SelfObj->SetArrayField (TEXT("cop_offset_cm"),           Vec3Array(M.CenterOfPressureOffset));
				BoneObj->SetObjectField(TEXT("self"), SelfObj);
			}

			return BoneObj;
		}

		void WriteToFile(
			const FString& MeshName,
			uint32 NumBones,
			float SkeletonHeightCm,
			const TArray<TSharedPtr<FJsonValue>>& BoneJsonArray)
		{
			TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetNumberField(TEXT("num_bones"), int32(NumBones));
			Root->SetNumberField(TEXT("skeleton_height_cm"), SkeletonHeightCm);
			Root->SetArrayField (TEXT("bones"), BoneJsonArray);

			FString OutString;
			TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutString);
			FJsonSerializer::Serialize(Root, Writer);

			const FString OutDir  = FPaths::ProjectSavedDir() / TEXT("DynamicWind");
			IFileManager::Get().MakeDirectory(*OutDir, /*Tree=*/true);
			const FString OutPath = OutDir / (MeshName + TEXT(".json"));

			if (FFileHelper::SaveStringToFile(OutString, *OutPath))
			{
				UE_LOGF(LogDynamicWind, Display, "DynamicWind: dumped %d bones to %ls", BoneJsonArray.Num(), *OutPath);
			}
			else
			{
				UE_LOGF(LogDynamicWind, Warning, "DynamicWind: failed to write %ls", *OutPath);
			}
		}
	} // namespace BoneJsonDump
} // anonymous namespace
#endif // !UE_BUILD_SHIPPING

static FGuid GDynamicWindTransformProviderId(DYNAMIC_WIND_TRANSFORM_PROVIDER_GUID);

DECLARE_GPU_STAT(DynamicWind);

#include "DynamicWindStats.h"

DEFINE_STAT(STAT_DynamicWind_ActiveTracks);
DEFINE_STAT(STAT_DynamicWind_ActiveForces);
DEFINE_STAT(STAT_DynamicWind_ActivePushCapsules);
DEFINE_STAT(STAT_DynamicWind_ActiveComponents);
DEFINE_STAT(STAT_DynamicWind_UniqueBatches);
DEFINE_STAT(STAT_DynamicWind_RegisteredInstances);
DEFINE_STAT(STAT_DynamicWind_PromotedInstances);
DEFINE_STAT(STAT_DynamicWind_IntegrateBlocks);
DEFINE_STAT(STAT_DynamicWind_FKBlocks);
DEFINE_STAT(STAT_DynamicWind_BoneStateBufferMem);
DEFINE_STAT(STAT_DynamicWind_BoneDataBufferMem);
DEFINE_STAT(STAT_DynamicWind_LeafPathBufferMem);
DEFINE_STAT(STAT_DynamicWind_OctreeMemory);

namespace
{

static const FGuid DynamicWindTransformProviderId(DYNAMIC_WIND_TRANSFORM_PROVIDER_GUID);

TAutoConsoleVariable<float> CVarDynamicWindOverrideSpeed(
	TEXT("DynamicWind.OverrideSpeed"),
	-1.0f,
	TEXT("Overrides the wind speed. If this value is below 0.0f, then use the default wind speed set on the dynamic wind actor."),
	ECVF_RenderThreadSafe | ECVF_Default
);

TAutoConsoleVariable<float> CVarDynamicWindOverrideAmplitude(
	TEXT("DynamicWind.OverrideAmplitude"),
	-1.0f,
	TEXT("Overrides the wind amplitude. If this value is below 0.0f, then use the default wind amplitude set on the dynamic wind actor."),
	ECVF_RenderThreadSafe | ECVF_Default
);

TAutoConsoleVariable<float> CVarDynamicWindOverrideRateOfChange(
	TEXT("DynamicWind.OverrideRateOfChange"),
	0.5f,
	TEXT("Overrides the rate of change per second of the wind amplitude. It is used to smooth the wind amplitude over time to prevent animation popping."),
	ECVF_RenderThreadSafe | ECVF_Default
);

TAutoConsoleVariable<bool> CVarDynamicWindUseSine(
	TEXT("DynamicWind.UseSine"),
	false,
	TEXT("Forces dynamic wind to use a basic sine function to transform the bones."),
	ECVF_RenderThreadSafe | ECVF_Default
);

TAutoConsoleVariable<bool> CVarDynamicWindPreferAsyncCompute(
	TEXT("DynamicWind.PreferAsyncCompute"),
	false,
	TEXT("Run dynamic wind on async compute, if supported."),
	ECVF_RenderThreadSafe | ECVF_Default
);

TAutoConsoleVariable<int32> CVarDynamicWindMode(
	TEXT("DynamicWind.Mode"),
	1,
	TEXT("0 = parametric (legacy stylized cardinal animation, no force-based simulation)\n")
	TEXT("1 = force-based wind (drag + integrator, supports per-instance forces)"),
	ECVF_RenderThreadSafe | ECVF_Default
);

///////////////////////////////////////////////////////////////////////////////

static const FConsoleVariableDelegate GDynamicWindPhysicsCVarChanged =
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
	{
		FGlobalComponentRecreateRenderStateContext Context;
	});

TAutoConsoleVariable<float> CVarDynamicWindTrunkDragCoefficient(
	TEXT("DynamicWind.Trunk.DragCoefficient"),
	0.9f,
	TEXT("Aerodynamic drag coefficient for trunk bones (dimensionless). ")
	TEXT("Higher = trunk catches wind more efficiently."),
	GDynamicWindPhysicsCVarChanged,
	ECVF_RenderThreadSafe | ECVF_Default
);

TAutoConsoleVariable<float> CVarDynamicWindBranchDragCoefficient(
	TEXT("DynamicWind.Branch.DragCoefficient"),
	1.2f,
	TEXT("Aerodynamic drag coefficient for branch bones (dimensionless). ")
	TEXT("Higher = branch catches wind more efficiently (broader leaves, denser foliage)."),
	GDynamicWindPhysicsCVarChanged,
	ECVF_RenderThreadSafe | ECVF_Default
);

TAutoConsoleVariable<float> CVarDynamicWindMinSheddingHz(
	TEXT("DynamicWind.MinSheddingHz"),
	0.5f,
	TEXT("Lower clamp on Strouhal vortex shedding frequency (Hz). Prevents very large diameters ")
	TEXT("or low wind speeds from producing sub-second oscillations that look like static drift."),
	ECVF_Default);

TAutoConsoleVariable<float> CVarDynamicWindMaxSheddingHz(
	TEXT("DynamicWind.MaxSheddingHz"),
	12.0f,
	TEXT("Hard ceiling on Strouhal vortex shedding frequency (Hz). Above this the integrator ")
	TEXT("can't visually resolve oscillation at 30/60 fps simulation rates; values near the cap alias or buzz."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarDynamicWindSheddingScale(
	TEXT("DynamicWind.Default.SheddingScale"),
	1.0f,
	TEXT("Global multiplier applied to per-bone SheddingCoefficient at upload time. Lets designers ")
	TEXT("tune lateral oscillation strength interactively without re-baking mesh data. Changes invalidate ")
	TEXT("render state and re-derive bone data on next frame."),
	GDynamicWindPhysicsCVarChanged,
	ECVF_RenderThreadSafe | ECVF_Default);

#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<int32> CVarDynamicWindLogBoneDerivation(
	TEXT("DynamicWind.LogBoneDerivation"),
	0,
	TEXT("Dump per-bone derived physics values to <ProjectSavedDir>/DynamicWind/<AssetName>.json at registration. ")
	TEXT("Set to 1 then re-trigger registration (e.g. modify a physics CVar) to refresh the dump."),
	ECVF_Default);
#endif

///////////////////////////////////////////////////////////////////////////////

constexpr uint32 INVALID_BONE_OFFSET = ~uint32(0);

bool IsValidBoneOffset(const uint32 BoneOffset)
{
	return BoneOffset != INVALID_BONE_OFFSET;
}

uint32 DynamicWindBucketFromYaw(const float YawRadians)
{
	constexpr float TwoPi = 2.0f * UE_PI;
	constexpr float SliceAngle = TwoPi / float(DYNAMIC_WIND_DIRECTIONALITY_SLICES);
	const float Wrapped = FMath::Fmod(YawRadians + TwoPi, TwoPi);
	return uint32(Wrapped / SliceAngle + 0.5f) % DYNAMIC_WIND_DIRECTIONALITY_SLICES;
}

bool IsDynamicWindOnAsyncCompute()
{
	return GSupportsEfficientAsyncCompute && CVarDynamicWindPreferAsyncCompute.GetValueOnAnyThread();
}

}

static void DynamicWindModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment, uint32 BonesPerGroup)
{
	OutEnvironment.CompilerFlags.Add(CFLAG_WarningsAsErrors);
	OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
	OutEnvironment.CompilerFlags.Add(CFLAG_AllowTypedUAVLoads);
	OutEnvironment.SetDefine(TEXT("BONES_PER_GROUP"), BonesPerGroup);
}

class FDynamicWindConcatenateScatterCS : public FGlobalShader
{
public:
	static constexpr uint32 BonesPerGroup = 64u;

private:
	DECLARE_GLOBAL_SHADER(FDynamicWindConcatenateScatterCS);
	SHADER_USE_PARAMETER_STRUCT(FDynamicWindConcatenateScatterCS, FGlobalShader);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return true;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		DynamicWindModifyCompilationEnvironment(Parameters, OutEnvironment, BonesPerGroup);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<UE::HLSL::FDynamicWindSkeletonData>, SkeletonBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<UE::HLSL::FDynamicWindLeafBlockHeader>, LeafHeaderBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, BoneDataBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, LeafBonePathBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<UE::HLSL::FDynamicWindIntegrateOutput>, LocalRotationBufferSRV)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<UE::HLSL::FDynamicWindBendState>, BendStateBufferSRV)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<UE::HLSL::FDynamicWindWorldState>, WorldStateBufferUAV)
		SHADER_PARAMETER_RDG_COMPRESSED_BONE_TRANSFORM_UAV(TransformBuffer)
		SHADER_PARAMETER(uint32, WindMode)
		SHADER_PARAMETER(float, MinSheddingHz)
		SHADER_PARAMETER(float, MaxSheddingHz)
		SHADER_PARAMETER(float, DeltaTime)
		SHADER_PARAMETER(uint32, bIsFirstFrameAfterClear)
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FDynamicWindConcatenateScatterCS, "/Plugin/DynamicWind/DynamicWindEval.usf", "ConcatenateScatterCS", SF_Compute);

class FDynamicWindIntegrateCS : public FGlobalShader
{
public:
	static constexpr uint32 BonesPerGroup = 64u;

private:
	DECLARE_GLOBAL_SHADER(FDynamicWindIntegrateCS);
	SHADER_USE_PARAMETER_STRUCT(FDynamicWindIntegrateCS, FGlobalShader);

	class FUseSinFunctionDim : SHADER_PERMUTATION_BOOL("USE_SIN_WIND");
	using FPermutationDomain = TShaderPermutationDomain<FUseSinFunctionDim>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return true;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		DynamicWindModifyCompilationEnvironment(Parameters, OutEnvironment, BonesPerGroup);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<UE::HLSL::FDynamicWindSkeletonData>, SkeletonBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<UE::HLSL::FDynamicWindIntegrateBlockHeader>, IntegrateHeaderBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, BoneDataBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<UE::HLSL::FDynamicWindForce>, ForceBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<UE::HLSL::FDynamicWindPushCapsule>, PushCapsuleBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<UE::HLSL::FDynamicWindBendState>, BendStateBufferUAV)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<UE::HLSL::FDynamicWindWorldState>, WorldStateBufferSRV)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<UE::HLSL::FDynamicWindIntegrateOutput>, LocalRotationBufferUAV)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float4>, WindTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, WindSampler)
		SHADER_PARAMETER(float, Time)
		SHADER_PARAMETER(float, DeltaTime)
		SHADER_PARAMETER(float, WindSpeed)
		SHADER_PARAMETER(float, WindAmplitude)
		SHADER_PARAMETER(float, MinSheddingHz)
		SHADER_PARAMETER(float, MaxSheddingHz)
		SHADER_PARAMETER(FVector3f, WindDirection)
		SHADER_PARAMETER(FVector4f, Debug)
		SHADER_PARAMETER(uint32, bIsFirstFrameAfterClear)
		SHADER_PARAMETER(uint32, WindMode)
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FDynamicWindIntegrateCS, "/Plugin/DynamicWind/DynamicWindEval.usf", "IntegrateCS", SF_Compute);

TMap<const FScene*, FDynamicWindTransformProvider*> FDynamicWindTransformProvider::SceneProviderMap;

FDynamicWindTransformProvider* FDynamicWindTransformProvider::FindForScene(const FSceneInterface* InScene)
{
	if (const FScene* RenderScene = InScene ? InScene->GetRenderScene() : nullptr)
	{
		if (auto* Found = SceneProviderMap.Find(RenderScene))
		{
			return *Found;
		}
	}
	return nullptr;
}

FDynamicWindTransformProvider::FDynamicWindTransformProvider(FScene& InScene)
: Scene(InScene)
, BoneDataBuffer(1, TEXT("DynamicWind.BoneDataBuffer"))
, LeafPathBuffer(1, TEXT("DynamicWind.LeafBonePathBuffer"))
{}

FDynamicWindTransformProvider::~FDynamicWindTransformProvider()
{	
	check(!bIsRegistered);
}

bool FDynamicWindTransformProvider::Register()
{
	check(!bIsRegistered);

	if (auto TransformProvider = Scene.GetExtensionPtr<FSkinningTransformProvider>())
	{
		// Register GPU dynamic wind transform provider
		TransformProvider->RegisterProvider(
			GDynamicWindTransformProviderId,
			FSkinningTransformProvider::FOnProvideTransforms::CreateRaw(this, &FDynamicWindTransformProvider::ProvideTransforms),
			true /* Use skeleton batching */
		);

		SceneProviderMap.Add(&Scene, this);

		bIsRegistered = true;
		return true;
	}

	return false;
}

bool FDynamicWindTransformProvider::Unregister()
{
	if (bIsRegistered)
	{
		if (auto TransformProvider = Scene.GetExtensionPtr<FSkinningTransformProvider>())
		{
			TransformProvider->UnregisterProvider(DynamicWindTransformProviderId);
		}

		SceneProviderMap.Remove(&Scene);

		bIsRegistered = false;
		return true;
	}

	return false;
}

void FDynamicWindTransformProvider::BuildLeafBonePathData(
	const FReferenceSkeleton& RefSkeleton,
	const FSkeletalMeshUnifiedBoneIndices* UnifiedIndices,  // null = identity (skeleton index == unified index)
	TArray<uint32>& OutPackedData,
	uint32& OutNumLeafBones)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(BuildLeafBonePathData);
	const int32 NumSkeletonBones = RefSkeleton.GetNum();

	// Derive skeleton-parent and skeleton→unified arrays inline; no caller setup.
	TArray<uint32> SkeletonParentBoneIndices;
	SkeletonParentBoneIndices.SetNumUninitialized(NumSkeletonBones);
	TArray<int32> SkeletonToUnifiedIndex;
	SkeletonToUnifiedIndex.SetNumUninitialized(NumSkeletonBones);
	for (int32 BoneIdx = 0; BoneIdx < NumSkeletonBones; ++BoneIdx)
	{
		const int32 Parent = RefSkeleton.GetParentIndex(BoneIdx);
		SkeletonParentBoneIndices[BoneIdx] = (Parent == INDEX_NONE) ? DYNAMIC_WIND_INVALID_BONE_INDEX : uint32(Parent);
		SkeletonToUnifiedIndex[BoneIdx]    = UnifiedIndices ? UnifiedIndices->GetSkeletonToUnifiedIndex(BoneIdx) : BoneIdx;
	}

	struct FBoneInfo
	{
		uint16 bIsLeaf  : 1 = 1;
		uint16 bIsOwned : 1 = 0;
	};

	TArray<FBoneInfo> BoneInfos;
	BoneInfos.SetNum(NumSkeletonBones);
	uint32 NumLeafBones = uint32(NumSkeletonBones);

	// Mark non-leaf bones (those with at least one child).
	for (int32 i = 1; i < NumSkeletonBones; ++i)
	{
		const uint32 Parent = SkeletonParentBoneIndices[i];
		if (Parent != DYNAMIC_WIND_INVALID_BONE_INDEX && BoneInfos[Parent].bIsLeaf)
		{
			BoneInfos[Parent].bIsLeaf = 0;
			NumLeafBones--;
		}
	}

	OutNumLeafBones = NumLeafBones;

	// Layout: [OffsetTable: NumLeafBones × uint32][PathHeader + Nodes ... per leaf]
	// OffsetTable[i] is a uint32-index (into this same array) where leaf i's header begins.
	OutPackedData.Reserve(NumLeafBones + NumLeafBones + NumSkeletonBones);
	OutPackedData.SetNum(NumLeafBones); // pre-allocate offset table

	uint32 LeafIndex      = 0;
	uint32 PathWriteIndex = NumLeafBones;

	TArray<uint32, TInlineAllocator<64>> PathStack;

	auto LookupUnified = [&](uint32 SkeletonBoneIdx) -> uint32
	{
		const int32 U = SkeletonToUnifiedIndex[SkeletonBoneIdx];
		return (U == INDEX_NONE) ? DYNAMIC_WIND_INVALID_UNIFIED_BONE_INDEX : uint32(U);
	};

	auto PackNode = [](uint32 SkeletonBoneIdx, uint32 UnifiedBoneIdx, bool bIsLeaf, bool bIsOwned) -> uint32
	{
		UE::HLSL::FDynamicWindLeafPathNode Node{};
		Node.SkeletonBoneIndex = SkeletonBoneIdx & 0x7FFFu;
		Node.UnifiedBoneIndex  = UnifiedBoneIdx  & 0x7FFFu;
		Node.bIsLeaf           = bIsLeaf  ? 1u : 0u;
		Node.bIsOwned          = bIsOwned ? 1u : 0u;
		return *reinterpret_cast<const uint32*>(&Node);
	};

	auto PackHeader = [](uint32 PathDepth, uint32 RootUnifiedBoneIdx, bool bIsRootOwned) -> uint32
	{
		UE::HLSL::FDynamicWindLeafPathHeader Header{};
		Header.PathDepth            = PathDepth & 0xFFFFu;
		Header.RootUnifiedBoneIndex = RootUnifiedBoneIdx & 0x7FFFu;
		Header.bIsRootOwned         = bIsRootOwned ? 1u : 0u;
		return *reinterpret_cast<const uint32*>(&Header);
	};

	for (int32 BoneIndex = 0; BoneIndex < NumSkeletonBones; ++BoneIndex)
	{
		if (!BoneInfos[BoneIndex].bIsLeaf)
		{
			continue;
		}

		OutPackedData[LeafIndex] = PathWriteIndex;

		// Collect ancestor chain leaf → root (excluding root, which lives in the header).
		PathStack.Reset();
		{
			uint32 Cur = uint32(BoneIndex);
			while (Cur > 0u && Cur != DYNAMIC_WIND_INVALID_BONE_INDEX)
			{
				PathStack.Add(Cur);
				Cur = SkeletonParentBoneIndices[Cur];
			}
		}
		const uint32 Depth = uint32(PathStack.Num());

		// Root ownership: first leaf to visit it claims it.
		const bool bIsRootOwned = (BoneInfos[0].bIsOwned == 0);
		BoneInfos[0].bIsOwned   = 1;

		OutPackedData.Add(PackHeader(Depth, LookupUnified(0u), bIsRootOwned));
		PathWriteIndex++;

		// Write path nodes in root → leaf order (PathStack is leaf → root, iterate reversed).
		for (int32 NodeIdx = PathStack.Num() - 1; NodeIdx >= 0; --NodeIdx)
		{
			const uint32 Bone = PathStack[NodeIdx];
			FBoneInfo& Info   = BoneInfos[Bone];

			const bool bOwned = (Info.bIsOwned == 0);
			Info.bIsOwned     = 1;

			const bool bIsLeaf = (NodeIdx == 0);
			OutPackedData.Add(PackNode(Bone, LookupUnified(Bone), bIsLeaf, bOwned));
			PathWriteIndex++;
		}

		LeafIndex++;
	}

	check(LeafIndex == NumLeafBones);
}

void FDynamicWindTransformProvider::RegisterProxy(const FSkinningSceneExtensionProxy* ExtensionProxy, const UDynamicWindSkeletalData* InSkeletalData)
{
	if (!bIsRegistered)
	{
		UE_LOGF(LogDynamicWind, Verbose, "Trying to register proxy (SkinnedAsset=%ls), when the provider is not registered.", *GetNameSafe(ExtensionProxy->GetSkinnedAsset()));
		return;
	}

	const USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(ExtensionProxy->GetSkinnedAsset());
	if (SkeletalMesh == nullptr)
	{
		return;
	}

	const USkeleton* Skeleton = SkeletalMesh->GetSkeleton();
	const FReferenceSkeleton& RefSkeleton = Skeleton->GetReferenceSkeleton();

	const UDynamicWindSkeletalData* Data = InSkeletalData;
	if (Data == nullptr)
	{
		// No user data, don't register the skeleton. The wind simulation CS will provide identity
		return;
	}

	const uint64 UserDataHash = Data->GetSkeletalDataHash();

	// Bone data and the simulation chain stay in skeleton space; the unified map is
	// consulted only when emitting writes. Nanite-only proxies may register without a
	// unified map — see CreateRenderProxy for the gating logic.
	const FSkeletalMeshRenderData* RenderData = SkeletalMesh->GetResourceForRendering();
	const TConstArrayView<FBoneIndexType> UnifiedToSkeleton = RenderData && RenderData->HasUnifiedBoneMap()
		? RenderData->GetUnifiedBoneMap()
		: TConstArrayView<FBoneIndexType>{};
	const FSkeletalMeshUnifiedBoneIndices UnifiedIndices(UnifiedToSkeleton);
	const FSkeletalMeshUnifiedBoneIndices* UnifiedIndicesPtr = UnifiedToSkeleton.IsEmpty() ? nullptr : &UnifiedIndices;
	const uint32 NumBonesInSkeleton = uint32(RefSkeleton.GetNum());

	const FAssetKey AssetKey{ SkeletalMesh->GetUniqueID() };
	FAssetEntry& SkeletonEntry = AssetLookup.FindOrAdd(AssetKey);

	++SkeletonEntry.ReferenceCount;
	if (SkeletonEntry.ReferenceCount == 1)
	{
		SkeletonEntry.Data.BoneDataOffset = BoneDataAllocator.Allocate(NumBonesInSkeleton);
		SkeletonEntry.NumBones = NumBonesInSkeleton;
	#if DYNAMIC_WIND_DEBUG_SKELETON_NAMES
		SkeletonEntry.SkeletonName = Skeleton->GetFName();
	#endif

		TArray<uint32> PackedPathData;
		BuildLeafBonePathData(RefSkeleton, UnifiedIndicesPtr, PackedPathData, SkeletonEntry.NumLeafBones);

		SkeletonEntry.PathBufferSize = uint32(PackedPathData.Num());
		SkeletonEntry.PathBufferSlot = LeafPathAllocator.Allocate(SkeletonEntry.PathBufferSize);

		SkeletonEntry.Data.LeafBonePathBufferOffset = SkeletonEntry.PathBufferSlot * sizeof(uint32);
		SkeletonEntry.Data.NumLeafBones             = SkeletonEntry.NumLeafBones;
		SkeletonEntry.Data.NumBones                  = NumBonesInSkeleton;

		// Allocate per-asset cardinal sim state: 8 directionality slices × NumBones.
		// Tracks promoted from cardinal seed their first-frame state from this region.
		SkeletonEntry.CardinalStateCount = DYNAMIC_WIND_DIRECTIONALITY_SLICES * NumBonesInSkeleton;
		SkeletonEntry.CardinalStateBase  = BoneStateAllocator.Allocate(SkeletonEntry.CardinalStateCount);
		SkeletonEntry.Data.CardinalStateBase = SkeletonEntry.CardinalStateBase;

		if (!LeafPathUploader.IsValid())
		{
			LeafPathUploader = MakeUnique<FLeafPathUploader>();
		}

		TArrayView<uint32> Dst = LeafPathUploader->AddMultiple_GetRef(SkeletonEntry.PathBufferSlot, SkeletonEntry.PathBufferSize);
		FMemory::Memcpy(Dst.GetData(), PackedPathData.GetData(), SkeletonEntry.PathBufferSize * sizeof(uint32));
	}
	else
	{
		check(SkeletonEntry.Data.BoneDataOffset != INDEX_NONE);
		check(SkeletonEntry.NumBones == NumBonesInSkeleton);
	}

	if (SkeletonEntry.ReferenceCount == 1 || SkeletonEntry.UserDataHash != UserDataHash)
	{
		const FBoxSphereBounds Bounds = SkeletalMesh->GetBounds();

		SkeletonEntry.UserDataHash = UserDataHash;
		SkeletonEntry.Data.PackedSimGroupAndGroundCover = 0;
		SetMaxSimulationGroupIndex(SkeletonEntry.Data, uint32(FMath::Max(Data->SimulationGroups.Num() - 1, 0)));
		SetIsGroundCover(SkeletonEntry.Data, Data->bIsGroundCover ? 1u : 0u);
		SkeletonEntry.Data.SkeletonHeight  = Bounds.BoxExtent.Z + Bounds.Origin.Z;
		SkeletonEntry.AssetSphereRadius    = float(Bounds.SphereRadius);
		SkeletonEntry.Data.GustAttenuation = Data->GustAttenuation;

		WriteBoneDataForSkeleton(SkeletonEntry, Data, RefSkeleton, NumBonesInSkeleton);
	}
}

void FDynamicWindTransformProvider::WriteBoneDataForSkeleton(
	FAssetEntry& SkeletonEntry,
	const UDynamicWindSkeletalData* Data,
	const FReferenceSkeleton& RefSkeleton,
	uint32 NumBonesInSkeleton)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WriteBoneDataForSkeleton);

	if (!BoneDataUploader.IsValid())
	{
		BoneDataUploader = MakeUnique<FBoneDataUploader>();
	}

#if !UE_BUILD_SHIPPING
	const bool bDumpJson = CVarDynamicWindLogBoneDerivation.GetValueOnAnyThread() != 0;
	TArray<TSharedPtr<FJsonValue>> BoneJsonArray;
	if (bDumpJson)
	{
		BoneJsonArray.Reserve(NumBonesInSkeleton);
	}
#endif

	// Drag coefficients stay global for now; everything else (frequencies, settling times,
	// max bend, inertia scale, length-frequency variation) is resolved per-bone via
	// FDynamicWindBonePhysicsParameters in ResolveBonePhysicsParameters.
	const float TrunkDragCoefficient   = CVarDynamicWindTrunkDragCoefficient.GetValueOnAnyThread();
	const float BranchDragCoefficient  = CVarDynamicWindBranchDragCoefficient.GetValueOnAnyThread();
	const float SheddingScale          = CVarDynamicWindSheddingScale.GetValueOnAnyThread();

	const float SkeletonHeight         = SkeletonEntry.Data.SkeletonHeight;

	TArrayView<FDynamicWindBoneData> BoneData = BoneDataUploader->AddMultiple_GetRef(SkeletonEntry.Data.BoneDataOffset, NumBonesInSkeleton);

	for (uint32 BoneIndex = 0; BoneIndex < NumBonesInSkeleton; ++BoneIndex)
	{
		const int32 ParentBoneIndex = RefSkeleton.GetParentIndex(int32(BoneIndex));
		const uint32 PackedParent   = (ParentBoneIndex == INDEX_NONE) ? DYNAMIC_WIND_INVALID_BONE_INDEX : uint32(ParentBoneIndex);

		const FTransform AbsoluteTransform = RefSkeleton.GetBoneAbsoluteTransform(int32(BoneIndex));
		const FQuat AbsoluteRotation       = AbsoluteTransform.GetRotation();
		const FVector3f BindPosePosition   = FVector3f(AbsoluteTransform.GetLocation());
		const FVector4f BindPoseRotation   = FVector4f(
			AbsoluteRotation.X,
			AbsoluteRotation.Y,
			AbsoluteRotation.Z,
			AbsoluteRotation.W
		);

		const bool bIsTrunkBone = Data->IsTrunkBone(int32(BoneIndex));

		// Bone length in meters (clamped to 1cm minimum).
		const FVector3f ParentBindPos = (ParentBoneIndex != INDEX_NONE)
			? FVector3f(RefSkeleton.GetBoneAbsoluteTransform(ParentBoneIndex).GetLocation())
			: FVector3f::ZeroVector;
		const FVector3f Offset       = BindPosePosition - ParentBindPos;
		const float BoneLengthCm     = static_cast<float>(Offset.Size());
		const float L_m              = FMath::Max(BoneLengthCm * 0.01f, 0.01f);

		// Trunk uses tree height ratio (Z / SkeletonHeight); branches use chain ratio
		// (IndexInBoneChain / NumBones-1) so the Base/Tip taper goes from chain anchor to tip.
		const float TaperRatio = bIsTrunkBone
			? ((SkeletonHeight > 0.0f) ? FMath::Clamp(BindPosePosition.Z / SkeletonHeight, 0.0f, 1.0f) : 0.0f)
			: Data->GetBoneChainRatio(int32(BoneIndex));

		const FDynamicWindBonePhysicsParameters Params = Data->ResolveBonePhysicsParameters(int32(BoneIndex), TaperRatio);

		// Frequency scales with sqrt(reference / asset_height) so larger trees oscillate slower
		// at the same authored value. Branches don't scale globally, but a length-driven variation
		// per branch lets shorter twigs flutter faster.
		float TargetFreqHz = Params.Frequency;
		if (!bIsTrunkBone && Params.LengthFrequencyVariation > 0.0f && L_m > 0.0f)
		{
			constexpr float ReferenceBranchLength_m = 0.3f;
			TargetFreqHz *= FMath::Pow(ReferenceBranchLength_m / L_m, Params.LengthFrequencyVariation);
		}

		float Damping = (Params.SettlingTime > 1e-3f && TargetFreqHz > 1e-3f)
			? (3.0f / (2.0f * UE_PI * TargetFreqHz * Params.SettlingTime))
			: 0.5f;
		const float MaxBend   = Params.MaxBend;
		const float DragCoeff = bIsTrunkBone ? TrunkDragCoefficient : BranchDragCoefficient;

		// Baked mesh data is required. If missing, the asset's bake hasn't completed yet —
		// emit zero-stiffness, zero-drag values so the bone holds its bind pose without forces.
		if (Data->MeshBoneData.Num() != int32(NumBonesInSkeleton))
		{
			FDynamicWindBoneData& Out = BoneData[BoneIndex];
			Out = FDynamicWindBoneData{};  // zero-init
			Out.BindPosePosition = BindPosePosition;
			SetBoneBindPoseRotation(Out, BindPoseRotation);
			SetBoneParentIndex(Out, PackedParent);
			SetBoneIsTrunkBone(Out, bIsTrunkBone ? 1u : 0u);
			SetBoneSimulationGroupIndex(Out, Data->GetBoneSimulationGroupIndex(int32(BoneIndex)));
			SetBoneInfluence(Out, Data->GetBoneInfluence(int32(BoneIndex)));
			SetBoneChainLength(Out, Data->GetBoneChainLength(int32(BoneIndex)));
			continue;
		}

		const FDynamicWindMeshBoneData& MeshBone = Data->MeshBoneData[BoneIndex];

		float DragArea;
		FVector3f CenterOfPressureOffset;
		float LocalInertia;

		if (bIsTrunkBone)
		{
			DragArea               = MeshBone.IncrementalDragArea;
			CenterOfPressureOffset = MeshBone.IncrementalCenterOfPressureOffset;
			LocalInertia           = MeshBone.IncrementalInertiaAboutJoint;
		}
		else
		{
			// Branch: self-only, parallel-axis-shifted to the parent joint.
			const FVector3f ParentBindPos_cm = (ParentBoneIndex != INDEX_NONE)
				? FVector3f(RefSkeleton.GetBoneAbsoluteTransform(ParentBoneIndex).GetLocation())
				: FVector3f::ZeroVector;
			const FVector3f LocalCOM_cm = BindPosePosition + MeshBone.CenterOfMassOffset;
			const float LocalDistSqJoint_m = FVector3f::DistSquared(LocalCOM_cm, ParentBindPos_cm) * 0.0001f;
			LocalInertia = MeshBone.InertiaAboutCenterOfMass + MeshBone.Mass * LocalDistSqJoint_m;

			DragArea               = MeshBone.DragArea;
			CenterOfPressureOffset = MeshBone.CenterOfPressureOffset;
		}

		// Single-DOF rigid-body inertia underestimates the effective inertia for a continuous
		// beam's bending mode (see DynamicWind.{Trunk,Branch}.InertiaScale). Apply that modal
		// correction here so it flows through stiffness, damping, and impulse response consistently.
		const float ModalScale = Params.InertiaScale;
		const float Inertia    = ModalScale * LocalInertia;
		const float InvInertia = 1.0f / FMath::Max(Inertia, 1.0e-8f);

		// Stiffness derived from target frequency: k = (2πf)² · I.
		// Lets designers author trunk and branch frequencies directly; system computes
		// matching stiffness from each bone's actual inertia.
		const float Omega    = 2.0f * UE_PI * TargetFreqHz;
		const float Stiffness = Omega * Omega * Inertia;

		// Damping CVar is authored as damping ratio (ζ, dimensionless).
		// Convert to coefficient c = 2·ζ·√(k·I).
		Damping = 2.0f * Damping * FMath::Sqrt(FMath::Max(Stiffness * Inertia, 1.0e-8f));

		FDynamicWindBoneData& Out = BoneData[BoneIndex];
		Out = FDynamicWindBoneData{};
		Out.BindPosePosition = BindPosePosition;
		Out.Stiffness  = Stiffness;
		Out.Damping    = Damping;
		Out.InvInertia = InvInertia;
		Out.DragArea   = DragArea;
		SetBoneBindPoseRotation(Out, BindPoseRotation);
		SetBoneInfluence(Out, Data->GetBoneInfluence(int32(BoneIndex)));
		SetBoneDragCoeff(Out, DragCoeff);
		SetBoneMaxBendAngle(Out, MaxBend);
		SetBoneSheddingCoefficient(Out, MeshBone.SheddingCoefficient * SheddingScale);
		SetBoneChainLength(Out, Data->GetBoneChainLength(int32(BoneIndex)));
		SetBoneSheddingFrequencyScale(Out, Params.SheddingFrequencyScale);
		SetBoneCenterOfPressureOffset(Out, CenterOfPressureOffset);
		SetBoneParentIndex(Out, PackedParent);
		SetBoneIsTrunkBone(Out, bIsTrunkBone ? 1u : 0u);
		SetBoneSimulationGroupIndex(Out, Data->GetBoneSimulationGroupIndex(int32(BoneIndex)));

#if !UE_BUILD_SHIPPING
		if (bDumpJson)
		{
			BoneJsonDump::FBoneRecord Record;
			Record.BoneIndex              = int32(BoneIndex);
			Record.BoneName               = RefSkeleton.IsValidIndex(int32(BoneIndex))
				? RefSkeleton.GetBoneName(int32(BoneIndex)) : NAME_None;
			Record.ParentIndex            = ParentBoneIndex;
			Record.bIsTrunkBone           = bIsTrunkBone;
			Record.BindPosePosition       = BindPosePosition;
			Record.BindPoseRotation       = BindPoseRotation;
			Record.MassKg                 = MeshBone.Mass;
			Record.InertiaKgM2            = (InvInertia > 0.0f) ? (1.0f / InvInertia) : 0.0f;
			Record.DragArea               = DragArea;
			Record.DragCoeff              = DragCoeff;
			Record.Stiffness              = Stiffness;
			Record.Damping                = Damping;
			Record.FrequencyHz            = (Record.InertiaKgM2 > 0.0f)
				? (FMath::Sqrt(Stiffness / Record.InertiaKgM2) / (2.0f * UE_PI)) : 0.0f;
			Record.DampingRatio           = (Record.InertiaKgM2 > 0.0f && Stiffness > 0.0f)
				? (Damping / (2.0f * FMath::Sqrt(FMath::Max(Stiffness * Record.InertiaKgM2, 1.0e-8f))))
				: 0.0f;
			Record.MaxBendRad             = MaxBend;
			Record.SheddingCoefficient    = MeshBone.SheddingCoefficient * SheddingScale;
			Record.SheddingFrequencyScale = Params.SheddingFrequencyScale;
			Record.MeshBone               = &MeshBone;

			BoneJsonArray.Add(MakeShared<FJsonValueObject>(BoneJsonDump::BuildBoneObject(Record)));
		}
#endif
	}

#if !UE_BUILD_SHIPPING
	if (bDumpJson)
	{
		const USkeletalMesh* OuterMesh = Data ? Cast<USkeletalMesh>(Data->GetOuter()) : nullptr;
		const FString MeshName = OuterMesh ? OuterMesh->GetName() : TEXT("UnknownMesh");
		BoneJsonDump::WriteToFile(MeshName, NumBonesInSkeleton, SkeletonEntry.Data.SkeletonHeight, BoneJsonArray);
	}
#endif
}

void FDynamicWindTransformProvider::UnregisterProxy(const FSkinningSceneExtensionProxy* ExtensionProxy)
{
	if (!bIsRegistered)
	{
		UE_LOGF(LogDynamicWind, Verbose, "Trying to unregister proxy (SkinnedAsset=%ls), when the provider is not registered.", *GetNameSafe(ExtensionProxy->GetSkinnedAsset()));
		return;
	}

	const USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(ExtensionProxy->GetSkinnedAsset());
	if (SkeletalMesh == nullptr)
	{
		return;
	}

	const FAssetKey AssetKey{ SkeletalMesh->GetUniqueID() };
	FAssetEntry* SkeletonEntry = AssetLookup.Find(AssetKey);
	if (!SkeletonEntry)
	{
		return;
	}

	--SkeletonEntry->ReferenceCount;
	if (SkeletonEntry->ReferenceCount == 0)
	{
		// Last proxy out, remove the whole entry
		BoneDataAllocator.Free(SkeletonEntry->Data.BoneDataOffset, SkeletonEntry->NumBones);
		LeafPathAllocator.Free(SkeletonEntry->PathBufferSlot, SkeletonEntry->PathBufferSize);
		if (SkeletonEntry->CardinalStateBase != ~uint32(0) && SkeletonEntry->CardinalStateCount > 0)
		{
			BoneStateAllocator.Free(SkeletonEntry->CardinalStateBase, SkeletonEntry->CardinalStateCount);
		}
		AssetLookup.Remove(AssetKey);
	}
}

int32 FDynamicWindTransformProvider::UpdateParameters(const FDynamicWindParameters& Parameters)
{
	WindParameters = Parameters;
	return INDEX_NONE;
}

void FDynamicWindTransformProvider::SetForces(TArray<FDynamicWindForce>&& InForces)
{
	check(IsInRenderingThread());
	Forces = MoveTemp(InForces);
}

void FDynamicWindTransformProvider::SetPushCapsules(TArray<FDynamicWindPushCapsule>&& InCapsules)
{
	check(IsInRenderingThread());
	PushCapsules = MoveTemp(InCapsules);
}

float FDynamicWindTransformProvider::GetBlendedWindAmplitude() const
{
	return BlendedWindAmplitude;
}

void FDynamicWindTransformProvider::RegisterDataInstanceRenderData(uint32 DataInstanceUniqueId, FDynamicWindRenderData* RenderData)
{
	check(IsInRenderingThread());
	if (!RenderData)
	{
		return;
	}

	FInstanceData& Entry = InstanceDatas.FindOrAdd(DataInstanceUniqueId);
	if (Entry.RefCount == 0)
	{
		Entry.RenderData = RenderData;
		Entry.NumBonesPerTrack = RenderData->NumBones;

		// First registration after the entry was empty (initial setup or after a
		// recreate-render-state cycle). Mark every currently-active track as newly-
		// activated so the next dispatch re-allocates state-buffer span offsets for
		// each — the previous Unregister freed them.
		RenderData->TrackPool.EnumerateActiveTracks([RenderData](int32 PoolIdx)
		{
			RenderData->ActivateTrackRequests.Add(PoolIdx);
		});
	}
	else
	{
		// Same DataInstance, additional ISKM proxy. Pointer should match.
		check(Entry.RenderData == RenderData);
	}
	++Entry.RefCount;
}

void FDynamicWindTransformProvider::UnregisterDataInstanceRenderData(uint32 DataInstanceUniqueId)
{
	check(IsInRenderingThread());

	FInstanceData* Entry = InstanceDatas.Find(DataInstanceUniqueId);
	if (!Entry)
	{
		return;
	}

	check(Entry->RefCount > 0);
	--Entry->RefCount;
	if (Entry->RefCount > 0)
	{
		// Other proxies still using this DataInstance — keep the entry alive.
		return;
	}

	// Last proxy out: free per-track bone-state span allocations owned by this DataInstance.
	if (Entry->NumBonesPerTrack > 0)
	{
		for (uint32 Offset : Entry->TrackStateOffsets)
		{
			if (Offset != DynamicWindInvalidStateOffset)
			{
				BoneStateAllocator.Free(Offset, Entry->NumBonesPerTrack);
			}
		}
	}

	InstanceDatas.Remove(DataInstanceUniqueId);
}

void FDynamicWindTransformProvider::ProvideTransforms(FSkinningTransformProvider::FProviderContext& Context)
{
	const bool bHasAlreadySimulatedThisFrame = LastSimulatedFrameNumber == Scene.GetFrameNumber();

	// There are multiple broadcasts from SkinningSceneExtension, for primary view as well virtual texture updates.
	// But we need to run the simulation only once.
	if (bHasAlreadySimulatedThisFrame || AssetLookup.Num() == 0)
	{
		return;
	}

	const uint32 BonesPerGroup = FDynamicWindConcatenateScatterCS::BonesPerGroup;

	uint32 CardinalBlockCount  = 0;
	uint32 FullBlockCount      = 0;
	uint32 IntegrateBlockCount = 0;
	uint32 LocalRotationCount  = 0;
	for (const FSkinningTransformProvider::FProviderIndirection Indirection : Context.Indirections)
	{
		const FSkeletonBatch& SkeletonBatch = Context.SkeletonBatches[Indirection.Index];

		const FAssetEntry* Entry = FindAssetEntry(SkeletonBatch.BatchKey.GetAssetUniqueId());
		if (Entry == nullptr || Entry->NumLeafBones == 0)
		{
			continue;
		}

		const uint32 LeafGroupsPerInstance      = FMath::DivideAndRoundUp(Entry->NumLeafBones, BonesPerGroup);
		const uint32 IntegrateGroupsPerInstance = FMath::DivideAndRoundUp(Entry->NumBones,     BonesPerGroup);

		CardinalBlockCount  += LeafGroupsPerInstance      * DYNAMIC_WIND_DIRECTIONALITY_SLICES;
		IntegrateBlockCount += IntegrateGroupsPerInstance * DYNAMIC_WIND_DIRECTIONALITY_SLICES;
		LocalRotationCount  += Entry->NumBones            * DYNAMIC_WIND_DIRECTIONALITY_SLICES;

		uint32 NumActiveTracks = 0;
		if (FInstanceData* RenderEntry = InstanceDatas.Find(SkeletonBatch.BatchKey.GetProviderUniqueId()))
		{
			if (RenderEntry->RenderData)
			{
				NumActiveTracks = uint32(RenderEntry->RenderData->TrackPool.GetNumActiveTracks());
			}
		}

		if (NumActiveTracks > 0)
		{
			FullBlockCount      += LeafGroupsPerInstance      * NumActiveTracks;
			IntegrateBlockCount += IntegrateGroupsPerInstance * NumActiveTracks;
			LocalRotationCount  += Entry->NumBones            * NumActiveTracks;
		}
	}

	const uint32 TotalBlockCount = CardinalBlockCount + FullBlockCount;
	if (TotalBlockCount == 0)
	{
		return;
	}

	FRDGBuilder& GraphBuilder = Context.GraphBuilder;

	const int32 SkeletonCount = AssetLookup.Num();
	UE::HLSL::FDynamicWindSkeletonData* SkeletonData = GraphBuilder.AllocPODArray<UE::HLSL::FDynamicWindSkeletonData>(SkeletonCount);
	const uint32 TotalLeafBlockCount = CardinalBlockCount + FullBlockCount;
	UE::HLSL::FDynamicWindLeafBlockHeader* LeafHeaders = TotalLeafBlockCount > 0
		? GraphBuilder.AllocPODArray<UE::HLSL::FDynamicWindLeafBlockHeader>(TotalLeafBlockCount)
		: nullptr;
	UE::HLSL::FDynamicWindIntegrateBlockHeader* IntegrateHeaders = IntegrateBlockCount > 0
		? GraphBuilder.AllocPODArray<UE::HLSL::FDynamicWindIntegrateBlockHeader>(IntegrateBlockCount)
		: nullptr;

	struct FForceRange
	{
		uint32 Offset = 0;
		uint32 Count = 0;
	};

	struct FTrackEmitData
	{
		FForceRange ForceRange;
		FForceRange PushCapsuleRange;
		uint32 StateBase = 0;
		bool bIsNewlyActivated = false;
	};

	TMap<TPair<uint32, int32>, FTrackEmitData, SceneRenderingSetAllocator> TrackEmitData;
	TArray<FDynamicWindForce> AllForces;
	TArray<FDynamicWindPushCapsule> AllPushCapsules;

	const bool bHasForces       = !Forces.IsEmpty();
	const bool bHasPushCapsules = !PushCapsules.IsEmpty();

	uint32 NumActiveTracks  = 0;
	uint32 NumActiveBatches = 0;

	for (auto& [InstanceUniqueId, InstanceData] : InstanceDatas)
	{
		FDynamicWindRenderData* RenderData = InstanceData.RenderData;
		if (!RenderData)
		{
			continue;
		}

		const FAssetEntry* Entry = FindAssetEntry(RenderData->AssetUniqueId);
		if (!Entry || Entry->NumBones == 0)
		{
			continue;
		}

		TArray<uint32>& TrackStateOffsets = InstanceData.TrackStateOffsets;

		// Grow the offset array to cover the pool's current capacity. Reused track
		// indices keep their existing offsets; new slots start unallocated.
		const FDynamicWindTrackPool& Pool = RenderData->TrackPool;
		NumActiveTracks += uint32(Pool.GetNumActiveTracks());
		++NumActiveBatches;

		const int32 PoolNumTracks = Pool.GetNumTracks();
		if (TrackStateOffsets.Num() < PoolNumTracks)
		{
			const int32 OldNum = TrackStateOffsets.Num();
			TrackStateOffsets.SetNumUninitialized(PoolNumTracks);
			for (int32 Index = OldNum; Index < PoolNumTracks; ++Index)
			{
				TrackStateOffsets[Index] = DynamicWindInvalidStateOffset;
			}
		}

		// Free state-buffer span allocations for tracks deactivated since last dispatch.
		for (int32 DeactivatedPoolIdx : RenderData->DeactivateTrackRequests)
		{
			if (TrackStateOffsets.IsValidIndex(DeactivatedPoolIdx) &&
			    TrackStateOffsets[DeactivatedPoolIdx] != DynamicWindInvalidStateOffset)
			{
				BoneStateAllocator.Free(TrackStateOffsets[DeactivatedPoolIdx], Entry->NumBones);
				TrackStateOffsets[DeactivatedPoolIdx] = DynamicWindInvalidStateOffset;
			}
		}
		RenderData->DeactivateTrackRequests.Reset();

		// Allocate stable spans for newly-activated tracks; existing tracks keep theirs.
		for (int32 ActivatedPoolIdx : RenderData->ActivateTrackRequests)
		{
			if (TrackStateOffsets.IsValidIndex(ActivatedPoolIdx) &&
			    TrackStateOffsets[ActivatedPoolIdx] == DynamicWindInvalidStateOffset)
			{
				TrackStateOffsets[ActivatedPoolIdx] = BoneStateAllocator.Allocate(Entry->NumBones);
				TrackEmitData.FindOrAdd(MakeTuple(InstanceUniqueId, ActivatedPoolIdx)).bIsNewlyActivated = true;
			}
		}
		RenderData->ActivateTrackRequests.Reset();

		Pool.EnumerateActiveTracks([&](int32 PoolIdx)
		{
			if (!TrackStateOffsets.IsValidIndex(PoolIdx) ||
			    TrackStateOffsets[PoolIdx] == DynamicWindInvalidStateOffset)
			{
				return;
			}
			FTrackEmitData& Emit = TrackEmitData.FindOrAdd(MakeTuple(InstanceUniqueId, PoolIdx));
			Emit.StateBase = TrackStateOffsets[PoolIdx];

			// Skip the per-track world→instance transform unless we actually have something to pack.
			if (!bHasForces && !bHasPushCapsules)
			{
				return;
			}

			const FDynamicWindTrackPackedData& Track = Pool.GetData(PoolIdx);
			const FTransform3f WorldToInstance = Track.InstanceToWorld.Inverse();
			const float InstanceUniformScale = Track.InstanceToWorld.GetMaximumAxisScale();
			const float InvUniformScale = (InstanceUniformScale > UE_KINDA_SMALL_NUMBER) ? (1.0f / InstanceUniformScale) : 0.0f;

			// World-space sphere cull. The DataInstance's force/capsule lists are the union
			// of all forces affecting any tree using this asset; per-track we keep only
			// those whose bounds overlap this instance's bounds sphere.
			const FVector3f InstanceWorldCenter = Track.InstanceToWorld.GetTranslation();
			const float InstanceWorldRadius     = Entry->AssetSphereRadius * InstanceUniformScale;

			if (bHasForces)
			{
				const uint32 RangeStart = uint32(AllForces.Num());
				for (const FDynamicWindForce& Force : Forces)
				{
					const FVector3f Delta = Force.Origin - InstanceWorldCenter;
					const float CombinedRadius = InstanceWorldRadius + Force.Radius;
					if (Delta.SizeSquared() > CombinedRadius * CombinedRadius)
					{
						continue;
					}

					FDynamicWindForce Local;
					Local.Origin        = WorldToInstance.TransformPosition(Force.Origin);
					Local.Strength      = Force.Strength;
					Local.Radius        = Force.Radius * InvUniformScale;
					Local.FalloffPower  = Force.FalloffPower;
					AllForces.Add(Local);
				}

				FForceRange Range;
				Range.Offset = RangeStart;
				Range.Count  = uint32(AllForces.Num()) - RangeStart;
				if (Range.Count > 0)
				{
					Emit.ForceRange = Range;
				}
			}

			if (bHasPushCapsules)
			{
				const uint32 RangeStart = uint32(AllPushCapsules.Num());
				for (const FDynamicWindPushCapsule& Capsule : PushCapsules)
				{
					// Sphere-vs-capsule cull in world space: point-to-segment distance,
					// sphere-sphere overlap on the squared distance.
					const float DistSq = FMath::PointDistToSegmentSquared(
						FVector(InstanceWorldCenter), FVector(Capsule.A), FVector(Capsule.B));
					const float CombinedRadius = InstanceWorldRadius + Capsule.Radius;
					if (DistSq > CombinedRadius * CombinedRadius)
					{
						continue;
					}

					FDynamicWindPushCapsule Local;
					Local.A                  = WorldToInstance.TransformPosition(Capsule.A);
					Local.B                  = WorldToInstance.TransformPosition(Capsule.B);
					Local.Radius             = Capsule.Radius * InvUniformScale;
					Local.Strength           = Capsule.Strength;
					Local.PenetrationFalloff = Capsule.PenetrationFalloff;
					AllPushCapsules.Add(Local);
				}

				FForceRange Range;
				Range.Offset = RangeStart;
				Range.Count  = uint32(AllPushCapsules.Num()) - RangeStart;
				if (Range.Count > 0)
				{
					Emit.PushCapsuleRange = Range;
				}
			}
		});
	}

	GraphBuilder.AddSetupTask(
		[
			this,
			LeafHeaders,
			IntegrateHeaders,
			SkeletonData,
			Indirections = Context.Indirections,
			SkeletonBatches = Context.SkeletonBatches,
			BonesPerGroup,
			TrackEmitData = MoveTemp(TrackEmitData)
		]
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FDynamicWindTransformProvider::ProvideTransforms);

			TMap<uint32, int32, FDefaultSetAllocator, TDefaultMapHashableKeyFuncs<uint32, int32, false>> AssetIdToHeaderIndex;
			AssetIdToHeaderIndex.Reserve(AssetLookup.Num());
			{
				int32 SkeletonIndex = 0;
				for (const auto& [Key, Entry] : AssetLookup)
				{
					SkeletonData[SkeletonIndex] = Entry.Data;
					AssetIdToHeaderIndex.Add(Key.AssetUniqueId, SkeletonIndex);
					++SkeletonIndex;
				}
			}

			uint32 LeafWrite           = 0;
			uint32 IntegrateWrite      = 0;
			uint32 LocalRotationCursor = 0;
			for (const FSkinningTransformProvider::FProviderIndirection Indirection : Indirections)
			{
				const FSkeletonBatch& SkinnedAnimationBatch = SkeletonBatches[Indirection.Index];

				const uint32 TransformCount    = SkinnedAnimationBatch.MaxBoneTransforms;
				const uint32 SlotStrideBytes   = sizeof(FCompressedBoneTransform) * TransformCount * 2u;

				const uint32 AssetUniqueId     = SkinnedAnimationBatch.BatchKey.GetAssetUniqueId();
				FAssetEntry* Entry             = AssetLookup.Find(FAssetKey{ AssetUniqueId });
				const int32* SkeletonIndexPtr  = AssetIdToHeaderIndex.Find(AssetUniqueId);
				const uint32 SkeletonDataIndex = SkeletonIndexPtr ? uint32(*SkeletonIndexPtr) : 0u;

				if (Entry == nullptr || Entry->NumLeafBones == 0)
				{
					continue;
				}

				const uint32 NumBones                   = Entry->NumBones;
				const uint32 NumLeafBones               = Entry->NumLeafBones;
				const uint32 LeafFullBlockCount         = NumLeafBones / BonesPerGroup;
				const uint32 LeafPartialCount           = NumLeafBones - (LeafFullBlockCount * BonesPerGroup);
				const uint32 IntegrateGroupsPerInstance = FMath::DivideAndRoundUp(NumBones, BonesPerGroup);

				struct FInstanceInputs
				{
					uint32 CurrentTransformOffset      = 0;
					uint32 PreviousTransformOffset     = 0;
					uint32 BoneStateBaseIndex          = 0;
					uint32 DirectionalityIndex         = 0;
					uint32 ForceOffset                 = 0;
					uint32 ForceCount                  = 0;
					uint32 PushCapsuleOffset           = 0;
					uint32 PushCapsuleCount            = 0;
					uint32 IsCardinal                  = 0;
					uint32 IsNewlyActivated            = 0;
					uint32 IsFirstFrame                = 0;
					uint32 WritePrevious               = 0;
				};

				auto EmitInstance = [&](const FInstanceInputs& Inputs)
				{
					const uint32 LocalRotationBaseIndex = LocalRotationCursor;
					LocalRotationCursor += NumBones;

					const uint32 LeafBlockCount = LeafFullBlockCount + (LeafPartialCount > 0 ? 1u : 0u);
					for (uint32 BlockIndex = 0; BlockIndex < LeafBlockCount; ++BlockIndex)
					{
						const uint32 LeafBase        = BlockIndex * BonesPerGroup;
						const uint32 NumLeavesInBlock = FMath::Min(BonesPerGroup, NumLeafBones - LeafBase);

						FDynamicWindLeafBlockHeader& Header = LeafHeaders[LeafWrite++];
						Header.SkeletonDataIndex            = SkeletonDataIndex;
						Header.CurrentTransformOffset       = Inputs.CurrentTransformOffset;
						Header.PreviousTransformOffset      = Inputs.PreviousTransformOffset;
						Header.PackedNumLeavesAndBaseIndex  = 0;
						SetBlockNumLeaves(Header, NumLeavesInBlock);
						SetBlockLeafBaseIndex(Header, LeafBase);
						Header.LocalRotationBaseIndex       = LocalRotationBaseIndex;
						Header.BoneStateBaseIndex           = Inputs.BoneStateBaseIndex;
						Header.PackedFlags                  = 0;
						SetTotalTransformCount(Header, TransformCount);
						SetBlockIsFirstFrame(Header,  Inputs.IsFirstFrame);
						SetBlockWritePrevious(Header, Inputs.WritePrevious);
						SetBlockIsCardinal(Header,    Inputs.IsCardinal);
					}

					for (uint32 GroupIndex = 0; GroupIndex < IntegrateGroupsPerInstance; ++GroupIndex)
					{
						FDynamicWindIntegrateBlockHeader& Header = IntegrateHeaders[IntegrateWrite++];
						const uint32 BlockBoneOffset = GroupIndex * BonesPerGroup;
						const uint32 BlockNumBones   = FMath::Min(BonesPerGroup, NumBones - BlockBoneOffset);
						Header.PackedSkeletonAndCount = 0;
						SetIntegrateSkeletonDataIndex(Header, SkeletonDataIndex);
						SetIntegrateNumBonesInBlock(Header, BlockNumBones);
						Header.BoneStateBaseIndex     = Inputs.BoneStateBaseIndex;
						Header.LocalRotationBaseIndex = LocalRotationBaseIndex;
						Header.BoneOffset             = BlockBoneOffset;
						Header.DirectionalityIndex    = Inputs.DirectionalityIndex;
						Header.PackedForceRange       = 0;
						SetIntegrateForceOffset(Header, Inputs.ForceOffset);
						SetIntegrateForceCount(Header, Inputs.ForceCount);
						Header.PackedPushCapsuleRange = 0;
						SetIntegratePushCapsuleOffset(Header, Inputs.PushCapsuleOffset);
						SetIntegratePushCapsuleCount(Header, Inputs.PushCapsuleCount);
						Header.PackedFlags            = 0;
						SetIntegrateIsCardinal(Header, Inputs.IsCardinal);
						SetIntegrateIsNewlyActivated(Header, Inputs.IsNewlyActivated);
					}
				};

				const bool bIndirectionWritePrevious = EnumHasAnyFlags(Indirection.DirtyBoneTransforms, EDirtyBoneTransforms::Previous);
				for (uint32 CardinalIndex = 0; CardinalIndex < DYNAMIC_WIND_DIRECTIONALITY_SLICES; ++CardinalIndex)
				{
					// Cardinal slot's state lives in the asset's persistent CardinalState region.
					// DirectionalityIndex selects the slice; shader derives wind rotation from it.
					FInstanceInputs Inputs;
					Inputs.CurrentTransformOffset    = Indirection.CurrentTransformOffset  + CardinalIndex * SlotStrideBytes;
					Inputs.PreviousTransformOffset   = Indirection.PreviousTransformOffset + CardinalIndex * SlotStrideBytes;
					Inputs.DirectionalityIndex       = CardinalIndex;
					Inputs.IsCardinal                = 1u;
					Inputs.IsNewlyActivated          = Entry->bCardinalStateFresh ? 1u : 0u;
					Inputs.WritePrevious             = bIndirectionWritePrevious ? 1u : 0u;
					Inputs.BoneStateBaseIndex        = Entry->CardinalStateBase + CardinalIndex * NumBones;
					EmitInstance(Inputs);
				}
				Entry->bCardinalStateFresh = false;
				FInstanceData* RenderEntry = InstanceDatas.Find(SkinnedAnimationBatch.BatchKey.GetProviderUniqueId());
				if (!RenderEntry || !RenderEntry->RenderData)
				{
					continue;
				}

				FDynamicWindRenderData& RenderData = *RenderEntry->RenderData;

				RenderData.TrackPool.EnumerateActiveTracks([&](int32 PoolIndex)
				{
					const uint32 SlotIndex = DYNAMIC_WIND_DIRECTIONALITY_SLICES + uint32(PoolIndex);
					FDynamicWindTrackPackedData& Track = RenderData.TrackPool.GetData(PoolIndex);

					// Bucket the instance's yaw to one of the cardinal directionalities so tracked
					// and untracked neighbors at the same yaw share the same wind noise phase.
					const float YawRadians = float(FMath::DegreesToRadians(Track.InstanceToWorld.Rotator().Yaw));
					const uint32 DirectionalityIndex = DynamicWindBucketFromYaw(YawRadians);

					const FTrackEmitData* Emit = TrackEmitData.Find(MakeTuple(SkinnedAnimationBatch.BatchKey.GetProviderUniqueId(), PoolIndex));

					// Active tracks should always have a TrackEmitData entry produced by the InstanceDatas
					// loop above. If not, the track is active in the pool but lacks a BoneState allocation,
					// which would cause this header to default-emit BoneStateBaseIndex=0 and corrupt the
					// first allocated track's spring-mass state on the GPU.
					if (!ensureMsgf(Emit != nullptr,
						TEXT("DynamicWind: active track %d on instance %u has no BoneState allocation; skipping header emit"),
						PoolIndex, SkinnedAnimationBatch.BatchKey.GetProviderUniqueId()))
					{
						return;
					}

					const bool bIsFirstFrame = Emit->bIsNewlyActivated;

					FInstanceInputs Inputs;
					Inputs.CurrentTransformOffset  = Indirection.CurrentTransformOffset  + SlotIndex * SlotStrideBytes;
					Inputs.PreviousTransformOffset = Indirection.PreviousTransformOffset + SlotIndex * SlotStrideBytes;
					Inputs.DirectionalityIndex     = DirectionalityIndex;
					Inputs.IsCardinal              = 0u;
					Inputs.IsNewlyActivated        = bIsFirstFrame ? 1u : 0u;
					Inputs.IsFirstFrame            = bIsFirstFrame ? 1u : 0u;
					Inputs.WritePrevious           = bIndirectionWritePrevious ? 1u : 0u;
					Inputs.ForceOffset             = Emit->ForceRange.Offset;
					Inputs.ForceCount              = Emit->ForceRange.Count;
					Inputs.PushCapsuleOffset       = Emit->PushCapsuleRange.Offset;
					Inputs.PushCapsuleCount        = Emit->PushCapsuleRange.Count;
					Inputs.BoneStateBaseIndex      = Emit->StateBase;

					EmitInstance(Inputs);
				});
			}
		},
		UE::Tasks::ETaskPriority::High
	);

	FRDGBufferRef SkeletonBufferRDG = CreateStructuredBuffer(
		GraphBuilder,
		TEXT("DynamicWind.SkeletonData"),
		MakeConstArrayView(SkeletonData, SkeletonCount),
		ERDGInitialDataFlags::NoCopy
	);

	FRDGBufferRef LeafHeaderBufferRDG = TotalLeafBlockCount > 0 ? CreateStructuredBuffer(
		GraphBuilder,
		TEXT("DynamicWind.LeafHeaders"),
		MakeConstArrayView(LeafHeaders, TotalLeafBlockCount),
		ERDGInitialDataFlags::NoCopy
	) : nullptr;

	FRDGBufferRef IntegrateHeaderBufferRDG = IntegrateBlockCount > 0 ? CreateStructuredBuffer(
		GraphBuilder,
		TEXT("DynamicWind.IntegrateHeaders"),
		MakeConstArrayView(IntegrateHeaders, IntegrateBlockCount),
		ERDGInitialDataFlags::NoCopy
	) : nullptr;

	const FRDGBufferDesc LocalRotationDesc =
		FRDGBufferDesc::CreateStructuredDesc(sizeof(UE::HLSL::FDynamicWindIntegrateOutput), FMath::Max(LocalRotationCount, 1u));
	FRDGBufferRef LocalRotationBufferRDG =
		GraphBuilder.CreateBuffer(LocalRotationDesc, TEXT("DynamicWind.LocalRotation"));

	FRDGBufferRef ForceBufferRDG = CreateStructuredBuffer(
		GraphBuilder,
		TEXT("DynamicWind.Forces"),
		MakeConstArrayView(AllForces),
		ERDGInitialDataFlags::None
	);

	FRDGBufferRef PushCapsuleBufferRDG = CreateStructuredBuffer(
		GraphBuilder,
		TEXT("DynamicWind.PushCapsules"),
		MakeConstArrayView(AllPushCapsules),
		ERDGInitialDataFlags::None
	);

	FRDGBufferRef BendStateBufferRDG = nullptr;
	FRDGBufferRef WorldStateBufferRDG = nullptr;
	bool bBoneStateFreshlyAllocated = false;
	{
		const uint32 RequiredCapacity = FMath::Max(uint32(BoneStateAllocator.GetMaxSize()), 1u);
		const FRDGBufferDesc BendDesc  = FRDGBufferDesc::CreateStructuredDesc(sizeof(UE::HLSL::FDynamicWindBendState),  RequiredCapacity);
		const FRDGBufferDesc WorldDesc = FRDGBufferDesc::CreateStructuredDesc(sizeof(UE::HLSL::FDynamicWindWorldState), RequiredCapacity);

		bBoneStateFreshlyAllocated = !BendStateBuffer.IsValid() || !WorldStateBuffer.IsValid();
		BendStateBufferRDG  = ResizeBufferIfNeeded(GraphBuilder, BendStateBuffer,  BendDesc,  TEXT("DynamicWind.BendState"));
		WorldStateBufferRDG = ResizeBufferIfNeeded(GraphBuilder, WorldStateBuffer, WorldDesc, TEXT("DynamicWind.WorldState"));

		// On first allocation buffer contents are undefined. The shader handles this
		// via bUseBindPoseLevers / bIsFirstFrameAfterClear: it ignores PrevGlobalDelta and
		// PackedPrevGlobalRot for force-lever computation, and explicitly zeros bend state
		// before integration. No buffer-wide clear is needed.
	}

	FRDGBufferRef BoneDataBufferRDG = nullptr; 
	if (BoneDataUploader.IsValid())
	{
		BoneDataBufferRDG = BoneDataUploader->ResizeAndUploadTo(
			GraphBuilder,
			BoneDataBuffer,
			BoneDataAllocator.GetMaxSize()
		);
		BoneDataUploader = nullptr;
	}
	else
	{
		BoneDataBufferRDG = BoneDataBuffer.Register(GraphBuilder);
	}

	FRDGBufferRef LeafPathBufferRDG = nullptr;
	if (LeafPathUploader.IsValid())
	{
		LeafPathBufferRDG = LeafPathUploader->ResizeAndUploadTo(
			GraphBuilder,
			LeafPathBuffer,
			LeafPathAllocator.GetMaxSize()
		);
		LeafPathUploader = nullptr;
	}
	else
	{
		LeafPathBufferRDG = LeafPathBuffer.Register(GraphBuilder);
	}

	FTextureRHIRef WindTextureRHI = nullptr;
	FSamplerStateRHIRef WindSampler = nullptr;
	if (WindParameters.WindTexture)
	{
		if (FTextureResource* WindTextureResource = WindParameters.WindTexture->GetResource())
		{
			WindTextureRHI = WindTextureResource->GetTextureRHI();
			WindSampler = WindTextureResource->SamplerStateRHI;
		}
	}

	if (WindTextureRHI == nullptr)
	{
		WindTextureRHI = GWhiteTexture->TextureRHI.GetReference();
	}

	if (WindSampler == nullptr)
	{
		WindSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	}

	auto WindTextureRef = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(WindTextureRHI, TEXT("DynamicWind.WindTexture")));

	const float WindSpeedOverride = CVarDynamicWindOverrideSpeed.GetValueOnAnyThread();
	const float WindSpeed = WindSpeedOverride < 0.0f ? WindParameters.WindSpeed : WindSpeedOverride;

	const float WindAmplitudeOverride = CVarDynamicWindOverrideAmplitude.GetValueOnAnyThread();
	if (WindAmplitudeOverride < 0.0f)
	{
		// Override is the "use default" sentinel; leave BlendedWindAmplitude where it is
		// so the downstream selector picks WindParameters.WindAmplitude. Don't engage the
		// rate-of-change smoothing path — there's no target to ramp toward.
	}
	else if (BlendedWindAmplitude < 0.0f)
	{
		// First dispatch after a valid override appears: snap to target so we don't ramp
		// up from the sentinel value.
		BlendedWindAmplitude = WindAmplitudeOverride;
	}
	else if (!FMath::IsNearlyEqual(WindAmplitudeOverride, BlendedWindAmplitude, 1.e-2f))
	{
		const float RateOfChange = CVarDynamicWindOverrideRateOfChange.GetValueOnAnyThread();
		BlendedWindAmplitude += FMath::Sign(WindAmplitudeOverride - BlendedWindAmplitude) * RateOfChange * Scene.GetWorld()->GetDeltaSeconds();
	}
	else
	{
		BlendedWindAmplitude = WindAmplitudeOverride;
	}

	const float WindAmplitude = (WindAmplitudeOverride < 0.0f) ? WindParameters.WindAmplitude : BlendedWindAmplitude;

	RDG_EVENT_SCOPE_STAT(GraphBuilder, DynamicWind, "DynamicWind");

	FRDGBufferSRVRef SkeletonBufferSRV = GraphBuilder.CreateSRV(SkeletonBufferRDG);
	FRDGBufferSRVRef BoneDataBufferSRV = GraphBuilder.CreateSRV(BoneDataBufferRDG);
	FRDGBufferSRVRef LeafPathBufferSRV = GraphBuilder.CreateSRV(LeafPathBufferRDG);
	FRDGTextureSRVRef WindTextureSRV   = GraphBuilder.CreateSRV(WindTextureRef);

	const bool bAsync = IsDynamicWindOnAsyncCompute();

	if (IntegrateBlockCount > 0)
	{
		FDynamicWindIntegrateCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FDynamicWindIntegrateCS::FParameters>();
		PassParameters->SkeletonBuffer        = SkeletonBufferSRV;
		PassParameters->IntegrateHeaderBuffer = GraphBuilder.CreateSRV(IntegrateHeaderBufferRDG);
		PassParameters->BoneDataBuffer        = BoneDataBufferSRV;
		PassParameters->ForceBuffer           = GraphBuilder.CreateSRV(ForceBufferRDG);
		PassParameters->PushCapsuleBuffer     = GraphBuilder.CreateSRV(PushCapsuleBufferRDG);
		PassParameters->BendStateBufferUAV    = GraphBuilder.CreateUAV(BendStateBufferRDG);
		PassParameters->WorldStateBufferSRV   = GraphBuilder.CreateSRV(WorldStateBufferRDG);
		PassParameters->LocalRotationBufferUAV = GraphBuilder.CreateUAV(LocalRotationBufferRDG);
		PassParameters->WindTexture           = WindTextureSRV;
		PassParameters->WindSampler           = WindSampler;
		PassParameters->Time                  = Scene.GetWorld()->GetTimeSeconds();
		PassParameters->DeltaTime             = Scene.GetWorld()->GetDeltaSeconds();
		PassParameters->WindSpeed             = WindSpeed;
		PassParameters->WindAmplitude         = WindAmplitude;
		PassParameters->MinSheddingHz         = CVarDynamicWindMinSheddingHz.GetValueOnAnyThread();
		PassParameters->MaxSheddingHz         = CVarDynamicWindMaxSheddingHz.GetValueOnAnyThread();
		PassParameters->WindDirection         = FVector3f(WindParameters.WindDirection);
		PassParameters->Debug                 = WindParameters.DebugModulation;
		PassParameters->bIsFirstFrameAfterClear = bBoneStateFreshlyAllocated ? 1u : 0u;
		PassParameters->WindMode                = uint32(FMath::Clamp(CVarDynamicWindMode.GetValueOnAnyThread(), 0, 1));

		FDynamicWindIntegrateCS::FPermutationDomain PermutationVectorCS;
		PermutationVectorCS.Set<FDynamicWindIntegrateCS::FUseSinFunctionDim>(CVarDynamicWindUseSine.GetValueOnAnyThread());

		auto ComputeShader = GetGlobalShaderMap(GMaxRHIFeatureLevel)->GetShader<FDynamicWindIntegrateCS>(PermutationVectorCS);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("DynamicWind Integrate [Blocks: %d]", IntegrateBlockCount),
			bAsync ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute,
			ComputeShader,
			PassParameters,
			FIntVector(IntegrateBlockCount, 1, 1));
	}

	if (TotalLeafBlockCount > 0)
	{
		FDynamicWindConcatenateScatterCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FDynamicWindConcatenateScatterCS::FParameters>();
		PassParameters->SkeletonBuffer        = SkeletonBufferSRV;
		PassParameters->LeafHeaderBuffer      = GraphBuilder.CreateSRV(LeafHeaderBufferRDG);
		PassParameters->BoneDataBuffer        = BoneDataBufferSRV;
		PassParameters->LeafBonePathBuffer    = LeafPathBufferSRV;
		PassParameters->LocalRotationBufferSRV = GraphBuilder.CreateSRV(LocalRotationBufferRDG);
		PassParameters->BendStateBufferSRV    = GraphBuilder.CreateSRV(BendStateBufferRDG);
		PassParameters->WorldStateBufferUAV   = GraphBuilder.CreateUAV(WorldStateBufferRDG);
		PassParameters->TransformBuffer       = GraphBuilder.CreateUAV(
			FRDGBufferUAVDesc(Context.TransformBuffer, COMPRESSED_BONE_TRANSFORM_PIXEL_FORMAT),
			ERDGUnorderedAccessViewFlags::SkipBarrier);
		PassParameters->WindMode              = uint32(FMath::Clamp(CVarDynamicWindMode.GetValueOnAnyThread(), 0, 1));
		PassParameters->MinSheddingHz         = CVarDynamicWindMinSheddingHz.GetValueOnAnyThread();
		PassParameters->MaxSheddingHz         = CVarDynamicWindMaxSheddingHz.GetValueOnAnyThread();
		PassParameters->DeltaTime             = Scene.GetWorld()->GetDeltaSeconds();
		PassParameters->bIsFirstFrameAfterClear = bBoneStateFreshlyAllocated ? 1u : 0u;

		auto ComputeShader = GetGlobalShaderMap(GMaxRHIFeatureLevel)->GetShader<FDynamicWindConcatenateScatterCS>();
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("DynamicWind Eval [Blocks: %d]", TotalLeafBlockCount),
			bAsync ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute,
			ComputeShader,
			PassParameters,
			FIntVector(TotalLeafBlockCount, 1, 1));
	}

	LastSimulatedFrameNumber = Scene.GetFrameNumber();

#if STATS
	SET_DWORD_STAT(STAT_DynamicWind_ActiveTracks,      NumActiveTracks);
	SET_DWORD_STAT(STAT_DynamicWind_UniqueBatches,     NumActiveBatches);
	SET_DWORD_STAT(STAT_DynamicWind_IntegrateBlocks,   IntegrateBlockCount);
	SET_DWORD_STAT(STAT_DynamicWind_FKBlocks,          TotalLeafBlockCount);
	SET_MEMORY_STAT(STAT_DynamicWind_BoneStateBufferMem, uint64(BoneStateAllocator.GetMaxSize()) * (sizeof(UE::HLSL::FDynamicWindBendState) + sizeof(UE::HLSL::FDynamicWindWorldState)));
	SET_MEMORY_STAT(STAT_DynamicWind_BoneDataBufferMem,  uint64(BoneDataAllocator.GetMaxSize()) * sizeof(UE::HLSL::FDynamicWindBoneData));
	SET_MEMORY_STAT(STAT_DynamicWind_LeafPathBufferMem,  uint64(LeafPathAllocator.GetMaxSize()) * sizeof(uint32));
#endif
}