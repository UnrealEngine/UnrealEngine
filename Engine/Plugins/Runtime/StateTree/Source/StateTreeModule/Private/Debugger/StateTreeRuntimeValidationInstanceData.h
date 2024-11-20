// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateTreeTypes.h"

class UStateTree;
class UObject;

#if WITH_STATETREE_DEBUG

#include "Misc/MTAccessDetector.h"

namespace UE::StateTree::Debug
{
/**
 * For debugging purposes. Data used for runtime check.
*/
class FRuntimeValidationInstanceData
{
public:
	FRuntimeValidationInstanceData() = default;
	~FRuntimeValidationInstanceData();

	void SetContext(const UObject* Owner, const UStateTree* StateTree);

	void AcquireAccess();
	void ReleaseAccess();

	void NodeEnterState(FGuid Id);
	void NodeExitState(FGuid Id);

private:
	enum class EState : uint8
	{
		None = 0x00,
		BetweenEnterExitState = 0x01,
	};
	FRIEND_ENUM_CLASS_FLAGS(EState);

	struct FNodeStatePair
	{
		FGuid Id;
		EState State = EState::None;
	};
	TArray<FNodeStatePair> NodeStates;
	TWeakObjectPtr<const UStateTree> StateTree;
	TWeakObjectPtr<const UObject> Owner;

	/** Multithread access detector. */
	UE_MT_DECLARE_RW_RECURSIVE_ACCESS_DETECTOR(AccessDetector);
};

ENUM_CLASS_FLAGS(FRuntimeValidationInstanceData::EState);

} // UE::StateTree::Debug

#endif // WITH_STATETREE_DEBUG