// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Implementations/PVBoneBuilder.h"
#include "Internationalization/Text.h"
#include "Misc/EnumClassFlags.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "PVLODTier.generated.h"

UENUM()
enum class EPVLODTierSelectionMode : uint8
{
	Range    UMETA(DisplayName = "Range"),
	Explicit UMETA(DisplayName = "Explicit Indices")
};

/** One platform tier's slice of an incoming LOD chain. */
USTRUCT()
struct FPVLODTier
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Tier", DisplayName = "Tier Name",
		meta = (Tooltip =
			"Name of this tier, and the label of its output pin.\n\nRenaming a tier renames its pin and breaks its connection."))
	FName TierName = "Tier";

	UPROPERTY(EditAnywhere, Category = "Tier", DisplayName = "Selection Mode",
		meta = (Tooltip =
			"How this tier picks its LODs.\n\nRange takes a run of LODs. Explicit Indices takes a set such as 0, 2, 4."))
	EPVLODTierSelectionMode SelectionMode = EPVLODTierSelectionMode::Range;

	UPROPERTY(EditAnywhere, Category = "Tier", DisplayName = "First LOD",
		meta = (ClampMin = 0, UIMin = 0,
			EditCondition = "SelectionMode == EPVLODTierSelectionMode::Range", EditConditionHides, Tooltip =
			"First LOD of the incoming chain this tier takes.\n\nBecomes this tier's own LOD 0. A value past the end of the chain selects nothing."))
	int32 FirstLOD = 0;

	UPROPERTY(EditAnywhere, Category = "Tier", DisplayName = "Include All Remaining LODs",
		meta = (EditCondition = "SelectionMode == EPVLODTierSelectionMode::Range", EditConditionHides, Tooltip =
			"Take every LOD from First LOD to the end of the incoming chain.\n\nKeeps working when the Mesh Builder gains or loses a LOD."))
	bool bIncludeAllRemainingLODs = false;

	UPROPERTY(EditAnywhere, Category = "Tier", DisplayName = "Last LOD",
		meta = (ClampMin = 0, UIMin = 0,
			EditCondition = "SelectionMode == EPVLODTierSelectionMode::Range && !bIncludeAllRemainingLODs", EditConditionHides, Tooltip =
			"Last LOD of the incoming chain this tier takes, inclusive.\n\nClamped to the chain's last LOD. A value below First LOD selects nothing."))
	int32 LastLOD = 0;

	UPROPERTY(EditAnywhere, Category = "Tier", DisplayName = "LOD Indices",
		meta = (EditCondition = "SelectionMode == EPVLODTierSelectionMode::Explicit", EditConditionHides, Tooltip =
			"The incoming chain's LODs this tier takes, such as 0, 2, 4.\n\nAlways taken in ascending order. Duplicates and indices the chain does not have are dropped."))
	TArray<int32> LODIndices;

	UPROPERTY(EditAnywhere, Category = "Tier", DisplayName = "Reuse Incoming Bones",
		meta = (Tooltip =
			"Use the incoming bones instead of building new ones.\n\nOnly works for a tier starting at the incoming chain's LOD 0. Any other tier builds its own."))
	bool bReuseIncomingBones = false;
	
	UPROPERTY(EditAnywhere, Category = "Tier", DisplayName = "Bone Params",
		meta = (EditCondition = "!bReuseIncomingBones || SelectionMode != EPVLODTierSelectionMode::Range || FirstLOD != 0",
			EditConditionHides, Tooltip =
			"Reduction and bone spacing this tier builds its own bones with."))
	FPVBoneBuilderParams BoneParams;
};

enum class EPVLODTierIssue : uint8
{
	None                    = 0,
	FirstLODClampedToZero   = 1 << 0,
	FirstLODPastEnd         = 1 << 1,
	LastLODClampedToEnd     = 1 << 2,
	LastLODBeforeFirstLOD   = 1 << 3,
	IndicesDropped          = 1 << 4,
	DuplicateIndicesRemoved = 1 << 5,
	IndicesSorted           = 1 << 6
};

ENUM_CLASS_FLAGS(EPVLODTierIssue)

struct FPVLODTierIssueReport
{
	EPVLODTierIssue Issue = EPVLODTierIssue::None;

	FText Text;
};

struct FPVResolvedLODTier
{
	TArray<int32> SourceLODIndices;

	TArray<FPVLODTierIssueReport> IssueReports;

	bool ShouldEmit() const;
	EPVLODTierIssue IssueMask() const;
	bool HasAnyIssue(EPVLODTierIssue InIssues) const;
	void Reset();
};

namespace PV::LOD
{
	/**
	 * Resolves a tier definition against an incoming LOD chain into the source LOD indices it selects.
	 * @param InTier The tier definition to resolve.
	 * @param InSourceLODCount Number of LODs in the incoming chain. Zero resolves to an empty tier.
	 * @param OutResolved Receives the selection and its issues, reset first.
	 */
	void ResolveTier(const FPVLODTier& InTier, int32 InSourceLODCount, FPVResolvedLODTier& OutResolved);
}
