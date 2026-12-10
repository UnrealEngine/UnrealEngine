// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"

#include "AnimParityTestAnimInstance.generated.h"

/** Evaluates a pose that changes every frame, then adds the injected offset. */
USTRUCT()
struct FAnimParityTestAnimInstanceProxy : public FAnimInstanceProxy
{
	GENERATED_BODY()

	FAnimParityTestAnimInstanceProxy() = default;
	explicit FAnimParityTestAnimInstanceProxy(UAnimInstance* InAnimInstance);

protected:
	//~ Begin FAnimInstanceProxy interface
	virtual void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override;
	virtual void Update(float DeltaSeconds) override;
	virtual bool Evaluate(FPoseContext& Output) override;
	//~ End FAnimInstanceProxy interface

private:
	double Time = 0.0;
	FQuat InjectedRotation = FQuat::Identity;
	FVector InjectedTranslation = FVector::ZeroVector;
	int32 InjectedBoneIndex = INDEX_NONE;
};

/** Anim instance for the AnimParity tests. Two instances with the same injected offset produce the same pose every frame. */
UCLASS(Transient, NotBlueprintable, HideDropdown)
class UAnimParityTestAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	/** Local-space rotation added to InjectedBoneIndex after the moving pose. */
	FQuat InjectedRotation = FQuat::Identity;

	/** Local-space translation added to InjectedBoneIndex after the moving pose. */
	FVector InjectedTranslation = FVector::ZeroVector;

	/** Mesh bone index the offset applies to. INDEX_NONE leaves the pose unchanged. */
	int32 InjectedBoneIndex = INDEX_NONE;

protected:
	//~ Begin UAnimInstance interface
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
	virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy) override;
	//~ End UAnimInstance interface
};
