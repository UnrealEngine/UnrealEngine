// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "HairDescription.h"
#include "Math/Vector2D.h"
#include "Misc/AutomationTest.h"
#include "Templates/Function.h"

class UGeometryCache;
class UGroomAsset;
class UGroomBindingAsset;
class USkeletalMesh;
class UStaticMesh;

namespace UE::Groom::Test
{
	inline constexpr EAutomationTestFlags GroomTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/**
	 * Repros of open bugs: StressFilter keeps them out of Engine filter runs.
	 * Run locally: -ExecCmds="Automation SetFilter Stress;RunTests Editor.Groom;Quit"
	 */
	inline constexpr EAutomationTestFlags GroomReproTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::StressFilter;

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

	/** Transient groom built through the importer path, one interpolation setting per group. Configure, if set, edits settings before a rebuild. Null on failure. */
	UGroomAsset* CreateGroomAsset(FHairDescription&& HairDescription, const TFunction<void(UGroomAsset&)>& Configure = nullptr);

	/** <plugin>/Source/HairStrandsTests/TestData */
	FString GetTestDataDir();

	/** Translates TestData/Abc/<FileName>, uniformly scaled. Empty description on failure. */
	FHairDescription LoadTestAbc(const TCHAR* FileName, float Scale = 1.0f);

	/** Grid over [-Extent, Extent]^2 + Offset, Z = Curvature * (X^2 + Y^2) / Extent. Jitter: deterministic per-vertex XY noise in [-Jitter, Jitter] * cell size. */
	struct FTestGridMesh
	{
		/** The default salts DDC keys. */
		FVector2f Offset = MakeDDCSalt();
		float Curvature = 0.0f;
		float Extent = 64.0f;
		float Jitter = 0.0f;
	};

	/** Transient one-bone skeletal mesh; LOD0 is an 8x8 quad grid, each next LOD halves the resolution. Built synchronously. */
	USkeletalMesh* CreateSkeletalMesh(int32 NumLODs, const FTestGridMesh& Grid = FTestGridMesh());

	/** Transient static mesh: a small flat grid at Z = 0, render data built. The default offset salts DDC keys. */
	UStaticMesh* CreateStaticMesh(const FVector2f& Offset = MakeDDCSalt());

	/** Transient one-frame geometry cache: NumTracks copies of CreateStaticMesh(Offset). More than one track is non-flattened. Null on failure. */
	UGeometryCache* CreateGeometryCache(int32 NumTracks, const FVector2f& Offset = MakeDDCSalt());

	UGroomBindingAsset* CreateBinding(UGroomAsset* Groom, USkeletalMesh* TargetMesh);

	/** Builds and waits for completion. NotCompleted if the completion delegate never ran. bOutWasCompiling: IsCompiling() right after Build(). */
	EBuildOutcome BuildBinding(UGroomBindingAsset* Binding, bool* bOutWasCompiling = nullptr);

	/** FScopedCVar tag: its default is shared, so a scope ending elsewhere could unset these overrides. */
	inline constexpr const TCHAR* CVarTag = TEXT("HairStrandsTests");

	/** True if the cvar exists and reads Value: a console setting outranks FScopedCVar's SetByTemp override. */
	inline bool HasCVarValue(const TCHAR* Name, int32 Value)
	{
		const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name);
		return Var && Var->GetInt() == Value;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
