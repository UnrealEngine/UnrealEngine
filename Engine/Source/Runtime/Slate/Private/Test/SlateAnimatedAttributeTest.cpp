// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Framework/Animation/AnimatedAttribute.h"

// Tests for animated attributes (Framework/Animation).

namespace UE::Slate::Test::AnimatedAttribute
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;
}

// FAnimatedAttributeManager::Tick iterated the registered attributes by reference and dereferenced Pin() unchecked,
// while a tick can run user code that destroys other attributes or registers new ones.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateAnimatedAttributeManagerTickReentrancyTest, "Slate.Animation.AnimatedAttributeManager.TickReentrancy", UE::Slate::Test::AnimatedAttribute::TestFlags)
bool FSlateAnimatedAttributeManagerTickReentrancyTest::RunTest(const FString& Parameters)
{
	using FFloatAttribute = TAnimatedAttribute<float>;
	const TEasingAttributeInterpolator<float>::FSettings Settings(EEasingInterpolatorType::Linear, 1.0f);

	TSharedPtr<FFloatAttribute> Victim;
	TArray<TSharedRef<FFloatAttribute>> Spawned;
	bool bGetterRan = false;

	TSharedRef<FFloatAttribute> First = FFloatAttribute::CreateWithGetter(Settings, FFloatAttribute::FGetter::CreateLambda([&]()
	{
		if (!bGetterRan && Victim.IsValid())
		{
			bGetterRan = true;
			// Destroy an attribute that is registered after this one and register many new ones (reallocating the manager's array).
			Victim.Reset();
			for (int32 Index = 0; Index < 64; ++Index)
			{
				Spawned.Add(FFloatAttribute::Create(Settings, 0.f));
			}
		}
		return 1.f;
	}), TOptional<float>(0.f));
	Victim = FFloatAttribute::Create(Settings, 0.f);

	FAnimatedAttributeManager::Get().Tick(0.1f);

	TestTrue(TEXT("The getter ran during the manager tick"), bGetterRan);
	TestEqual(TEXT("New attributes were created during the tick"), Spawned.Num(), 64);

	// A second tick must also be safe (stale entries are removed, new ones are ticked).
	FAnimatedAttributeManager::Get().Tick(0.1f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
