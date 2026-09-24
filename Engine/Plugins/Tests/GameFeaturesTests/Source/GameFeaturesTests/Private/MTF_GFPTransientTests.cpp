// Copyright Epic Games, Inc. All Rights Reserved.

#include "MTF_GFPTransientTests.h"
#include "Dom/JsonValue.h"
#include "GameFeaturesSubsystem.h"
#include "GameFeaturesSubsystemSettings.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Text.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PluginDescriptor.h"
#include "Tests/TransientPlugin.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTF_GFPTransientTests)

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
namespace
{
	using UE::Projects::Testing::FTransientPluginRegistry;

	FPluginDescriptor MakeGameFeatureDescriptor()
	{
		FPluginDescriptor Descriptor;
		Descriptor.bExplicitlyLoaded = true;
		Descriptor.EnabledByDefault = EPluginEnabledByDefault::Disabled;
		Descriptor.bCanContainContent = false;

		return Descriptor;
	}

	// A game feature without an initial state makes the parser log an error, which fails the test.
	FString MakeDescriptor(TFunctionRef<void(FPluginDescriptor&)> Mutate)
	{
		FPluginDescriptor Descriptor = MakeGameFeatureDescriptor();
		Mutate(Descriptor);

		return FTransientPluginRegistry::MakeDescriptorJson(Descriptor, { { TEXT("BuiltInInitialFeatureState"), MakeShared<FJsonValueString>(TEXT("Installed")) } });
	}

	FString MakeLeafDescriptor()
	{
		return MakeDescriptor([](FPluginDescriptor&) {});
	}

	FString MakeDescriptorWithDependency(const FString& DependencyName, bool bActivate)
	{
		return MakeDescriptor([&DependencyName, bActivate](FPluginDescriptor& Descriptor)
		{
			FPluginReferenceDescriptor Dependency(DependencyName, true);
			Dependency.bOptional = false;
			Dependency.bActivate = bActivate;
			Descriptor.Plugins.Add(Dependency);
		});
	}

	// Projects has no notion of a game feature, so the folder that makes one is supplied here.
	TSharedPtr<IPlugin> RegisterGameFeatureFixture(const FString& FixtureName, const FString& DescriptorJson, FText& OutError, EPluginType Type = EPluginType::Project)
	{
		return FTransientPluginRegistry::Register(FixtureName, DescriptorJson, OutError, Type, TEXT("GameFeatures"));
	}

	FString NewFixtureName()
	{
		return TEXT("__TransientTest_GFP_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	}
}
#endif

bool UMTFGFPTR_TransientTestBase::ShouldSkip_Implementation(FString& OutReason) const
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	return Super::ShouldSkip_Implementation(OutReason);
#else
	OutReason = TEXT("Transient game feature fixtures require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build.");
	return true;
#endif
}

void UMTFGFPTR_ClassifiesAsGameFeaturePlugin::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	const FString FixtureName = NewFixtureName();
	FText Error;
	TSharedPtr<IPlugin> Fixture = RegisterGameFeatureFixture(FixtureName, MakeLeafDescriptor(), Error);
	TEST_REQUIRE_TRUE(*(TEXT("Register succeeds: ") + Error.ToString()), Fixture.IsValid());
	ON_SCOPE_EXIT
	{
		if (Fixture)
		{
			TEST_ASSERT_TRUE(TEXT("Cleanup unregisters the fixture"), FTransientPluginRegistry::Unregister(Fixture, Error));
		}
	};

	const UGameFeaturesSubsystemSettings& Settings = *GetDefault<UGameFeaturesSubsystemSettings>();
	const FString DescriptorFilename = Fixture->GetDescriptorFileName();

	TEST_ASSERT_TRUE(TEXT("Full descriptor path classifies as a game feature"), Settings.IsValidGameFeaturePlugin(FPaths::ConvertRelativePathToFull(DescriptorFilename)));
	TEST_ASSERT_TRUE(TEXT("Relative descriptor path classifies as a game feature"), Settings.IsValidGameFeaturePlugin(IFileManager::Get().ConvertToRelativePath(*DescriptorFilename)));
	TEST_ASSERT_FALSE(TEXT("Classification consulted no descriptor file"), FPaths::FileExists(DescriptorFilename));

	// Negative control, registered for real: no Engine-rooted plugin can ever be a game feature.
	TSharedPtr<IPlugin> EngineFixture = RegisterGameFeatureFixture(NewFixtureName(), MakeLeafDescriptor(), Error, EPluginType::Engine);
	TEST_REQUIRE_TRUE(TEXT("Engine-rooted fixture registers"), EngineFixture.IsValid());
	ON_SCOPE_EXIT
	{
		TEST_ASSERT_TRUE(TEXT("Cleanup unregisters the Engine-rooted fixture"), FTransientPluginRegistry::Unregister(EngineFixture, Error));
	};

	TEST_ASSERT_FALSE(TEXT("Engine-rooted game feature does not classify"), Settings.IsValidGameFeaturePlugin(FPaths::ConvertRelativePathToFull(EngineFixture->GetDescriptorFileName())));
#else
	MarkSkipped(TEXT("Transient game feature fixtures require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFGFPTR_RegistrationCreatesNoGameFeatureState::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	const FString FixtureName = NewFixtureName();
	FText Error;
	TSharedPtr<IPlugin> Fixture = RegisterGameFeatureFixture(FixtureName, MakeLeafDescriptor(), Error);
	TEST_REQUIRE_TRUE(*(TEXT("Register succeeds: ") + Error.ToString()), Fixture.IsValid());
	ON_SCOPE_EXIT
	{
		if (Fixture)
		{
			TEST_ASSERT_TRUE(TEXT("Cleanup unregisters the fixture"), FTransientPluginRegistry::Unregister(Fixture, Error));
		}
	};

	FString KnownURL;
	TEST_ASSERT_FALSE(TEXT("Definition alone establishes no subsystem name mapping"), UGameFeaturesSubsystem::Get().GetPluginURLByName(FStringView(FixtureName), KnownURL));
	TEST_ASSERT_TRUE(TEXT("No URL is produced for an undriven definition"), KnownURL.IsEmpty());
	TEST_ASSERT_TRUE(TEXT("Ordinary plugin lookup still returns the definition"), IPluginManager::Get().FindPlugin(FixtureName) == Fixture);
#else
	MarkSkipped(TEXT("Transient game feature fixtures require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFGFPTR_TypedDescriptorFieldsReachTheParser::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	const FString DescriptorJson = FTransientPluginRegistry::MakeDescriptorJson(MakeGameFeatureDescriptor(), {
		{ TEXT("BuiltInInitialFeatureState"), MakeShared<FJsonValueString>(TEXT("Installed")) },
		{ TEXT("Hotfixable"), MakeShared<FJsonValueBoolean>(false) } });

	FText Error;
	TSharedPtr<IPlugin> Fixture = RegisterGameFeatureFixture(NewFixtureName(), DescriptorJson, Error);
	TEST_REQUIRE_TRUE(*(TEXT("Register succeeds: ") + Error.ToString()), Fixture.IsValid());
	ON_SCOPE_EXIT
	{
		TEST_ASSERT_TRUE(TEXT("Cleanup unregisters the fixture"), FTransientPluginRegistry::Unregister(Fixture, Error));
	};

	const FString FixtureURL = UGameFeaturesSubsystem::GetPluginURL_FileProtocol(IFileManager::Get().ConvertToRelativePath(*Fixture->GetDescriptorFileName()));
	const TSharedPtr<const FGameFeaturePluginDetails> Details = UGameFeaturesSubsystem::Get().GetGameFeaturePluginDetails(FixtureURL);
	TEST_REQUIRE_TRUE(TEXT("Details parse from a descriptor with no file on disk"), Details.IsValid());

	// The parser only accepts a real JSON bool here, so a quoted "false" would read back as its default of true.
	TEST_ASSERT_FALSE(TEXT("A JSON bool reaches the parser as a bool"), Details->bHotfixable);
	TEST_ASSERT_EQUAL_INT(TEXT("The initial-state string reaches the parser intact"), static_cast<int32>(Details->BuiltInAutoState), static_cast<int32>(EBuiltInAutoState::Installed));
#else
	MarkSkipped(TEXT("Transient game feature fixtures require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFGFPTR_LegacyAutoFlagsDriveInitialState::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	// No explicit initial state, so the auto flags decide it. Clearing auto-load stops the chain at Registered.
	const FString DescriptorJson = FTransientPluginRegistry::MakeDescriptorJson(MakeGameFeatureDescriptor(), {
		{ TEXT("BuiltInAutoLoad"), MakeShared<FJsonValueBoolean>(false) } });

	FText Error;
	TSharedPtr<IPlugin> Fixture = RegisterGameFeatureFixture(NewFixtureName(), DescriptorJson, Error);
	TEST_REQUIRE_TRUE(*(TEXT("Register succeeds: ") + Error.ToString()), Fixture.IsValid());
	ON_SCOPE_EXIT
	{
		TEST_ASSERT_TRUE(TEXT("Cleanup unregisters the fixture"), FTransientPluginRegistry::Unregister(Fixture, Error));
	};

	const FString FixtureURL = UGameFeaturesSubsystem::GetPluginURL_FileProtocol(IFileManager::Get().ConvertToRelativePath(*Fixture->GetDescriptorFileName()));
	const TSharedPtr<const FGameFeaturePluginDetails> Details = UGameFeaturesSubsystem::Get().GetGameFeaturePluginDetails(FixtureURL);
	TEST_REQUIRE_TRUE(TEXT("Details parse from a descriptor with no explicit initial state"), Details.IsValid());

	// A missing key used to be read as an unknown one, which logged an error and forced Active.
	TEST_ASSERT_EQUAL_INT(TEXT("Clearing auto-load yields the Registered initial state"), static_cast<int32>(Details->BuiltInAutoState), static_cast<int32>(EBuiltInAutoState::Registered));
#else
	MarkSkipped(TEXT("Transient game feature fixtures require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

FString UMTFGFPTR_LifecycleTestBase::CreateFixture(const FString& FixtureName, const FString& DescriptorJson)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	FText Error;
	TSharedPtr<IPlugin> Fixture = RegisterGameFeatureFixture(FixtureName, DescriptorJson, Error);

	if (!Fixture)
	{
		AddError(FString::Printf(TEXT("Failed to register fixture %s: %s"), *FixtureName, *Error.ToString()));
		return FString();
	}

	Fixtures.Add(Fixture);

	const FString FixtureURL = UGameFeaturesSubsystem::GetPluginURL_FileProtocol(IFileManager::Get().ConvertToRelativePath(*Fixture->GetDescriptorFileName()));
	FixtureURLs.Add(FixtureURL);

	return FixtureURL;
#else
	return FString();
#endif
}

bool UMTFGFPTR_LifecycleTestBase::IsTestComplete_Implementation()
{
	return PendingOperations == 0;
}

void UMTFGFPTR_LifecycleTestBase::ReleaseFixtureDefinitions()
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	for (int32 Index = Fixtures.Num() - 1; Index >= 0; --Index)
	{
		FText Error;
		if (!FTransientPluginRegistry::Unregister(Fixtures[Index], Error))
		{
			// Name the survivor: it stays in the global registry for the life of the process.
			AddError(FString::Printf(TEXT("Transient fixture '%s' (%s) stayed in the plugin registry: %s"), *Fixtures[Index]->GetName(), *Fixtures[Index]->GetDescriptorFileName(), *Error.ToString()));
		}
	}

	Fixtures.Reset();
	FixtureURLs.Reset();
#endif
}

void UMTFGFPTR_LifecycleTestBase::ForgetFixture(const FString& FixtureURL)
{
	const int32 Index = FixtureURLs.IndexOfByKey(FixtureURL);
	if (Index != INDEX_NONE)
	{
		Fixtures.RemoveAt(Index);
		FixtureURLs.RemoveAt(Index);
	}
}

void UMTFGFPTR_LifecycleTestBase::Teardown_Implementation(UModularTestSuite* Suite)
{
	// Counted apart from the test phase: a callback the test stranded must not be able to satisfy teardown.
	++PendingTeardownOperations;

	// Dispatched owner-first, but all terminations run concurrently: no ordering is guaranteed here.
	for (int32 Index = FixtureURLs.Num() - 1; Index >= 0; --Index)
	{
		++PendingTeardownOperations;
		UGameFeaturesSubsystem::Get().TerminateGameFeaturePlugin(FixtureURLs[Index], FGameFeaturePluginTerminateComplete::CreateWeakLambda(this, [this](const UE::GameFeatures::FResult&)
		{
			// A definition may only be removed once its own machine has finished terminating.
			if (--PendingTeardownOperations == 0)
			{
				ReleaseFixtureDefinitions();
			}
		}));
	}

	if (--PendingTeardownOperations == 0)
	{
		ReleaseFixtureDefinitions();
	}
}

bool UMTFGFPTR_LifecycleTestBase::IsTeardownComplete_Implementation()
{
	return PendingTeardownOperations == 0;
}

void UMTFGFPTR_LeafTraversesLifecycle::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	const FString LeafURL = CreateFixture(NewFixtureName(), MakeLeafDescriptor());
	TEST_REQUIRE_FALSE(TEXT("Fixture URL was produced"), LeafURL.IsEmpty());

	UGameFeaturesSubsystem& Subsystem = UGameFeaturesSubsystem::Get();
	TEST_ASSERT_FALSE(TEXT("Fixture is inactive before being driven"), Subsystem.IsGameFeaturePluginActive(LeafURL));

	++PendingOperations;
	Subsystem.ChangeGameFeatureTargetState(LeafURL, EGameFeatureTargetState::Active, FGameFeaturePluginChangeStateComplete::CreateWeakLambda(this, [this, LeafURL](const UE::GameFeatures::FResult& Result)
	{
		TEST_ASSERT_FALSE(TEXT("Driving a transient fixture to Active succeeds"), Result.HasError());

		// Registered and Loaded are monotonic >= tests, so reaching Active already implies both.
		TEST_ASSERT_TRUE(TEXT("Fixture reports Active"), UGameFeaturesSubsystem::Get().IsGameFeaturePluginActive(LeafURL));

		--PendingOperations;
	}));
#else
	MarkSkipped(TEXT("Transient game feature fixtures require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFGFPTR_ActivateTrueEdgeActivatesDependency::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	const FString ChildName = NewFixtureName();
	const FString ChildURL = CreateFixture(ChildName, MakeLeafDescriptor());
	TEST_REQUIRE_FALSE(TEXT("Dependency URL was produced"), ChildURL.IsEmpty());

	const FString ParentURL = CreateFixture(NewFixtureName(), MakeDescriptorWithDependency(ChildName, true));
	TEST_REQUIRE_FALSE(TEXT("Owner URL was produced"), ParentURL.IsEmpty());

	// Leaving the dependency undriven forces resolution through classification, not an existing name mapping.
	UGameFeaturesSubsystem& Subsystem = UGameFeaturesSubsystem::Get();
	TEST_REQUIRE_FALSE(TEXT("Dependency is inactive before the owner is driven"), Subsystem.IsGameFeaturePluginActive(ChildURL));

	++PendingOperations;
	Subsystem.ChangeGameFeatureTargetState(ParentURL, EGameFeatureTargetState::Active, FGameFeaturePluginChangeStateComplete::CreateWeakLambda(this, [this, ParentURL, ChildURL](const UE::GameFeatures::FResult& Result)
	{
		TEST_ASSERT_FALSE(TEXT("Driving the owner to Active succeeds"), Result.HasError());

		UGameFeaturesSubsystem& Completed = UGameFeaturesSubsystem::Get();
		TEST_ASSERT_TRUE(TEXT("Owner reports Active"), Completed.IsGameFeaturePluginActive(ParentURL));
		TEST_ASSERT_TRUE(TEXT("Activate edge brought the dependency to Active"), Completed.IsGameFeaturePluginActive(ChildURL));

		--PendingOperations;
	}));
#else
	MarkSkipped(TEXT("Transient game feature fixtures require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFGFPTR_ActivateFalseEdgeLeavesDependencyInactive::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	const FString ChildName = NewFixtureName();
	const FString ChildURL = CreateFixture(ChildName, MakeLeafDescriptor());
	TEST_REQUIRE_FALSE(TEXT("Dependency URL was produced"), ChildURL.IsEmpty());

	const FString ParentURL = CreateFixture(NewFixtureName(), MakeDescriptorWithDependency(ChildName, false));
	TEST_REQUIRE_FALSE(TEXT("Owner URL was produced"), ParentURL.IsEmpty());

	++PendingOperations;
	UGameFeaturesSubsystem::Get().ChangeGameFeatureTargetState(ParentURL, EGameFeatureTargetState::Active, FGameFeaturePluginChangeStateComplete::CreateWeakLambda(this, [this, ParentURL, ChildURL](const UE::GameFeatures::FResult& Result)
	{
		TEST_ASSERT_FALSE(TEXT("Driving the owner to Active succeeds"), Result.HasError());

		UGameFeaturesSubsystem& Completed = UGameFeaturesSubsystem::Get();
		TEST_ASSERT_TRUE(TEXT("Owner reports Active"), Completed.IsGameFeaturePluginActive(ParentURL));
		TEST_ASSERT_TRUE(TEXT("Non-activating dependency was still required and registered"), Completed.IsGameFeaturePluginRegistered(ChildURL));
		TEST_ASSERT_FALSE(TEXT("Non-activating dependency was not activated"), Completed.IsGameFeaturePluginActive(ChildURL));

		--PendingOperations;
	}));
#else
	MarkSkipped(TEXT("Transient game feature fixtures require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFGFPTR_RetiredIdentityCannotBeReloaded::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	const FString LeafURL = CreateFixture(NewFixtureName(), MakeLeafDescriptor());
	TEST_REQUIRE_FALSE(TEXT("Fixture URL was produced"), LeafURL.IsEmpty());

	// Refusing the retired identity is the behaviour under test, and the refusal is logged at error level.
	AddExpectedError(TEXT("Plugin_Unavailable"), -1);

	// One count for the whole chain, released only by its final step.
	++PendingOperations;

	UGameFeaturesSubsystem& Subsystem = UGameFeaturesSubsystem::Get();
	Subsystem.ChangeGameFeatureTargetState(LeafURL, EGameFeatureTargetState::Active, FGameFeaturePluginChangeStateComplete::CreateWeakLambda(this, [this, LeafURL](const UE::GameFeatures::FResult& ActiveResult)
	{
		TEST_ASSERT_FALSE(TEXT("Fixture reaches Active"), ActiveResult.HasError());

		UGameFeaturesSubsystem::Get().TerminateGameFeaturePlugin(LeafURL, FGameFeaturePluginTerminateComplete::CreateWeakLambda(this, [this, LeafURL](const UE::GameFeatures::FResult& TerminateResult)
		{
			TEST_ASSERT_FALSE(TEXT("Fixture terminates"), TerminateResult.HasError());
			TEST_ASSERT_FALSE(TEXT("Terminated fixture is no longer active"), UGameFeaturesSubsystem::Get().IsGameFeaturePluginActive(LeafURL));

			// The definition outlives its machine, so the same URL must drive again while still registered.
			UGameFeaturesSubsystem::Get().ChangeGameFeatureTargetState(LeafURL, EGameFeatureTargetState::Active, FGameFeaturePluginChangeStateComplete::CreateWeakLambda(this, [this, LeafURL](const UE::GameFeatures::FResult& ReloadResult)
			{
				TEST_ASSERT_FALSE(TEXT("Definition survives termination and drives again"), ReloadResult.HasError());
				TEST_ASSERT_TRUE(TEXT("Reloaded fixture is active again"), UGameFeaturesSubsystem::Get().IsGameFeaturePluginActive(LeafURL));

				UGameFeaturesSubsystem::Get().TerminateGameFeaturePlugin(LeafURL, FGameFeaturePluginTerminateComplete::CreateWeakLambda(this, [this, LeafURL](const UE::GameFeatures::FResult&)
				{
					RetireFixtureThenProveUrlIsDead(LeafURL);
				}));
			}));
		}));
	}));
#else
	MarkSkipped(TEXT("Transient game feature fixtures require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFGFPTR_RetiredIdentityCannotBeReloaded::RetireFixtureThenProveUrlIsDead(const FString& LeafURL)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	// This inherits the chain's count; an early return below must still release it or the test hangs.
	ON_SCOPE_EXIT
	{
		--PendingOperations;
	};

	const int32 Index = FixtureURLs.IndexOfByKey(LeafURL);
	TEST_REQUIRE_TRUE(TEXT("Fixture is still tracked before retirement"), Index != INDEX_NONE);

	FText Error;
	TEST_REQUIRE_TRUE(TEXT("Definition removed once its machine is terminal"), FTransientPluginRegistry::Unregister(Fixtures[Index], Error));
	ForgetFixture(LeafURL);

	// The reserved namespace must not fall back to disk, so the retired URL can never become available again.
	++PendingOperations;
	UGameFeaturesSubsystem::Get().ChangeGameFeatureTargetState(LeafURL, EGameFeatureTargetState::Active, FGameFeaturePluginChangeStateComplete::CreateWeakLambda(this, [this, LeafURL](const UE::GameFeatures::FResult& RetiredResult)
	{
		TEST_ASSERT_TRUE(TEXT("Retired URL cannot be driven"), RetiredResult.HasError());
		TEST_ASSERT_FALSE(TEXT("Retired URL did not become active"), UGameFeaturesSubsystem::Get().IsGameFeaturePluginActive(LeafURL));

		// The refused attempt still left a machine for this URL, and nothing tracks it any more.
		UGameFeaturesSubsystem::Get().TerminateGameFeaturePlugin(LeafURL, FGameFeaturePluginTerminateComplete::CreateWeakLambda(this, [this](const UE::GameFeatures::FResult&)
		{
			--PendingOperations;
		}));
	}));
#endif
}

void UMTFGFPTR_DescendsFromActiveToRegistered::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	const FString LeafURL = CreateFixture(NewFixtureName(), MakeLeafDescriptor());
	TEST_REQUIRE_FALSE(TEXT("Fixture URL was produced"), LeafURL.IsEmpty());

	++PendingOperations;

	UGameFeaturesSubsystem::Get().ChangeGameFeatureTargetState(LeafURL, EGameFeatureTargetState::Active, FGameFeaturePluginChangeStateComplete::CreateWeakLambda(this, [this, LeafURL](const UE::GameFeatures::FResult& ActiveResult)
	{
		TEST_ASSERT_FALSE(TEXT("Fixture reaches Active"), ActiveResult.HasError());

		UGameFeaturesSubsystem::Get().ChangeGameFeatureTargetState(LeafURL, EGameFeatureTargetState::Registered, FGameFeaturePluginChangeStateComplete::CreateWeakLambda(this, [this, LeafURL](const UE::GameFeatures::FResult& DescentResult)
		{
			TEST_ASSERT_FALSE(TEXT("Fixture descends to Registered"), DescentResult.HasError());

			UGameFeaturesSubsystem& Descended = UGameFeaturesSubsystem::Get();
			TEST_ASSERT_FALSE(TEXT("Descent left Active"), Descended.IsGameFeaturePluginActive(LeafURL));
			TEST_ASSERT_FALSE(TEXT("Descent left Loaded"), Descended.IsGameFeaturePluginLoaded(LeafURL));
			TEST_ASSERT_TRUE(TEXT("Descent stopped at Registered"), Descended.IsGameFeaturePluginRegistered(LeafURL));

			--PendingOperations;
		}));
	}));
#else
	MarkSkipped(TEXT("Transient game feature fixtures require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFGFPTR_SharedDependencySurvivesFirstOwnerRelease::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	// No reverse-dependency floor exists yet, so releasing one owner drags the shared child down to Loaded.
	MarkExpectedFailure(TEXT("A dependency has no floor from its other owners and is descended with the first one released."));

	const FString ChildName = NewFixtureName();
	const FString ChildURL = CreateFixture(ChildName, MakeLeafDescriptor());
	TEST_REQUIRE_FALSE(TEXT("Dependency URL was produced"), ChildURL.IsEmpty());

	const FString OwnerJson = MakeDescriptorWithDependency(ChildName, true);
	const FString FirstOwnerURL = CreateFixture(NewFixtureName(), OwnerJson);
	const FString SecondOwnerURL = CreateFixture(NewFixtureName(), OwnerJson);
	TEST_REQUIRE_FALSE(TEXT("First owner URL was produced"), FirstOwnerURL.IsEmpty());
	TEST_REQUIRE_FALSE(TEXT("Second owner URL was produced"), SecondOwnerURL.IsEmpty());

	++PendingOperations;

	UGameFeaturesSubsystem::Get().ChangeGameFeatureTargetState(FirstOwnerURL, EGameFeatureTargetState::Active, FGameFeaturePluginChangeStateComplete::CreateWeakLambda(this, [this, FirstOwnerURL, SecondOwnerURL, ChildURL](const UE::GameFeatures::FResult& FirstResult)
	{
		TEST_ASSERT_FALSE(TEXT("First owner reaches Active"), FirstResult.HasError());

		UGameFeaturesSubsystem::Get().ChangeGameFeatureTargetState(SecondOwnerURL, EGameFeatureTargetState::Active, FGameFeaturePluginChangeStateComplete::CreateWeakLambda(this, [this, FirstOwnerURL, SecondOwnerURL, ChildURL](const UE::GameFeatures::FResult& SecondResult)
		{
			TEST_ASSERT_FALSE(TEXT("Second owner reaches Active"), SecondResult.HasError());
			TEST_ASSERT_TRUE(TEXT("Shared dependency is active for both owners"), UGameFeaturesSubsystem::Get().IsGameFeaturePluginActive(ChildURL));

			UGameFeaturesSubsystem::Get().ChangeGameFeatureTargetState(FirstOwnerURL, EGameFeatureTargetState::Registered, FGameFeaturePluginChangeStateComplete::CreateWeakLambda(this, [this, SecondOwnerURL, ChildURL](const UE::GameFeatures::FResult& ReleaseResult)
			{
				TEST_ASSERT_FALSE(TEXT("First owner descends"), ReleaseResult.HasError());

				UGameFeaturesSubsystem& Released = UGameFeaturesSubsystem::Get();
				TEST_ASSERT_TRUE(TEXT("Second owner is still active"), Released.IsGameFeaturePluginActive(SecondOwnerURL));
				TEST_ASSERT_TRUE(TEXT("Shared dependency survives the first owner releasing it"), Released.IsGameFeaturePluginActive(ChildURL));

				--PendingOperations;
			}));
		}));
	}));
#else
	MarkSkipped(TEXT("Transient game feature fixtures require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}
