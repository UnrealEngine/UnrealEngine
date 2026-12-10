// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ActiveSound.h"
#include "Sound/SoundNodeRandom.h"
#include "UObject/Package.h"

namespace SoundNodeRandomTest
{
	// ChooseNodeIndex never dereferences ChildNodes, so null entries stand in for children.
	void TestChoosesInRange(FAutomationTestBase& Test, const TArray<bool>& HasBeenUsed)
	{
		USoundNodeRandom* Node = NewObject<USoundNodeRandom>(GetTransientPackage());
		Node->ChildNodes.SetNum(3);
		Node->Weights = { 1.0f, 1.0f, 1.0f };
		Node->HasBeenUsed = HasBeenUsed;
		Node->NumRandomUsed = 0;
		Node->bRandomizeWithoutReplacement = true;

		FActiveSound ActiveSound;
		for (int32 Call = 0; Call < 30; ++Call)
		{
			const int32 NodeIndex = Node->ChooseNodeIndex(ActiveSound);
			Test.TestTrue(*FString::Printf(TEXT("Call %d returns an index in range (%d)"), Call, NodeIndex), Node->ChildNodes.IsValidIndex(NodeIndex));
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSoundNodeRandomEmptyUsedFlagsTest,
	"System.Engine.Audio.SoundNodeRandom.ChooseNodeIndex.EmptyUsedFlags",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSoundNodeRandomEmptyUsedFlagsTest::RunTest(const FString& Parameters)
{
	SoundNodeRandomTest::TestChoosesInRange(*this, {});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSoundNodeRandomShortUsedFlagsTest,
	"System.Engine.Audio.SoundNodeRandom.ChooseNodeIndex.ShortUsedFlags",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSoundNodeRandomShortUsedFlagsTest::RunTest(const FString& Parameters)
{
	SoundNodeRandomTest::TestChoosesInRange(*this, { false });
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
