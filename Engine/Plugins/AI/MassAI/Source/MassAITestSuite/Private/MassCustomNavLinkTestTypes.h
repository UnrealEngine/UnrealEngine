// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Vector.h"
#include "NavLinkCustomInterface.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "MassCustomNavLinkTestTypes.generated.h"

/**
 * Custom nav link for tests: counts the move calls it gets, and takes over the move when bCustomMove is set. With bUseCustomReachCondition
 * set, it has its own reach condition, which answers bReachedLinkStart, and HasReachedLinkStart records what it was asked.
 */
UCLASS()
class UMassNavLinkTestLink : public UObject, public INavLinkCustomInterface
{
	GENERATED_BODY()

public:
	virtual bool OnLinkMoveStarted(UObject* PathComp, const FVector& DestPoint) override;
	virtual void OnLinkMoveFinished(UObject* PathComp) override;
	virtual bool IsLinkUsingCustomReachCondition(const UObject* PathComp) const override;
	virtual bool HasReachedLinkStart(const UObject* PathComp, const FVector& CurrentLocation, const FNavPathPoint& LinkStart,
		const FNavPathPoint& LinkEnd) const override;

	bool bCustomMove = true;
	bool bUseCustomReachCondition = true;
	bool bReachedLinkStart = true;

	int32 MoveStartedCount = 0;
	int32 MoveFinishedCount = 0;
	TWeakObjectPtr<UObject> LastFinishedAgent;

	// Written from HasReachedLinkStart, which is const, as it is what the tests check.
	mutable int32 ReachAskedCount = 0;
	mutable FVector LastReachLocation = FVector::ZeroVector;
	mutable TWeakObjectPtr<const UObject> LastReachAgent;
};

/** Stands in for the actor a Mass agent passes to custom nav links. */
UCLASS()
class UMassNavLinkTestAgent : public UObject
{
	GENERATED_BODY()
};
