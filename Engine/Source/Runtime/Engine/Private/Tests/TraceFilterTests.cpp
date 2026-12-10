// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/AnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "TraceFilter.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS && TRACE_FILTERING_ENABLED

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTraceFilterOwnerFilteredOutTest, "System.Engine.TraceFilter.OwnerFilteredOut", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FTraceFilterOwnerFilteredOutTest::RunTest(const FString& Parameters)
{
	AActor* Actor = NewObject<AActor>(GetTransientPackage());
	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(Actor);
	UAnimInstance* AnimInstance = NewObject<UAnimInstance>(Component);

	TestTrue(TEXT("The component is traceable while its owner is"), CAN_TRACE_OBJECT(Component));
	TestTrue(TEXT("The anim instance is traceable while its owner is"), CAN_TRACE_OBJECT(AnimInstance));

	SET_OBJECT_TRACEABLE(Actor, false);
	ON_SCOPE_EXIT
	{
		SET_OBJECT_TRACEABLE(Actor, true);
	};

	TestFalse(TEXT("The actor is not traceable"), CAN_TRACE_OBJECT(Actor));
	TestFalse(TEXT("The component of a filtered-out actor is not traceable"), CAN_TRACE_OBJECT(Component));
	TestFalse(TEXT("The anim instance of a filtered-out actor is not traceable"), CAN_TRACE_OBJECT(AnimInstance));
	return true;
}

#endif
