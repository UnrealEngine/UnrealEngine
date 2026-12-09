// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Stats/Stats.h"

#define UE_API RIGLOGICMODULE_API

DECLARE_LOG_CATEGORY_EXTERN(LogRigLogic, Log, All);

#if STATS
DECLARE_STATS_GROUP(TEXT("RigLogic"), STATGROUP_RigLogic, STATCAT_Advanced)

DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Calculation Backend [ 0 = Scalar, 1 = SSE, 2 = AVX, 3 = NEON, 5 = AVX512F ]"), STAT_RigLogic_CalculationType, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Floating Point Type [ 0 = Float, 1 = Half-Float ]"), STAT_RigLogic_FloatingPointType, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Floating Point Model [ 0 = Precise, 1 = Fast ]"), STAT_RigLogic_FloatingPointModel, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Multi-thread ML Compute [ 0 = False, 1 = True ]"), STAT_RigLogic_MultiThreadMLCompute, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Current LOD"), STAT_RigLogic_LOD, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("RBF Solver Count"), STAT_RigLogic_RBFSolverCount, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("ML Operation Count"), STAT_RigLogic_MLOperationCount, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("PSD Expression Count"), STAT_RigLogic_PSDCount, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Joint Count"), STAT_RigLogic_JointCount, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Joint Delta Value Count"), STAT_RigLogic_JointDeltaValueCount, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Blend Shape Channel Count"), STAT_RigLogic_BlendShapeChannelCount, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Animated Map Count"), STAT_RigLogic_AnimatedMapCount, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_DWORD_COUNTER_STAT_EXTERN(TEXT("Vertex Count"), STAT_RigLogic_VertexCount, STATGROUP_RigLogic, RIGLOGICMODULE_API);

DECLARE_CYCLE_STAT_EXTERN(TEXT("Map GUI To Raw Controls Time"), STAT_RigLogic_MapGUIToRawControlsTime, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Map Raw To GUI Controls Time"), STAT_RigLogic_MapRawToGUIControlsTime, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Calculate RBF Controls Time"), STAT_RigLogic_CalculateRBFControlsTime, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Calculate ML Controls Time"), STAT_RigLogic_CalculateMLControlsTime, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Calculate PSD Controls Time"), STAT_RigLogic_CalculatePSDControlsTime, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Calculate Joints Time"), STAT_RigLogic_CalculateJointsTime, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Calculate Blend Shapes Time"), STAT_RigLogic_CalculateBlendShapesTime, STATGROUP_RigLogic, RIGLOGICMODULE_API);
DECLARE_CYCLE_STAT_EXTERN(TEXT("Calculate Animated Maps Time"), STAT_RigLogic_CalculateAnimatedMapsTime, STATGROUP_RigLogic, RIGLOGICMODULE_API);

class FMemoryResource;

namespace UE::RigLogicModule
{
	// What an allocation through the module's counted memory resources is for. Without STATS every one of them goes to
	// FMemoryResource::SharedInstance(), uncounted.
	enum class EMemoryCategory : uint8
	{
		// A DNA reader LoadDNAFromStream or ReadDNAFromStream parses (the file and buffer loads parse through them): what
		// an asset keeps of the file beside its rig. A reader MigrateLegacyDNAAsset makes in its place is not counted.
		// The readers hold at most this count: after a terse::DynArray grows behind a shrink (DynArray.h gives the old
		// block back at its shrunk length), which LOD-filtered skin weights, twists and swings can do, it stays higher.
		Reader,
		// An rl4::RigLogic FRigLogic::Create or CreateFromArchive makes, and what its making allocates and gives back.
		Rig,
		// An rl4::RigInstance an FRigInstance makes.
		Instance,
		Num
	};

	// The bytes allocated through the category's resource and not yet given back, the whole process's, as they stand: an
	// allocation on another thread may land beside the read. Any thread, no lock.
	RIGLOGICMODULE_API int64 GetLiveBytes(EMemoryCategory Category);

	namespace Private
	{
		// FMemoryResource's allocation, the same call with the same size and alignment, counting the category's bytes
		// with interlocked adds, no lock. Made at the first call and never destroyed, so a block given
		// back behind the module's shutdown or the process's static destructors still finds it.
		FMemoryResource* GetCountedMemoryResource(EMemoryCategory Category);
	}
}
#endif  // STATS

class FRigLogicModule: public IModuleInterface
{
public:
	UE_API void StartupModule() override;
	UE_API void ShutdownModule() override;
};

#undef UE_API
