// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Misc/AutomationTest.h"
#include "ObjectPropertyNode.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObjectPropertyNodeOverrideTest,
	"PropertyEditor.ObjectPropertyNode.DisplayClassOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FObjectPropertyNodeOverrideTest::RunTest(const FString& Parameters)
{
	// A valid ancestor narrows the enumerated class.
	{
		TSharedRef<FObjectPropertyNode> Node = MakeShared<FObjectPropertyNode>();
		Node->AddObject(APawn::StaticClass()->GetDefaultObject());
		Node->SetDisplayClassOverride(AActor::StaticClass());

		FPropertyNodeInitParams InitParams;
		Node->InitNode(InitParams);

		TestEqual(TEXT("Override to an ancestor narrows BaseClass"),
			Node->GetObjectBaseClass(), AActor::StaticClass());
	}

	// A non-ancestor is rejected; BaseClass keeps the real class.
	{
		TSharedRef<FObjectPropertyNode> Node = MakeShared<FObjectPropertyNode>();
		Node->AddObject(AActor::StaticClass()->GetDefaultObject());
		Node->SetDisplayClassOverride(APawn::StaticClass());

		FPropertyNodeInitParams InitParams;
		Node->InitNode(InitParams);

		TestEqual(TEXT("Non-ancestor override is ignored"),
			Node->GetObjectBaseClass(), AActor::StaticClass());
	}

	// No override reproduces prior behaviour exactly.
	{
		TSharedRef<FObjectPropertyNode> Node = MakeShared<FObjectPropertyNode>();
		Node->AddObject(APawn::StaticClass()->GetDefaultObject());

		FPropertyNodeInitParams InitParams;
		Node->InitNode(InitParams);

		TestEqual(TEXT("No override leaves the real class"),
			Node->GetObjectBaseClass(), APawn::StaticClass());
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
