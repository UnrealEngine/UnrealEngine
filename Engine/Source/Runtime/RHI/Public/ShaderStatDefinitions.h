// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Delegates/DelegateCombinations.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "RHIShaderPlatform.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#if WITH_EDITOR

namespace UE::ShaderStatDefinitions
{
	/** A stat's authored scale, in its own units. Good above Bad means higher is better, and that same
	 *  ordering tells the thresholds which side is bad, which is why they live here. */
	struct FShaderStatScale
	{
		float Good = 0.f;
		float Bad = 0.f;
		TOptional<float> Caution;
		TOptional<float> Critical;
	};

	/**
	 * What a named generic shader stat (FGenericShaderStat) means on one EShaderPlatform.
	 *
	 * Declared in `[ShaderStatDefinition <Label>]` sections of the hierarchical "ShaderStatDefinitions"
	 * config, so a platform's stats stay in its own config folder. The label is opaque; the section says
	 * what it applies to through its ShaderPlatforms and StatName keys, both required:
	 *
	 *   Engine/Platforms/<Platform>/Config/<Platform>ShaderStatDefinitions.ini
	 *   <Project>/Config/<Platform>/<Platform>ShaderStatDefinitions.ini
	 */
	struct FGenericShaderStatDefinition
	{
		/** Matches FGenericShaderStat::StatName. "Instruction Count" is the exception: it arrives through
		 *  FShaderCompilerOutput::NumInstructions, never AddStatistic. */
		FName StatName;
		FText DisplayName;
		FText Description;
		/** Unset when the platform authored no Scale, which leaves the stat listed but never graded. */
		TOptional<FShaderStatScale> Scale;
	};

	enum class EShaderStatConcern : uint8
	{
		None,
		Caution,
		Critical
	};

	/** One platform's definitions, holding a reference so Reload cannot free them under a caller.
	 *  Not convertible to TConstArrayView on purpose: such a view would dangle across a reload. */
	class FDefinitions
	{
	public:
		FDefinitions(TSharedRef<const TArray<FGenericShaderStatDefinition>> InDefinitions, bool bInHasAuthored)
			: Definitions(MoveTemp(InDefinitions))
			, bHasAuthored(bInHasAuthored)
		{
		}

		const FGenericShaderStatDefinition* begin() const { return Definitions->GetData(); }
		const FGenericShaderStatDefinition* end() const { return Definitions->GetData() + Definitions->Num(); }
		const FGenericShaderStatDefinition& operator[](int32 Index) const { return (*Definitions)[Index]; }
		int32 Num() const { return Definitions->Num(); }
		bool IsEmpty() const { return Definitions->IsEmpty(); }

		/** False when nothing here came from a ShaderStatDefinitions ini, so the platform has expressed no
		 *  opinion about which stats matter and callers should not treat this as a curated list. */
		bool HasAuthored() const { return bHasAuthored; }

	private:
		TSharedRef<const TArray<FGenericShaderStatDefinition>> Definitions;
		bool bHasAuthored;
	};

	/** This platform's definitions, parsed from config on first use. */
	RHI_API FDefinitions Get(EShaderPlatform Platform);

	/** Re-reads every platform's definitions, so a range can be returned without a restart. Backs
	 *  r.ShaderStatDefinitions.Reload. Definitions a reload no longer finds are dropped. */
	RHI_API void Reload();

	/** Fired once Reload has rebuilt the definitions; anything caching a derived value must re-derive here. */
	RHI_API FSimpleMulticastDelegate& OnReloaded();

	/** Maps a raw value onto [0,1], 0 good and 1 bad. Negative when the platform declares no range. */
	RHI_API float ComputeBadness(EShaderPlatform Platform, FName StatName, float RawValue);

	/** Whether a raw value has reached the definition's Critical or Caution threshold. */
	RHI_API EShaderStatConcern GetConcern(const FGenericShaderStatDefinition& Definition, float RawValue);

	/** The same, by name. Prefer the overload above where a definition is already in hand: this one takes the
	 *  lock and searches the platform's definitions again. */
	RHI_API EShaderStatConcern GetConcern(EShaderPlatform Platform, FName StatName, float RawValue);
}

#endif // WITH_EDITOR
