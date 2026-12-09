// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "CQTest.h"

#include "AnimNextExecuteContext.h"
#include "AnimNode/RigUnit_UAFGetIsBlendingOut.h"
#include "AnimNode/RigUnit_UAFGetPlayRate.h"
#include "AnimNode/RigUnit_UAFGetTargetPhase.h"
#include "AnimNode/RigUnit_UAFGetTotalWeight.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

namespace
{

constexpr float UpdateContextFrameDelta = 0.1f;

template<typename UnitType>
UnitType ExecuteUpdateContextUnit()
{
	UnitType Unit;
	FAnimNextExecuteContext ExecuteContext;
	Unit.Execute(ExecuteContext);
	return Unit;
}

} // namespace

TEST_CLASS(FUAFUpdateContextRigUnitTests, "Animation.UAF.Functional")
{
	TEST_METHOD(OutsideUpdate_AllReturnDefaultsAndInvalid)
	{
		const FRigUnit_UAFGetIsBlendingOut IsBlendingOut = ExecuteUpdateContextUnit<FRigUnit_UAFGetIsBlendingOut>();
		ASSERT_THAT(IsFalse(IsBlendingOut.bValid));
		ASSERT_THAT(IsFalse(IsBlendingOut.bIsBlendingOut));

		const FRigUnit_UAFGetTotalWeight TotalWeight = ExecuteUpdateContextUnit<FRigUnit_UAFGetTotalWeight>();
		ASSERT_THAT(IsFalse(TotalWeight.bValid));
		ASSERT_THAT(IsNear(TotalWeight.TotalWeight, 0.0f, UE_KINDA_SMALL_NUMBER));

		const FRigUnit_UAFGetTargetPhase TargetPhase = ExecuteUpdateContextUnit<FRigUnit_UAFGetTargetPhase>();
		ASSERT_THAT(IsFalse(TargetPhase.bValid));
		ASSERT_THAT(IsFalse(TargetPhase.bHasTargetPhase));
		ASSERT_THAT(IsNear(TargetPhase.TargetPhase, 0.0f, UE_KINDA_SMALL_NUMBER));

		const FRigUnit_UAFGetPlayRate PlayRate = ExecuteUpdateContextUnit<FRigUnit_UAFGetPlayRate>();
		ASSERT_THAT(IsFalse(PlayRate.bValid));
		ASSERT_THAT(IsNear(PlayRate.PlayRate, 1.0f, UE_KINDA_SMALL_NUMBER));
	}

	TEST_METHOD(DuringUpdate_WithNothingPushed_ReturnsTheRootState)
	{
		UE::UAF::FUAFAnimNodeReferenceCollector GCReferences;
		UE::UAF::FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, UpdateContextFrameDelta);

		const FRigUnit_UAFGetIsBlendingOut IsBlendingOut = ExecuteUpdateContextUnit<FRigUnit_UAFGetIsBlendingOut>();
		ASSERT_THAT(IsTrue(IsBlendingOut.bValid));
		ASSERT_THAT(IsFalse(IsBlendingOut.bIsBlendingOut));

		const FRigUnit_UAFGetTotalWeight TotalWeight = ExecuteUpdateContextUnit<FRigUnit_UAFGetTotalWeight>();
		ASSERT_THAT(IsTrue(TotalWeight.bValid));
		ASSERT_THAT(IsNear(TotalWeight.TotalWeight, 1.0f, UE_KINDA_SMALL_NUMBER));

		// No syncing parent, so the update runs but holds no target phase.
		const FRigUnit_UAFGetTargetPhase TargetPhase = ExecuteUpdateContextUnit<FRigUnit_UAFGetTargetPhase>();
		ASSERT_THAT(IsTrue(TargetPhase.bValid));
		ASSERT_THAT(IsFalse(TargetPhase.bHasTargetPhase));
		ASSERT_THAT(IsNear(TargetPhase.TargetPhase, 0.0f, UE_KINDA_SMALL_NUMBER));

		const FRigUnit_UAFGetPlayRate PlayRate = ExecuteUpdateContextUnit<FRigUnit_UAFGetPlayRate>();
		ASSERT_THAT(IsTrue(PlayRate.bValid));
		ASSERT_THAT(IsNear(PlayRate.PlayRate, 1.0f, UE_KINDA_SMALL_NUMBER));
	}

	TEST_METHOD(UnderPushedState_EachReadsItsOwnStack)
	{
		UE::UAF::FUAFAnimNodeReferenceCollector GCReferences;
		UE::UAF::FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, UpdateContextFrameDelta);

		// Each stack holds a distinct value other than its default, so a unit that reads the wrong stack fails.
		Context.PushIsBlendingOut(true);
		Context.PushRelativeWeight(0.5f);
		Context.PushPlayRate(2.0f);
		Context.SetTargetPhase(0.4f);

		const FRigUnit_UAFGetIsBlendingOut IsBlendingOut = ExecuteUpdateContextUnit<FRigUnit_UAFGetIsBlendingOut>();
		const FRigUnit_UAFGetTotalWeight TotalWeight = ExecuteUpdateContextUnit<FRigUnit_UAFGetTotalWeight>();
		const FRigUnit_UAFGetTargetPhase TargetPhase = ExecuteUpdateContextUnit<FRigUnit_UAFGetTargetPhase>();
		const FRigUnit_UAFGetPlayRate PlayRate = ExecuteUpdateContextUnit<FRigUnit_UAFGetPlayRate>();

		Context.ClearTargetPhase();
		Context.PopPlayRate();
		Context.PopWeight();
		Context.PopIsBlendingOut();

		ASSERT_THAT(IsTrue(IsBlendingOut.bValid));
		ASSERT_THAT(IsTrue(IsBlendingOut.bIsBlendingOut));

		ASSERT_THAT(IsTrue(TotalWeight.bValid));
		ASSERT_THAT(IsNear(TotalWeight.TotalWeight, 0.5f, UE_KINDA_SMALL_NUMBER));

		ASSERT_THAT(IsTrue(TargetPhase.bValid));
		ASSERT_THAT(IsTrue(TargetPhase.bHasTargetPhase));
		ASSERT_THAT(IsNear(TargetPhase.TargetPhase, 0.4f, UE_KINDA_SMALL_NUMBER));

		ASSERT_THAT(IsTrue(PlayRate.bValid));
		ASSERT_THAT(IsNear(PlayRate.PlayRate, 2.0f, UE_KINDA_SMALL_NUMBER));
	}

	TEST_METHOD(IsBlendingOut_UnderANestedBlendIn_StaysTrue)
	{
		UE::UAF::FUAFAnimNodeReferenceCollector GCReferences;
		UE::UAF::FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, UpdateContextFrameDelta);

		// The flag is sticky, so a pose inside a blending out pose blends out as well.
		Context.PushIsBlendingOut(true);
		Context.PushIsBlendingOut(false);
		const FRigUnit_UAFGetIsBlendingOut Unit = ExecuteUpdateContextUnit<FRigUnit_UAFGetIsBlendingOut>();
		Context.PopIsBlendingOut();
		Context.PopIsBlendingOut();

		ASSERT_THAT(IsTrue(Unit.bValid));
		ASSERT_THAT(IsTrue(Unit.bIsBlendingOut));
	}

	TEST_METHOD(TotalWeight_UnderNestedWeights_MultipliesAndHonorsAbsolute)
	{
		UE::UAF::FUAFAnimNodeReferenceCollector GCReferences;
		UE::UAF::FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, UpdateContextFrameDelta);

		Context.PushRelativeWeight(0.5f);
		Context.PushRelativeWeight(0.5f);
		const FRigUnit_UAFGetTotalWeight Relative = ExecuteUpdateContextUnit<FRigUnit_UAFGetTotalWeight>();

		// The absolute weight replaces the product above it, and later relative weights multiply into it.
		Context.PushAbsoluteWeight(0.8f);
		Context.PushRelativeWeight(0.5f);
		const FRigUnit_UAFGetTotalWeight Absolute = ExecuteUpdateContextUnit<FRigUnit_UAFGetTotalWeight>();

		Context.PopWeight();
		Context.PopWeight();
		Context.PopWeight();
		Context.PopWeight();

		ASSERT_THAT(IsNear(Relative.TotalWeight, 0.25f, UE_KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsNear(Absolute.TotalWeight, 0.4f, UE_KINDA_SMALL_NUMBER));
	}

	TEST_METHOD(TargetPhase_AfterClear_HasNoTargetPhase)
	{
		UE::UAF::FUAFAnimNodeReferenceCollector GCReferences;
		UE::UAF::FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, UpdateContextFrameDelta);

		Context.SetTargetPhase(0.4f);
		Context.ClearTargetPhase();
		const FRigUnit_UAFGetTargetPhase Unit = ExecuteUpdateContextUnit<FRigUnit_UAFGetTargetPhase>();

		ASSERT_THAT(IsTrue(Unit.bValid));
		ASSERT_THAT(IsFalse(Unit.bHasTargetPhase));
		ASSERT_THAT(IsNear(Unit.TargetPhase, 0.0f, UE_KINDA_SMALL_NUMBER));
	}

	TEST_METHOD(PlayRate_UnderNestedRatesWithZeroDelta_ReturnsTheProduct)
	{
		UE::UAF::FUAFAnimNodeReferenceCollector GCReferences;
		UE::UAF::FUAFAnimGraphUpdateContext Context(nullptr, nullptr, GCReferences, 0.0f);

		// With a zero delta time, scaled divided by unscaled delta time is undefined, but the play rate still reads.
		Context.PushPlayRate(2.0f);
		Context.PushPlayRate(0.25f);
		const FRigUnit_UAFGetPlayRate Unit = ExecuteUpdateContextUnit<FRigUnit_UAFGetPlayRate>();
		Context.PopPlayRate();
		Context.PopPlayRate();

		ASSERT_THAT(IsTrue(Unit.bValid));
		ASSERT_THAT(IsNear(Unit.PlayRate, 0.5f, UE_KINDA_SMALL_NUMBER));
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
