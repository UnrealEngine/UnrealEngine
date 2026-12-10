// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTF_GFPStateObjectTests.h"
#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "GameFeatureTypes.h"
#include "GameFeaturesSubsystem.h"
#include "HAL/IConsoleManager.h"
#include "MTF_GFPTransientFixtures.h"
#include "Tests/GameFeatureStateObjectTesting.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTF_GFPStateObjectTests)

namespace UE::GameFeatures::MTF
{
	static const TCHAR* TransientStateObjectsCVarName = TEXT("GameFeaturePlugin.TransientStateObjects");

	// Tags the value the tests force at SetByTemp, a priority that keeps one value per tag, so unsetting it removes only that value
	static const FName CVarTag(TEXT("GameFeaturesTests.StateObjectTests"));

	// Up and down again, so every state is entered and left at least once, and some of them twice
	static constexpr EGameFeatureTargetState UpAndDownSteps[] =
	{
		EGameFeatureTargetState::Active,
		EGameFeatureTargetState::Registered,
		EGameFeatureTargetState::Loaded,
		EGameFeatureTargetState::Active,
		EGameFeatureTargetState::Installed,
		EGameFeatureTargetState::Registered,
	};

	// Starts and ends at the lowest target state, so every state above it is visited only by this plugin, not by a fresh one
	static constexpr EGameFeatureTargetState InstalledRoundTripSteps[] =
	{
		EGameFeatureTargetState::Installed,
		EGameFeatureTargetState::Active,
		EGameFeatureTargetState::Loaded,
		EGameFeatureTargetState::Registered,
		EGameFeatureTargetState::Active,
		EGameFeatureTargetState::Installed,
	};
}

void UMTFGFPSO_StateObjectTestBase::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	using namespace UE::GameFeatures::MTF;

	IConsoleVariable* TransientStateObjectsCVar = IConsoleManager::Get().FindConsoleVariable(TransientStateObjectsCVarName);
	TEST_REQUIRE_TRUE(TEXT("GameFeaturePlugin.TransientStateObjects exists"), TransientStateObjectsCVar != nullptr);

	FixtureName = NewFixtureName();
	FixtureURL = CreateFixture(FixtureName, MakeLeafDescriptor());
	TEST_REQUIRE_FALSE(TEXT("Fixture URL was produced"), FixtureURL.IsEmpty());

	// The mode is read when a fixture's state machine is created, by its first transition. Nothing after this point may fail fatally,
	// as that skips Teardown, which restores the settings.
	TransientStateObjectsCVar->Set(UseTransientStateObjects(), ECVF_SetByTemp, CVarTag);
	UE::GameFeatures::Testing::SetZeroFillStateObjects(!UseTransientStateObjects());
	bForcedSettings = true;

	// A value set with a higher priority, such as from the console, wins over this one
	if (TransientStateObjectsCVar->GetBool() != UseTransientStateObjects())
	{
		AddError(TEXT("GameFeaturePlugin.TransientStateObjects could not be forced, as it was set from the console"));
		return;
	}

	++PendingOperations;
	DriveToStep(0);
#else
	MarkSkipped(TEXT("Transient game feature fixtures require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

TConstArrayView<EGameFeatureTargetState> UMTFGFPSO_StateObjectTestBase::GetSteps() const
{
	return UE::GameFeatures::MTF::UpAndDownSteps;
}

void UMTFGFPSO_StateObjectTestBase::RunOnNextTick(TFunction<void()> Callback)
{
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [Callback = MoveTemp(Callback)](float)
	{
		Callback();
		return false;
	}));
}

void UMTFGFPSO_StateObjectTestBase::DriveToStep(int32 StepIndex)
{
	const TConstArrayView<EGameFeatureTargetState> Steps = GetSteps();
	if (!Steps.IsValidIndex(StepIndex))
	{
		--PendingOperations;
		return;
	}

	const EGameFeatureTargetState TargetState = Steps[StepIndex];
	UGameFeaturesSubsystem::Get().ChangeGameFeatureTargetState(FixtureURL, TargetState, FGameFeaturePluginChangeStateComplete::CreateWeakLambda(this, [this, StepIndex, TargetState](const UE::GameFeatures::FResult& Result)
	{
		TEST_ASSERT_FALSE(*FString::Printf(TEXT("Fixture reaches %s"), *LexToString(TargetState)), Result.HasError());
		if (Result.HasError())
		{
			--PendingOperations;
			return;
		}

		RunOnNextTick([this, StepIndex, TargetState]()
		{
			CheckSettledStateObjects(TargetState, [this, StepIndex]()
			{
				DriveToStep(StepIndex + 1);
			});
		});
	}));
}

void UMTFGFPSO_StateObjectTestBase::Teardown_Implementation(UModularTestSuite* Suite)
{
	RestoreSettings();
	Super::Teardown_Implementation(Suite);
}

void UMTFGFPSO_StateObjectTestBase::RestoreSettings()
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	if (!bForcedSettings)
	{
		return;
	}

	bForcedSettings = false;
	UE::GameFeatures::Testing::SetZeroFillStateObjects(false);
	if (IConsoleVariable* TransientStateObjectsCVar = IConsoleManager::Get().FindConsoleVariable(UE::GameFeatures::MTF::TransientStateObjectsCVarName))
	{
		TransientStateObjectsCVar->Unset(ECVF_SetByTemp, UE::GameFeatures::MTF::CVarTag);
	}
#endif
}

void UMTFGFPSO_SettledMachineHoldsNoStateObjects::CheckSettledStateObjects(EGameFeatureTargetState TargetState, TFunction<void()> Continue)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	int32 NumStateObjects = 0;
	const bool bFoundMachine = UE::GameFeatures::Testing::ForEachStateObject(FixtureName, [&NumStateObjects](EGameFeaturePluginState, TConstArrayView<uint8>)
	{
		++NumStateObjects;
	});

	TEST_ASSERT_TRUE(*FString::Printf(TEXT("Fixture's state machine exists once settled at %s"), *LexToString(TargetState)), bFoundMachine);
	TEST_ASSERT_EQUAL_INT(*FString::Printf(TEXT("No state objects held once settled at %s"), *LexToString(TargetState)), NumStateObjects, 0);
#endif
	Continue();
}

TConstArrayView<EGameFeatureTargetState> UMTFGFPSO_StateObjectsKeepNoResidueAfterTransition::GetSteps() const
{
	return UE::GameFeatures::MTF::InstalledRoundTripSteps;
}

void UMTFGFPSO_StateObjectsKeepNoResidueAfterTransition::CheckSettledStateObjects(EGameFeatureTargetState TargetState, TFunction<void()> Continue)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	using namespace UE::GameFeatures::MTF;

	// A later visit to a state resets it in BeginState, so residue only shows until then: compare at every target state, not just the last
	const FString FreshFixtureName = NewFixtureName();
	const FString FreshFixtureURL = CreateFixture(FreshFixtureName, MakeLeafDescriptor());
	if (FreshFixtureURL.IsEmpty())
	{
		Continue();
		return;
	}

	UGameFeaturesSubsystem::Get().ChangeGameFeatureTargetState(FreshFixtureURL, TargetState, FGameFeaturePluginChangeStateComplete::CreateWeakLambda(this, [this, FreshFixtureName, TargetState, Continue = MoveTemp(Continue)](const UE::GameFeatures::FResult& Result)
	{
		TEST_ASSERT_FALSE(*FString::Printf(TEXT("Fresh fixture reaches %s"), *LexToString(TargetState)), Result.HasError());
		if (Result.HasError())
		{
			Continue();
			return;
		}

		RunOnNextTick([this, FreshFixtureName, TargetState, Continue]()
		{
			CompareWithFreshFixture(FreshFixtureName, TargetState);
			Continue();
		});
	}));
#else
	Continue();
#endif
}

void UMTFGFPSO_StateObjectsKeepNoResidueAfterTransition::CompareWithFreshFixture(const FString& FreshFixtureName, EGameFeatureTargetState TargetState)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	using UE::GameFeatures::Testing::ForEachStateObject;

	TMap<EGameFeaturePluginState, TArray<uint8>> FreshStates;
	ForEachStateObject(FreshFixtureName, [&FreshStates](EGameFeaturePluginState State, TConstArrayView<uint8> StateBytes)
	{
		FreshStates.Add(State, TArray<uint8>(StateBytes));
	});

	int32 NumComparedBytes = 0;
	int32 NumCycledStates = 0;
	const FString TargetStateName = LexToString(TargetState);
	ForEachStateObject(FixtureName, [this, &FreshStates, &NumComparedBytes, &NumCycledStates, &TargetStateName](EGameFeaturePluginState State, TConstArrayView<uint8> StateBytes)
	{
		++NumCycledStates;

		const TArray<uint8>* FreshBytes = FreshStates.Find(State);
		if (!FreshBytes)
		{
			AddError(FString::Printf(TEXT("At %s, the %s state object exists only on the plugin that went up and down"), *TargetStateName, *UE::GameFeatures::ToString(State)));
			return;
		}

		if (FreshBytes->Num() != StateBytes.Num())
		{
			AddError(FString::Printf(TEXT("At %s, the %s state objects differ in size: %d bytes against %d on the fresh plugin"), *TargetStateName, *UE::GameFeatures::ToString(State), StateBytes.Num(), FreshBytes->Num()));
			return;
		}

		int32 FirstDifferentByte = INDEX_NONE;
		int32 NumDifferentBytes = 0;
		for (int32 ByteIndex = 0; ByteIndex < StateBytes.Num(); ++ByteIndex)
		{
			if (StateBytes[ByteIndex] != (*FreshBytes)[ByteIndex])
			{
				FirstDifferentByte = FirstDifferentByte == INDEX_NONE ? ByteIndex : FirstDifferentByte;
				++NumDifferentBytes;
			}
		}
		NumComparedBytes += StateBytes.Num();

		if (NumDifferentBytes > 0)
		{
			AddError(FString::Printf(TEXT("At %s, the %s state object kept data from its transitions: %d of its %d member bytes differ from a fresh plugin's, the first at member byte %d"),
				*TargetStateName, *UE::GameFeatures::ToString(State), NumDifferentBytes, StateBytes.Num(), FirstDifferentByte));
		}
	});

	TEST_ASSERT_EQUAL_INT(*FString::Printf(TEXT("Every state object is kept at %s with transient state objects off"), *TargetStateName), NumCycledStates, static_cast<int32>(EGameFeaturePluginState::MAX));
	TEST_ASSERT_EQUAL_INT(*FString::Printf(TEXT("The fresh plugin holds the same state objects at %s"), *TargetStateName), FreshStates.Num(), NumCycledStates);
	TEST_ASSERT_TRUE(TEXT("Some state objects have members, so state members were compared"), NumComparedBytes > 0);
#endif
}
