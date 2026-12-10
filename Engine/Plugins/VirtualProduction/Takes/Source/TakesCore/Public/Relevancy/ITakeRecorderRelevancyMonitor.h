// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Delegates/Delegate.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/EnumClassFlags.h"
#include "Templates/Function.h"
#include "Templates/SubclassOf.h"
#include "UObject/ObjectKey.h"
#include "UObject/ObjectMacros.h"

#include "ITakeRecorderRelevancyMonitor.generated.h"

class UTakeRecorderRelevancyEvaluator;
class UObject;

/** How a monitor treats a candidate once it becomes relevant. */
UENUM(BlueprintType, meta = (DevelopmentStatus = "Experimental"))
enum class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") ETakeRecorderRelevancyMode : uint8
{
	/** A candidate is removed as soon as it becomes relevant. BecameIrrelevant is never reported. */
	FirstChange,

	/** Candidates stay in the candidate set and both transitions are reported. */
	EveryChange
};

/**
 * Which candidates a monitor admits, by how they entered the world. Each monitor defines what spawned means for its
 * candidates. For pooled objects, creating the object is not the same event as spawning an effect.
 */
UENUM(meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true", DevelopmentStatus = "Experimental"))
enum class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") ETakeRecorderRelevancyCandidateFlags : uint8
{
	None		= 0 UMETA(Hidden),

	/** Objects created during the take. For actors, those created by SpawnActor, including child actors of streamed-in actors. */
	Spawned		= 1 << 0,

	/** Objects that exist when the take starts or are loaded during it, for example by level streaming. */
	Existing	= 1 << 1
};
ENUM_CLASS_FLAGS(ETakeRecorderRelevancyCandidateFlags);

namespace UE::TakesCore
{

/** Tracks a set of candidate objects and reports when their relevancy changes. */
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") ITakeRecorderRelevancyMonitor
{
public:
	/** Direction of a relevancy transition. */
	enum class ERelevancyChangeType
	{
		/** The candidate was not relevant on the previous update and is now. */
		BecameRelevant,

		/** The candidate was relevant on the previous update and is no longer. */
		BecameIrrelevant
	};

	/** Reports a relevancy transition for a candidate. Candidate may be null. */
	DECLARE_DELEGATE_ThreeParams(FOnRelevancyChanged, FObjectKey /* CandidateKey */, UObject* /* Candidate */, ERelevancyChangeType /* ChangeType */)

	virtual ~ITakeRecorderRelevancyMonitor() = default;

	/** Evaluates relevancy for every candidate and reports any transitions. */
	virtual void Update() = 0;

	/**
	 * Sets the handler that receives relevancy transitions.
	 *
	 * @param InHandler		Replaces any existing handler.
	 */
	virtual void SetOnRelevancyChanged(FOnRelevancyChanged InHandler) = 0;

	/** Removes the relevancy transition handler. */
	virtual void ClearOnRelevancyChanged() = 0;

	/** Alias for an evaluator visitor function. */
	using FEvaluatorVisitorFuncRef = TFunctionRef<void(UTakeRecorderRelevancyEvaluator*)>;

	/** Visit every evaluator of the specified type and run InFunc. */
	virtual void VisitEvaluators(TSubclassOf<UTakeRecorderRelevancyEvaluator> InType, FEvaluatorVisitorFuncRef InFunc) = 0;
};

} // namespace UE::TakesCore
