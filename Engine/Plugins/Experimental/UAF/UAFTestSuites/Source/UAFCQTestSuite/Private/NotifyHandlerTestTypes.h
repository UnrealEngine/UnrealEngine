// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Notify/UAFNotifyPayload.h"
#include "Notify/UAFAnimNotify.h"
#include "Notify/UAFNotifyHandler.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonUtils.h"
#include "UAF/AbstractSkeleton/LabelBinding.h"
#include "NotifyHandlerTestTypes.generated.h"

// Notify subclass carrying one bool TestFlag UPROPERTY, set per-instance and read back by the handler.
UCLASS()
class UUAFNotifyPipelineParamTestNotify : public UUAFAnimNotify
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category="Test")
	bool TestFlag = false;
};

// State-notify analogue of UUAFNotifyPipelineParamTestNotify (per-instance TestFlag).
UCLASS()
class UUAFNotifyPipelineParamTestNotifyState : public UUAFAnimNotifyState
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category="Test")
	bool TestFlag = false;
};

// Distinct point-notify classes. Handler is EditDefaultsOnly (per class), so a test that needs several
// handlers at once gives each its own class - the dispatcher groups and resolves the handler per class.
UCLASS() class UUAFTestNotifyA : public UUAFAnimNotify { GENERATED_BODY() };
UCLASS() class UUAFTestNotifyB : public UUAFAnimNotify { GENERATED_BODY() };
UCLASS() class UUAFTestNotifyC : public UUAFAnimNotify { GENERATED_BODY() };
UCLASS() class UUAFTestNotifyD : public UUAFAnimNotify { GENERATED_BODY() };

// Native, inline handler: IsNativeNotifyHandler()==true routes dispatch to HandleNotify directly
// (no RigVM); records fire count + payload validity via inline statics.
UCLASS()
class UUAFNativeTestNotifyHandler : public UUAFNotifyHandler
{
	GENERATED_BODY()

public:
	virtual bool IsNativeNotifyHandler() const override { return true; }
	virtual bool RunNativeHandlerOnGameThread() const override { return false; }

	virtual void HandleNotify(UAnimNotify* Notify, const FUAFNotifyPayload& Payload) override
	{
		++FireCount;
		bLastNotifyInstanceValid = (Payload.GetNotifyInstance() != nullptr);
	}

	inline static int32 FireCount = 0;
	inline static bool bLastNotifyInstanceValid = false;
};

// Native, inline handler that resolves two bone-transform label bindings off the payload's live pose.
UCLASS()
class UUAFNativeBoneLabelTestHandler : public UUAFNotifyHandler
{
	GENERATED_BODY()

public:
	virtual bool IsNativeNotifyHandler() const override { return true; }
	// Inline on the worker thread — the live pose is alive only during the inline point drain.
	virtual bool RunNativeHandlerOnGameThread() const override { return false; }

	virtual void HandleNotify(UAnimNotify* /*Notify*/, const FUAFNotifyPayload& Payload) override
	{
		++FireCount;
		bHadPose = (Payload.GetEvaluatedPose() != nullptr) && (Payload.GetPoseSkeleton() != nullptr);
		bResolved1 = UE::UAF::AbstractSkeleton::FUtils::GetLocalSpaceTransform(Binding1, Payload.GetPoseSkeleton(), Payload.GetEvaluatedPose(), Transform1);
		bResolved2 = UE::UAF::AbstractSkeleton::FUtils::GetLocalSpaceTransform(Binding2, Payload.GetPoseSkeleton(), Payload.GetEvaluatedPose(), Transform2);
	}

	// Set on the CDO by the test before driving.
	FUAFBoneTransformLabelBinding Binding1;
	FUAFBoneTransformLabelBinding Binding2;

	inline static int32 FireCount = 0;
	inline static bool bHadPose = false;
	inline static bool bResolved1 = false;
	inline static bool bResolved2 = false;
	inline static FTransform Transform1 = FTransform::Identity;
	inline static FTransform Transform2 = FTransform::Identity;
};

// Native, inline handler that records every point-notify fire and its per-fire CurrentWeight.
UCLASS()
class UUAFRecordingPointTestHandler : public UUAFNotifyHandler
{
	GENERATED_BODY()

public:
	virtual bool IsNativeNotifyHandler() const override { return true; }
	virtual bool RunNativeHandlerOnGameThread() const override { return false; }

	virtual void HandleNotify(UAnimNotify* /*Notify*/, const FUAFNotifyPayload& Payload) override
	{
		++FireCount;
		LastWeight = Payload.GetCurrentWeight();
		Weights.Add(Payload.GetCurrentWeight());
	}

	inline static int32 FireCount = 0;
	inline static float LastWeight = -1.0f;
	inline static TArray<float> Weights;
};

// Native, inline handler that counts state Begin/Tick/End fires + per-Begin weight.
UCLASS()
class UUAFRecordingStateTestHandler : public UUAFNotifyHandler
{
	GENERATED_BODY()

public:
	virtual bool IsNativeNotifyHandler() const override { return true; }
	virtual bool RunNativeHandlerOnGameThread() const override { return false; }

	virtual void HandleNotifyBegin(UAnimNotifyState* /*NotifyState*/, const FUAFNotifyPayload& Payload) override
	{
		++BeginCount;
		BeginWeights.Add(Payload.GetCurrentWeight());
	}
	virtual void HandleNotifyTick(UAnimNotifyState* /*NotifyState*/, const FUAFNotifyPayload& /*Payload*/) override
	{
		++TickCount;
	}
	virtual void HandleNotifyEnd(UAnimNotifyState* /*NotifyState*/, const FUAFNotifyPayload& /*Payload*/) override
	{
		++EndCount;
	}

	inline static int32 BeginCount = 0;
	inline static int32 TickCount = 0;
	inline static int32 EndCount = 0;
	inline static TArray<float> BeginWeights;
};

// State-notify analogue of UUAFNativeBoneLabelTestHandler: HandleNotifyTick resolves the two
// bone-transform labels off the live pose. Records Begin/Tick/End counts.
UCLASS()
class UUAFNativeStateBoneLabelTestHandler : public UUAFNotifyHandler
{
	GENERATED_BODY()

public:
	virtual bool IsNativeNotifyHandler() const override { return true; }
	// Inline on the worker thread — the live pose is alive only during the inline drain.
	virtual bool RunNativeHandlerOnGameThread() const override { return false; }

	virtual void HandleNotifyBegin(UAnimNotifyState* /*NotifyState*/, const FUAFNotifyPayload& /*Payload*/) override
	{
		++BeginCount;
	}

	virtual void HandleNotifyTick(UAnimNotifyState* /*NotifyState*/, const FUAFNotifyPayload& Payload) override
	{
		++TickCount;
		bHadPose = (Payload.GetEvaluatedPose() != nullptr) && (Payload.GetPoseSkeleton() != nullptr);
		bResolved1 = UE::UAF::AbstractSkeleton::FUtils::GetLocalSpaceTransform(Binding1, Payload.GetPoseSkeleton(), Payload.GetEvaluatedPose(), Transform1);
		bResolved2 = UE::UAF::AbstractSkeleton::FUtils::GetLocalSpaceTransform(Binding2, Payload.GetPoseSkeleton(), Payload.GetEvaluatedPose(), Transform2);
	}

	virtual void HandleNotifyEnd(UAnimNotifyState* /*NotifyState*/, const FUAFNotifyPayload& /*Payload*/) override
	{
		++EndCount;
	}

	// Set on the CDO by the test before driving.
	FUAFBoneTransformLabelBinding Binding1;
	FUAFBoneTransformLabelBinding Binding2;

	inline static int32 BeginCount = 0;
	inline static int32 TickCount = 0;
	inline static int32 EndCount = 0;
	inline static bool bHadPose = false;
	inline static bool bResolved1 = false;
	inline static bool bResolved2 = false;
	inline static FTransform Transform1 = FTransform::Identity;
	inline static FTransform Transform2 = FTransform::Identity;
};
