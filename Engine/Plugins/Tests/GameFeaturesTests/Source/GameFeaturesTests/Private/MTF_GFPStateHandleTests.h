// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "ModularTest.h"
#include "GameFeatureStateHandle.h"
#include "MTF_GFPStateHandleTests.generated.h"

class FControlFlow;

/** Base for tests that drive real GFP transitions through the StateHandle controller against the ModularTestGFP fixture. */
UCLASS(Abstract)
class UMTFGFPSH_LifecycleTestBase : public UModularTest
{
	GENERATED_BODY()

public:
	virtual bool IsTestComplete_Implementation() override;
	virtual void Teardown_Implementation(UModularTestSuite* Suite) override;
	virtual bool IsTeardownComplete_Implementation() override;

	static FString ResolvePluginFileURL(const FString& PluginName);

protected:
	void QueueControllerLoad(FControlFlow& Flow, FGameFeatureStateHandle& Handle, const FString& URL);
	void QueueHandleDrop(FControlFlow& Flow, FGameFeatureStateHandle& Handle);
	void QueueFixtureTerminate(FControlFlow& Flow, const FString& URL);
	void QueueMakeFixtureKnown(FControlFlow& Flow, const FString& URL);

	TSharedPtr<FControlFlow> TestFlow;
	FGameFeatureStateHandle HandleA;
	FGameFeatureStateHandle HandleB;
	int32 PendingTeardownDrops = 0;
};

/** Zero refs on a non-builtin plugin terminates it when the last handle drops. */
UCLASS()
class UMTFGFPSH_LoadThenDropTerminates : public UMTFGFPSH_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** KeepRegistered handles floor the zero-ref destination at Registered instead of terminating. */
UCLASS()
class UMTFGFPSH_KeepRegisteredFloor : public UMTFGFPSH_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Refcounting a plugin on handle B before handle A drops must leave the plugin untouched by A's drop. */
UCLASS()
class UMTFGFPSH_ClaimBeforeDropInvariant : public UMTFGFPSH_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Dropping the highest-state holder downgrades the plugin to the next-highest remaining ref. */
UCLASS()
class UMTFGFPSH_DowngradeToNextHighest : public UMTFGFPSH_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Refcount map semantics against fake plugin URLs. Refs stay at Installed (the downgrade floor) so handle drops never dispatch into the GameFeatures subsystem. */
UCLASS()
class UMTFGFPSH_RefCountBasics : public UModularTest
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Merging a valid handle into another valid handle must move the per-plugin refcount ownership, not just the internal plugin list. */
UCLASS()
class UMTFGFPSH_MergeRekey : public UModularTest
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** TakeOwnership on an invalid receiver adopts the source handle's identity outright. */
UCLASS()
class UMTFGFPSH_MergeAdoptInvalid : public UModularTest
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Merging handles that ref the same plugin at different states keeps the highest state, and the destination drop clears the moved refs. */
UCLASS()
class UMTFGFPSH_MergeDifferentStatesMaxMerge : public UMTFGFPSH_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Re-adding a lower state on the same handle never lowers the recorded requirement. */
UCLASS()
class UMTFGFPSH_RatchetNeverLowers : public UMTFGFPSH_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Dropping one of two equal Active refs leaves the requirement at Active and dispatches nothing. */
UCLASS()
class UMTFGFPSH_ActiveRefSurvivesPeerDrop : public UMTFGFPSH_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Dropping a ref below the highest one leaves the requirement untouched. */
UCLASS()
class UMTFGFPSH_RemoveNonHighestKeepsState : public UMTFGFPSH_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Move-assigning over a valid handle releases the prior refs and adopts the source identity. */
UCLASS()
class UMTFGFPSH_MoveAssignReleasesPriorRefs : public UModularTest
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Self-merge, invalid-source merge, and invalid-handle refs are guarded no-ops. */
UCLASS()
class UMTFGFPSH_MergeGuards : public UModularTest
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Dropping the last ref on a plugin the subsystem never knew clears the refs without dispatching a transition. */
UCLASS()
class UMTFGFPSH_ClaimedNeverLoadedDropIsQuiet : public UMTFGFPSH_LifecycleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** IsPluginReferencedByStateHandle answers per handle, ignores URL options, follows TakeOwnership, and clears on release. */
UCLASS()
class UMTFGFPSH_PerHandleReferenceQuery : public UModularTest
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};
