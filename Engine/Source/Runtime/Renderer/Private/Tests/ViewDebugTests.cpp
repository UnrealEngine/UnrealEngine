// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewDebug.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

// The primitive debugger lists a primitive under its actor's name, and under the component's own name when its owner isn't an actor.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FViewDebugOwnerNameTest, "System.Renderer.ViewDebug.OwnerName", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FViewDebugOwnerNameTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<AActor> Actor(NewObject<AActor>(GetTransientPackage()));
	TStrongObjectPtr<UStaticMeshComponent> Component(NewObject<UStaticMeshComponent>(GetTransientPackage()));

	FViewDebugInfo::FPrimitiveInfo Primitive;
	Primitive.ComponentInterface = Component->GetPrimitiveComponentInterface();

	Primitive.Owner = Actor.Get();
	TestEqual(TEXT("A primitive of an actor has the actor's name"), Primitive.GetOwnerName(), Actor->GetName());

	Primitive.Owner = GetTransientPackage();
	TestEqual(TEXT("A primitive of another object has the component's name"), Primitive.GetOwnerName(), Component->GetName());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
