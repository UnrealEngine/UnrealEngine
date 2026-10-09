// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestHarness.h"

#include "Animation/Skeleton.h"
#include "EngineLogs.h"
#include "Misc/CString.h"
#include "Misc/MemStack.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "ReferenceSkeleton.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonLabelBinding.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/AnimOps/UAFPopAndCachePoseAnimOp.h"
#include "UAF/AnimOps/UAFPushCachedPoseAnimOp.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include <atomic>
#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::Tests::PushCachedPose
{
	// An evaluator bound to a transient one bone skeleton
	struct FEvaluatorFixture
	{
		TStrongObjectPtr<USkeleton> Skeleton;
		TStrongObjectPtr<UAbstractSkeletonSetBinding> Binding;
		TStrongObjectPtr<UAbstractSkeletonLabelBinding> LabelBinding;
		TUniquePtr<FUAFAnimOpValueEvaluator> Evaluator;

		bool Setup()
		{
			Skeleton.Reset(NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient));
			{
				FReferenceSkeletonModifier Modifier(Skeleton.Get());
				Modifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
			}

			Binding.Reset(NewObject<UAbstractSkeletonSetBinding>(GetTransientPackage(), NAME_None, RF_Transient));
			if (!Binding->SetSkeleton(Skeleton.Get()))
			{
				return false;
			}

			LabelBinding.Reset(NewObject<UAbstractSkeletonLabelBinding>(GetTransientPackage(), NAME_None, RF_Transient));
			return ResetEvaluator();
		}

		// Starts a new evaluation, which has no cached poses
		bool ResetEvaluator()
		{
			TOptional<FUAFAnimOpValueEvaluationContext> RootContext = FUAFAnimOpValueEvaluationContext::Create(Binding.Get(), LabelBinding.Get(), nullptr, NAME_None);
			if (!RootContext.IsSet())
			{
				return false;
			}

			Evaluator = MakeUnique<FUAFAnimOpValueEvaluator>(nullptr, MoveTemp(*RootContext), 0);
			return true;
		}

		void CachePose(FName PoseName)
		{
			FPoseValueBundleStack Bundle(Evaluator->GetActiveNamedSet());
			Bundle.InitPoseWithValueSpace(FValueSpace(EValueSpaceType::Local));
			Evaluator->GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(MoveTemp(Bundle)));

			FUAFPopAndCachePoseAnimOp CacheOp;
			CacheOp.SetCachedPoseName(PoseName);
			CacheOp.EvaluateValues(*Evaluator);
		}

		// Whether the op pushed the ref pose fallback, pops what it pushed
		bool PopIsRefPose()
		{
			REQUIRE(Evaluator->GetEvaluationStack().Num() == 1);
			const FPoseValueBundleCoWRef Pushed = Evaluator->GetEvaluationStack().Pop();
			return Pushed.Get().IsEmpty();
		}
	};

	// Counts the op's missing cached pose warnings while in scope
	class FScopedMissingCachedPoseWarningCounter : public FOutputDevice
	{
	public:
		FScopedMissingCachedPoseWarningCounter()
		{
			GLog->AddOutputDevice(this);
		}

		virtual ~FScopedMissingCachedPoseWarningCounter() override
		{
			GLog->RemoveOutputDevice(this);
		}

		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (Category == LogAnimation.GetCategoryName() && Verbosity == ELogVerbosity::Warning && FCString::Strstr(Message, TEXT("No pose is cached under")) != nullptr)
			{
				++NumWarnings;
			}
		}

		virtual bool CanBeUsedOnAnyThread() const override
		{
			return true;
		}

		int32 GetNumWarnings() const
		{
			GLog->Flush();
			return NumWarnings;
		}

	private:
		std::atomic<int32> NumWarnings = 0;
	};
}

using namespace UE::UAF;
using namespace UE::UAF::Tests::PushCachedPose;

TEST_CASE("FUAFPushCachedPoseAnimOp.PushesCachedPose", "[UAF][UAFAnimNode][unit][MustPass]")
{
	// FPoseValueBundleStack allocates from the thread's MemStack, which requires a live mark
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FScopedMissingCachedPoseWarningCounter WarningCounter;

	Fixture.CachePose("TestCachedPose");

	FUAFPushCachedPoseAnimOp PushOp;
	PushOp.SetCachedPoseName("TestCachedPose");
	PushOp.EvaluateValues(*Fixture.Evaluator);

	CHECK_FALSE(Fixture.PopIsRefPose());
	CHECK(WarningCounter.GetNumWarnings() == 0);
}

TEST_CASE("FUAFPushCachedPoseAnimOp.MissingCachedPosePushesRefPoseAndWarnsOnce", "[UAF][UAFAnimNode][unit][MustPass]")
{
	// A pose nothing cached, e.g. from a pruned cache only layer -> the ref pose, with one warning however
	// many evaluations it stays missing
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FScopedMissingCachedPoseWarningCounter WarningCounter;

	FUAFPushCachedPoseAnimOp PushOp;
	PushOp.SetCachedPoseName("TestCachedPose");

	PushOp.EvaluateValues(*Fixture.Evaluator);
	CHECK(Fixture.PopIsRefPose());

	REQUIRE(Fixture.ResetEvaluator());
	PushOp.EvaluateValues(*Fixture.Evaluator);
	CHECK(Fixture.PopIsRefPose());

	CHECK(WarningCounter.GetNumWarnings() == 1);
}

TEST_CASE("FUAFPushCachedPoseAnimOp.CachedPoseMissingAgainWarnsAgain", "[UAF][UAFAnimNode][unit][MustPass]")
{
	// A pose that goes missing, is cached again, then goes missing again -> warns each time it goes missing
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FScopedMissingCachedPoseWarningCounter WarningCounter;

	FUAFPushCachedPoseAnimOp PushOp;
	PushOp.SetCachedPoseName("TestCachedPose");

	PushOp.EvaluateValues(*Fixture.Evaluator);
	CHECK(Fixture.PopIsRefPose());

	REQUIRE(Fixture.ResetEvaluator());
	Fixture.CachePose("TestCachedPose");
	PushOp.EvaluateValues(*Fixture.Evaluator);
	CHECK_FALSE(Fixture.PopIsRefPose());

	REQUIRE(Fixture.ResetEvaluator());
	PushOp.EvaluateValues(*Fixture.Evaluator);
	CHECK(Fixture.PopIsRefPose());

	CHECK(WarningCounter.GetNumWarnings() == 2);
}

TEST_CASE("FUAFPushCachedPoseAnimOp.UnsetNameDoesNotWarn", "[UAF][UAFAnimNode][unit][MustPass]")
{
	// No cached pose name -> the ref pose without a warning, the layer compile already reports an unset name
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FScopedMissingCachedPoseWarningCounter WarningCounter;

	FUAFPushCachedPoseAnimOp PushOp;
	PushOp.EvaluateValues(*Fixture.Evaluator);

	CHECK(Fixture.PopIsRefPose());
	CHECK(WarningCounter.GetNumWarnings() == 0);
}
