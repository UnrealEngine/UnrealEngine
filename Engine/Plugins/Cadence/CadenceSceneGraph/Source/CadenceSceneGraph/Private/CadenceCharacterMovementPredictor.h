// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Delegates/Delegate.h"
#include "Delegates/IDelegateInstance.h"
#include "Logging/LogMacros.h"
#include "Math/Quat.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/NonNullPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtr.h"

class UCharacterMovementComponent;
namespace verse
{
	class entity;
	class transform_component;
}

DECLARE_LOG_CATEGORY_EXTERN(LogCadenceExternalPose, Log, All);

// The CMC moving the pawn an entity stands for: which move its pose ends, where that pose is, and when the server corrected it.
class FCadenceCharacterMovementPredictor
{
public:
	// Where a predicted move ends, in world space.
	struct FMove
	{
		double Key = 0.0;
		FVector Location = FVector::ZeroVector;
		FQuat Rotation = FQuat::Identity;
	};

	// After the server corrected the CMC: where each saved move it predicted again now ends, oldest first, or the acknowledged move's corrected end when no saved move remains.
	struct FCorrection
	{
		double AckedMoveKey = 0.0;
		TArray<FMove, TInlineAllocator<16>> Moves;
	};

	DECLARE_DELEGATE_OneParam(FCorrectionApplied, const FCorrection&);

	// Null unless Entity is the root entity of a pawn whose CMC moves that root.
	static TUniquePtr<FCadenceCharacterMovementPredictor> Create(const verse::entity& Entity);

	explicit FCadenceCharacterMovementPredictor(UCharacterMovementComponent& InMovement);
	~FCadenceCharacterMovementPredictor();

	/** Whether this CMC still moves the root of a pawn replicated to this client, its own or a simulated proxy, through a live bridge to Transform. */
	bool IsMovingRoot(const verse::transform_component& Transform) const;

	/** Identifies the move the predicted pose currently ends. Keys only ever increase. Unset for a pawn this client does not predict, which has no moves. */
	TOptional<double> GetMoveKey();

	FTransform GetPredictedPose() const;

	// The farthest the predicted movement can carry the pawn in DeltaSeconds. A bigger jump is a teleport.
	double GetMaxTravel(float DeltaSeconds) const;

	// Executed after the CMC applied a correction from the server and predicted the unacknowledged moves again.
	FCorrectionApplied OnCorrectionApplied;

private:
	void HandleCorrectionApplied(TNonNullPtr<UCharacterMovementComponent> InMovement);

	// The CMC periodically winds its timestamps back by MinTimeBetweenTimeStampResets. Keys add back every reset seen so far.
	void NoteTimeStamp(float TimeStamp);
	double ToMoveKey(float TimeStamp, bool bBeforeLastReset) const;

	TWeakObjectPtr<UCharacterMovementComponent> Movement;
	FDelegateHandle CorrectionAppliedHandle;

	float LastTimeStamp = -1.0f;
	double ResetSeconds = 0.0;
};
