// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/ArrayView.h"
#include "HairDescription.h"
#include "Math/Vector2D.h"
#include "Misc/AutomationTest.h"

class UGroomAsset;
class UGroomBindingAsset;
class USkeletalMesh;
class UStaticMesh;

namespace UE::Groom::Test
{
	/**
	 * StressFilter keeps these out of default (Standard filter) CI runs while they still repro open bugs.
	 * Run locally: -ExecCmds="Automation SetFilter Stress;RunTests Editor.Groom;Quit"
	 */
	inline constexpr EAutomationTestFlags GroomTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::StressFilter;

	enum class EBuildOutcome : uint8
	{
		NotCompleted,
		Succeeded,
		Failed,
	};

	/** Sub-unit offset unique per call (GUID based, ignores -FixedSeed) so builds using it never hit the DDC. */
	FVector2f MakeDDCSalt();

	/** One group, one strand per entry; strand I is a vertical line at (I, (I % 2) * RowSpacingY) + Offset, roots at Z = 0. Offset salts DDC keys. */
	FHairDescription MakeHairDescription(TConstArrayView<int32> CurveVertexCounts, const FVector2f& Offset = FVector2f::ZeroVector, float RowSpacingY = 1.0f);

	/** Transient groom built through the importer path. Null on failure. */
	UGroomAsset* CreateGroomAsset(FHairDescription&& HairDescription);

	/** Transient one-bone skeletal mesh; each LOD is a flat grid at Z = 0 covering the hair roots, DDC-salted. Built synchronously. */
	USkeletalMesh* CreateSkeletalMesh(int32 NumLODs);

	/** Transient static mesh: a small flat grid at Z = 0, render data built. */
	UStaticMesh* CreateStaticMesh();

	UGroomBindingAsset* CreateBinding(UGroomAsset* Groom, USkeletalMesh* TargetMesh);

	/** Builds and waits for completion. NotCompleted if the completion delegate never ran. */
	EBuildOutcome BuildBinding(UGroomBindingAsset* Binding);
}

#endif // WITH_DEV_AUTOMATION_TESTS
