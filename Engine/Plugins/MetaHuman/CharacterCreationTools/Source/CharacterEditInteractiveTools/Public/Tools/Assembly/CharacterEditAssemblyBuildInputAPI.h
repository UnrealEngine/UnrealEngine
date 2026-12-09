// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Containers/Array.h"
#include "Internationalization/Text.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/Object.h"

// StructUtils
#include "StructUtils/InstancedStruct.h"

#include "CharacterEditAssemblyBuildInputAPI.generated.h"

/**
 * Host-supplied source of the build input an assembly run starts with.
 *
 * Returns an opaque FInstancedStruct: which struct type to use and where its data comes from are both host
 * knowledge, not something the pipeline-agnostic assembly tools can know.
 *
 * A host publishes an implementation into the context object store, where the assembly interactive tool
 * resolves it at Setup. Publishing is optional; without one, the host tool's own build-input source, if any, is used.
 *
 * Also publishes the appearances it can build for, so the host's picker doesn't need to know what an
 * appearance is.
 */
UCLASS(Abstract, MinimalAPI)
class UCharacterEditAssemblyBuildInputAPI : public UObject
{
	GENERATED_BODY()

public:
	/** An appearance the build input can be produced for. */
	struct FAppearanceOption
	{
		/** Identifies the appearance; this is what comes back to MakeBuildInput. */
		FName Key;

		/** Name shown for the appearance in the host's picker. */
		FText DisplayName;

		/** Whether the appearance's materials can be baked, which offers the user the Bake Materials choice. */
		bool bSupportsBaking = false;
	};

	/**
	 * Appearances this API can build for, for the host's picker.
	 *
	 * Empty means no choice to offer. The host is expected to leave the picker as free-text and run with
	 * NAME_None in that case, same as an unset selection.
	 */
	virtual TArray<FAppearanceOption> GetAppearanceOptions() const
		PURE_VIRTUAL(UCharacterEditAssemblyBuildInputAPI::GetAppearanceOptions, return TArray<FAppearanceOption>(););

	/** What one run asks MakeBuildInput for. */
	struct FBuildInputRequest
	{
		/** One of GetAppearanceOptions' keys, or NAME_None for the implementation's own default. */
		FName AppearanceKey;

		/** Assemble with the appearance's materials baked. Only set for an appearance whose option supports baking. */
		bool bBakeMaterials = false;
	};

	/**
	 * Produces the build input for one run, as the struct type the pipeline declares.
	 *
	 * Called once per run, right before the pipeline starts, on the game thread -- safe to do real work here
	 * rather than cache a stale result.
	 *
	 * An unset return means no build input available; the run still proceeds, so log the reason on failure. Override
	 * the overload that gives a reason as well, to have a run refused with it instead.
	 */
	virtual FInstancedStruct MakeBuildInput(const FBuildInputRequest& InRequest) const
		PURE_VIRTUAL(UCharacterEditAssemblyBuildInputAPI::MakeBuildInput, return FInstancedStruct(););

	/**
	 * MakeBuildInput, also giving a user-facing reason when no build input can be made. A run whose build input comes
	 * with a reason is refused with it, rather than started without one.
	 *
	 * The default gives no reason: it returns MakeBuildInput(InRequest) and leaves OutFailureReason empty.
	 */
	virtual FInstancedStruct MakeBuildInput(const FBuildInputRequest& InRequest, FText& OutFailureReason) const
	{
		OutFailureReason = FText::GetEmpty();
		return MakeBuildInput(InRequest);
	}
};
