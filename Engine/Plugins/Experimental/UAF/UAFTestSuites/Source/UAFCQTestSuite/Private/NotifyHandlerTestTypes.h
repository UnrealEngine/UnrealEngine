// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Module/AnimNextModuleInstance.h"
#include "Notify/UAFNotifyPayload.h"
#include "Notify/UAFAnimNotify.h"
#include "Notify/UAFNotifyHandler.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonUtils.h"
#include "UAF/AbstractSkeleton/LabelBinding.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"
#include "UAF/Notify/UAFSpawnModifierNotifyState.h"
#include "UAF/PoseAttribute/IUAFPoseAttributeProvider.h"
#include "UAF/PoseAttribute/UAFPoseAttributeRequest.h"
#include "UAF/PoseAttribute/UAFPoseAttributeRequestComponent.h"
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
		bHadPose = (Payload.GetEvaluatedPose() != nullptr) && (Payload.GetLabelBinding() != nullptr);
		bResolved1 = UE::UAF::AbstractSkeleton::FUtils::GetLocalSpaceTransform(Binding1, Payload.GetLabelBinding(), Payload.GetEvaluatedPose(), Transform1);
		bResolved2 = UE::UAF::AbstractSkeleton::FUtils::GetLocalSpaceTransform(Binding2, Payload.GetLabelBinding(), Payload.GetEvaluatedPose(), Transform2);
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
		bHadPose = (Payload.GetEvaluatedPose() != nullptr) && (Payload.GetLabelBinding() != nullptr);
		bResolved1 = UE::UAF::AbstractSkeleton::FUtils::GetLocalSpaceTransform(Binding1, Payload.GetLabelBinding(), Payload.GetEvaluatedPose(), Transform1);
		bResolved2 = UE::UAF::AbstractSkeleton::FUtils::GetLocalSpaceTransform(Binding2, Payload.GetLabelBinding(), Payload.GetEvaluatedPose(), Transform2);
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

// ---------------------------------------------------------------------------------------------
// Immediate notify test types
// ---------------------------------------------------------------------------------------------

// Immediate span notify for lifecycle-count tests. Distinct class isolates the CDO handler binding.
UCLASS()
class UUAFImmediateTestNotifyState : public UUAFAnimNotifyState
{
	GENERATED_BODY()
};

// Native immediate recording handler: counts Begin/Tick/End dispatched from the begin-execution
// predicted path. A double dispatch (immediate plus inline) would double these counts.
UCLASS()
class UUAFImmediateRecordingStateTestHandler : public UUAFNotifyHandler
{
	GENERATED_BODY()

public:
	UUAFImmediateRecordingStateTestHandler(const FObjectInitializer& ObjectInitializer)
		: Super(ObjectInitializer)
	{
		SetNotifyClass(UUAFImmediateTestNotifyState::StaticClass());
		SetFilterMode(EUAFNotifyFilterMode::FireAll);
		SetIsImmediate(true);
	}

	virtual bool IsNativeNotifyHandler() const override { return true; }
	virtual bool RunNativeHandlerOnGameThread() const override { return false; }

	virtual void HandleNotifyBegin(UAnimNotifyState* /*NotifyState*/, const FUAFNotifyPayload& Payload) override
	{
		++BeginCount;
		bBeginHadVariablesOwner = (Payload.GetVariablesOwner() != nullptr);
	}
	virtual void HandleNotifyTick(UAnimNotifyState* /*NotifyState*/, const FUAFNotifyPayload& /*Payload*/) override
	{
		++TickCount;
	}
	virtual void HandleNotifyEnd(UAnimNotifyState* /*NotifyState*/, const FUAFNotifyPayload& /*Payload*/) override
	{
		++EndCount;
	}

	static void ResetCounters()
	{
		BeginCount = 0;
		TickCount = 0;
		EndCount = 0;
		bBeginHadVariablesOwner = false;
	}

	inline static int32 BeginCount = 0;
	inline static int32 TickCount = 0;
	inline static int32 EndCount = 0;
	inline static bool bBeginHadVariablesOwner = false;
};

namespace UE::UAF
{
	// (1 in, 1 out) op that leaves the running pose untouched. Counts evals so tests can prove the
	// notify-spawned modifier actually took part in evaluation.
	USTRUCT()
	struct FUAFTestPassthroughAnimOp : public FUAFAnimOp
	{
		GENERATED_BODY()
		UAF_DECLARE_ANIMOP(FUAFTestPassthroughAnimOp)

		FUAFTestPassthroughAnimOp()
			: FUAFAnimOp(1, 1)
		{
			InitializeAs<FUAFTestPassthroughAnimOp>();
		}

		// Consuming and producing one pose with no mutation means: leave the stack untouched.
		virtual void EvaluateValues(FUAFAnimOpValueEvaluator& /*Evaluator*/) override
		{
			++EvalCount;
		}

		inline static int32 EvalCount = 0;
	};

	struct FUAFTestNotifySpawnedModifierNode;

	// Desc for the notify-spawned test modifier below. Each instance records itself while it lives, so that the node
	// can check that the injection site keeps its desc alive.
	USTRUCT()
	struct FUAFTestNotifySpawnedModifierNodeDesc : public FUAFModifierAnimNodeDesc
	{
		GENERATED_BODY()

		FUAFTestNotifySpawnedModifierNodeDesc()
		{
			GetLiveDescs().Add(this);
		}

		FUAFTestNotifySpawnedModifierNodeDesc(const FUAFTestNotifySpawnedModifierNodeDesc& Other)
			: FUAFModifierAnimNodeDesc(Other)
		{
			GetLiveDescs().Add(this);
		}

		FUAFTestNotifySpawnedModifierNodeDesc& operator=(const FUAFTestNotifySpawnedModifierNodeDesc& Other) = default;

		virtual ~FUAFTestNotifySpawnedModifierNodeDesc() override
		{
			GetLiveDescs().Remove(this);
		}

		virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;

		// Never destroyed, because a desc can be destroyed after the static objects at shutdown
		static TSet<const FUAFTestNotifySpawnedModifierNodeDesc*>& GetLiveDescs()
		{
			static TSet<const FUAFTestNotifySpawnedModifierNodeDesc*>* LiveDescs = new TSet<const FUAFTestNotifySpawnedModifierNodeDesc*>();
			return *LiveDescs;
		}
	};

	// Modifier spawned by UUAFTestSpawnModifierNotifyState. Records lifetime / update counts via
	// inline statics so tests can assert spawn, per-frame updates, and prune.
	struct FUAFTestNotifySpawnedModifierNode : FUAFModifierAnimNode
	{
		FUAFTestNotifySpawnedModifierNode(FUAFAnimGraphUpdateContext& Context, const FUAFTestNotifySpawnedModifierNodeDesc& InData)
			: FUAFModifierAnimNode(Context)
			, Desc(InData)
		{
			InitializeAs<FUAFTestNotifySpawnedModifierNode>(Context);
			InitializeModifier(Context, InData);
			PassthroughOp.SetDebugOwner(this);
			SetPostAnimOp(&PassthroughOp);
			++AliveCount;
		}

		virtual ~FUAFTestNotifySpawnedModifierNode() override
		{
			CheckDescIsAlive();
			--AliveCount;
		}

		virtual void PostUpdate(FUAFAnimGraphUpdateContext& /*Context*/) override
		{
			CheckDescIsAlive();
			++UpdateCount;
		}

		static void ResetCounters()
		{
			AliveCount = 0;
			UpdateCount = 0;
			DeadDescCount = 0;
			FUAFTestPassthroughAnimOp::EvalCount = 0;
		}

		inline static int32 AliveCount = 0;
		inline static int32 UpdateCount = 0;

		// The number of times that the node found its desc destroyed
		inline static int32 DeadDescCount = 0;

	private:
		// A node can keep a reference to its desc, as an overlay modifier does
		void CheckDescIsAlive() const
		{
			if (!FUAFTestNotifySpawnedModifierNodeDesc::GetLiveDescs().Contains(&Desc))
			{
				++DeadDescCount;
			}
		}

		const FUAFTestNotifySpawnedModifierNodeDesc& Desc;
		FUAFTestPassthroughAnimOp PassthroughOp;
	};

	inline FUAFAnimNodePtr FUAFTestNotifySpawnedModifierNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFTestNotifySpawnedModifierNode>(Context, *this);
	}
}

// Immediate spawn-modifier notify that spawns the test modifier above for its span duration.
UCLASS()
class UUAFTestSpawnModifierNotifyState : public UUAFSpawnModifierNotifyState
{
	GENERATED_BODY()

public:
	virtual TInstancedStruct<UE::UAF::FUAFAnimNodeDesc> MakeModifierNodeDesc(const FUAFNotifyPayload& /*InPayload*/) const override
	{
		TInstancedStruct<UE::UAF::FUAFAnimNodeDesc> Desc;
		Desc.InitializeAs<UE::UAF::FUAFTestNotifySpawnedModifierNodeDesc>();
		return Desc;
	}
};

// ---------------------------------------------------------------------------------------------
// Motion data request test types
// ---------------------------------------------------------------------------------------------

namespace UE::UAF
{
	// (1,1) op simulating an ML-driven motion source: overwrites the frame's root-motion delta
	// with an analytic value and fulfills motion-data requests with closed-form results, so tests
	// can assert exact request plumbing without authoring root-motion content.
	USTRUCT()
	struct FUAFTestMotionSourceAnimOp : public FUAFAnimOp
	{
		GENERATED_BODY()
		UAF_DECLARE_ANIMOP(FUAFTestMotionSourceAnimOp)

		FUAFTestMotionSourceAnimOp()
			: FUAFAnimOp(1, 1)
		{
			InitializeAs<FUAFTestMotionSourceAnimOp>();
		}

		virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;

		// Analytic model: root motion advances RootMotionVelocity units/second; the pose at time T
		// places every bone at PoseTranslationPerSecond * T; the curve reads CurveBase + CurveSlope * T.
		FVector RootMotionVelocity = FVector::ZeroVector;
		FVector PoseTranslationPerSecond = FVector::ZeroVector;
		float CurveBase = 0.0f;
		float CurveSlope = 0.0f;

		// Set by the node each update.
		float CurrentTime = 0.0f;
		float FrameDeltaTime = 0.0f;
		bool bFulfillRequests = true;

		// Pose-attribute requests to fulfill during evaluation, bound by the owning node.
		const FUAFPoseAttributeRequestsView* RequestsView = nullptr;

		void SetPoseAttributeRequestsView(const FUAFPoseAttributeRequestsView* InRequestsView) { RequestsView = InRequestsView; }

		inline static int32 FulfilledRequestCount = 0;
	};

	struct FUAFTestMotionSourceNode;

	// Desc for the ML-sim motion source modifier below.
	USTRUCT()
	struct FUAFTestMotionSourceNodeDesc : public FUAFModifierAnimNodeDesc
	{
		GENERATED_BODY()

		UPROPERTY()
		FVector RootMotionVelocity = FVector::ZeroVector;

		UPROPERTY()
		FVector PoseTranslationPerSecond = FVector::ZeroVector;

		UPROPERTY()
		float CurveBase = 0.0f;

		UPROPERTY()
		float CurveSlope = 0.0f;

		UPROPERTY()
		bool bFulfillRequests = true;

		virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};

	// ML-sim motion source: a modifier so it can ride a real pose (its player child), while its op
	// owns the root-motion delta and the request fulfillment. Fulfills via the provider interface -
	// The node binds the view to its op each PreUpdate; eval reads it.
	struct FUAFTestMotionSourceNode
		: FUAFModifierAnimNode
		, IUAFPoseAttributeProvider
		, IUAFNodeComponentCaches<FUAFPoseAttributeRequestComponent>
	{
		FUAFTestMotionSourceNode(FUAFAnimGraphUpdateContext& Context, const FUAFTestMotionSourceNodeDesc& InData)
			: FUAFModifierAnimNode(Context)
		{
			InitializeAs<FUAFTestMotionSourceNode>(Context);
			InitializeModifier(Context, InData);
			SourceOp.RootMotionVelocity = InData.RootMotionVelocity;
			SourceOp.PoseTranslationPerSecond = InData.PoseTranslationPerSecond;
			SourceOp.CurveBase = InData.CurveBase;
			SourceOp.CurveSlope = InData.CurveSlope;
			SourceOp.bFulfillRequests = InData.bFulfillRequests;
			SourceOp.SetDebugOwner(this);
			SetPostAnimOp(&SourceOp);
		}

		virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			FUAFModifierAnimNode::PreUpdate(Context);

			SourceOp.FrameDeltaTime = Context.GetDeltaTime();
			SourceOp.CurrentTime += Context.GetDeltaTime();

			SourceOp.SetPoseAttributeRequestsView(GetPoseAttributeRequestsView(*this));
		}

	private:
		FUAFTestMotionSourceAnimOp SourceOp;
	};

	inline FUAFAnimNodePtr FUAFTestMotionSourceNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFTestMotionSourceNode>(Context, *this);
	}

	// (1,1) op recording what the bundle carries where it sits (post-children): the root-motion
	// attribute plus the presence/value of configured named request results.
	USTRUCT()
	struct FUAFTestMotionProbeAnimOp : public FUAFAnimOp
	{
		GENERATED_BODY()
		UAF_DECLARE_ANIMOP(FUAFTestMotionProbeAnimOp)

		FUAFTestMotionProbeAnimOp()
			: FUAFAnimOp(1, 1)
		{
			InitializeAs<FUAFTestMotionProbeAnimOp>();
		}

		virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;

		// Probe configuration (set by tests).
		inline static FName ProbeBoneName;
		inline static FName ProbeTransformName;
		inline static FName ProbeFloatName;

		// Probe recordings.
		inline static int32 EvalCount = 0;
		inline static TArray<FTransform> RootMotionPerEval;
		inline static bool bLastBoneFound = false;
		inline static FTransform LastBoneValue;
		inline static bool bLastTransformFound = false;
		inline static FTransform LastTransformValue;
		inline static bool bLastFloatFound = false;
		inline static float LastFloatValue = 0.0f;

		static void ResetProbe()
		{
			ProbeBoneName = ProbeTransformName = ProbeFloatName = NAME_None;
			EvalCount = 0;
			RootMotionPerEval.Reset();
			bLastBoneFound = false;
			LastBoneValue = FTransform::Identity;
			bLastTransformFound = false;
			LastTransformValue = FTransform::Identity;
			bLastFloatFound = false;
			LastFloatValue = 0.0f;
		}
	};

	struct FUAFTestMotionRequestProbeNode;

	// Desc for the requester/probe modifier below.
	USTRUCT()
	struct FUAFTestMotionRequestProbeNodeDesc : public FUAFModifierAnimNodeDesc
	{
		GENERATED_BODY()

		virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};

	// Requester + probe: registers the test-configured requests (anchored at itself, scoping its
	// child subtree) and records what arrives back in the bundle after its subtree evaluated.
	struct FUAFTestMotionRequestProbeNode
		: FUAFModifierAnimNode
		, IUAFNodeComponentCaches<FUAFPoseAttributeRequestComponent>
	{
		FUAFTestMotionRequestProbeNode(FUAFAnimGraphUpdateContext& Context, const FUAFTestMotionRequestProbeNodeDesc& InData)
			: FUAFModifierAnimNode(Context)
		{
			InitializeAs<FUAFTestMotionRequestProbeNode>(Context);
			InitializeModifier(Context, InData);
			ProbeOp.SetDebugOwner(this);
			SetPostAnimOp(&ProbeOp);

			if (FUAFPoseAttributeRequestComponent* RequestComponent = GetCachedComponent<FUAFPoseAttributeRequestComponent>())
			{
				for (const FInstancedStruct& Request : RequestsToPost)
				{
					RequestOwner.AddRequest(*RequestComponent, this, FInstancedStruct(Request));
				}
			}
		}

		// Requests each instance registers over its child subtree, set by tests before the graph builds.
		inline static TArray<FInstancedStruct> RequestsToPost;

	private:
		FUAFTestMotionProbeAnimOp ProbeOp;
		FUAFPoseAttributeRequestOwner RequestOwner;
	};

	inline FUAFAnimNodePtr FUAFTestMotionRequestProbeNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFTestMotionRequestProbeNode>(Context, *this);
	}
}
