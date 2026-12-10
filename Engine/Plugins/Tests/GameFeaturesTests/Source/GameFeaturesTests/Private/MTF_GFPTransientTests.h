// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "ModularTest.h"
#include "MTF_GFPTransientTests.generated.h"

class IPlugin;

/** Shared base for the transient game-feature fixtures. */
UCLASS(Abstract)
class UMTFGFPTR_TransientTestBase : public UModularTest
{
	GENERATED_BODY()

public:
	virtual bool ShouldSkip_Implementation(FString& OutReason) const override;
};

/** A transient definition's logical descriptor path satisfies game-feature classification with no file present. */
UCLASS()
class UMTFGFPTR_ClassifiesAsGameFeaturePlugin : public UMTFGFPTR_TransientTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Defining a transient plugin establishes no game-feature state, name mapping or URL. */
UCLASS()
class UMTFGFPTR_RegistrationCreatesNoGameFeatureState : public UMTFGFPTR_TransientTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Non-string descriptor fields keep their JSON type all the way into the game-feature parser. */
UCLASS()
class UMTFGFPTR_TypedDescriptorFieldsReachTheParser : public UMTFGFPTR_TransientTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** A descriptor with no explicit initial state resolves through the legacy auto flags, not a forced Active. */
UCLASS()
class UMTFGFPTR_LegacyAutoFlagsDriveInitialState : public UMTFGFPTR_TransientTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Base for tests that drive transient fixtures through the real game-feature lifecycle. */
UCLASS(Abstract)
class UMTFGFPTR_LifecycleTestBase : public UMTFGFPTR_TransientTestBase
{
	GENERATED_BODY()

public:
	virtual bool IsTestComplete_Implementation() override;
	virtual void Teardown_Implementation(UModularTestSuite* Suite) override;
	virtual bool IsTeardownComplete_Implementation() override;

protected:
	FString CreateFixture(const FString& FixtureName, const FString& DescriptorJson);
	void ReleaseFixtureDefinitions();

	/** Stop tracking a definition the test already removed itself, so teardown does not report it as a leak. */
	void ForgetFixture(const FString& FixtureURL);

	TArray<TSharedPtr<IPlugin>> Fixtures;
	TArray<FString> FixtureURLs;
	int32 PendingOperations = 0;
	int32 PendingTeardownOperations = 0;
};

/** A transient fixture traverses the normal states up to Active with no descriptor on disk. */
UCLASS()
class UMTFGFPTR_LeafTraversesLifecycle : public UMTFGFPTR_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Driving only the parent across an Activate edge brings its transient dependency to Active. */
UCLASS()
class UMTFGFPTR_ActivateTrueEdgeActivatesDependency : public UMTFGFPTR_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** The control for the Activate edge: a non-activating dependency is required but never activated. */
UCLASS()
class UMTFGFPTR_ActivateFalseEdgeLeavesDependencyInactive : public UMTFGFPTR_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** A definition outlives termination and can be driven again, but its URL dies with the registration. */
UCLASS()
class UMTFGFPTR_RetiredIdentityCannotBeReloaded : public UMTFGFPTR_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;

private:
	void RetireFixtureThenProveUrlIsDead(const FString& LeafURL);
};

/** A transient fixture descends back down through the normal states, not just up. */
UCLASS()
class UMTFGFPTR_DescendsFromActiveToRegistered : public UMTFGFPTR_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** A dependency shared by two owners survives the first owner releasing it. Fails until a floor exists. */
UCLASS()
class UMTFGFPTR_SharedDependencySurvivesFirstOwnerRelease : public UMTFGFPTR_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};
