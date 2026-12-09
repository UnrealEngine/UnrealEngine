// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ModularTest.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtr.h"
#include <atomic>
#include "ModularSpec.generated.h"

class UMTFEnv;
class UModularTestSuite;

/**
 * Modular Test Framework BDD-style test container; modern equivalent to
 * IMPLEMENT_BDD_AUTOMATION_TEST. To create a new spec, subclass UModularSpec
 * and override Define() to declare cases:
 *     void Define() override
 *     {
 *         Describe(TEXT("MyFeature"), [this]
 *         {
 *             BeforeEach([this] { Foo = MakeFoo(); });
 *             AfterEach([this] { Foo.Reset(); });
 *             It(TEXT("does X"), [this] { TestEqual(TEXT("X"), Foo->X, 42); });
 *             It(TEXT("does Y"), [this] { ... });
 *         });
 *     }
 * Each It node becomes a separately-runnable test in CI and SessionFrontend.
 */
// Per-test state must live on the bound Suite, not on the Spec instance; the Spec is shared across dispatches.
UCLASS(Abstract, MinimalAPI)
class UModularSpec : public UModularTest
{
	GENERATED_BODY()

public:
	// Invoked once at discovery, then once per dispatched It (so a spec with N Its calls Define() N+1 times). Keep side-effect-free.
	// Hooks and bodies can run after Define returns (deferred AfterEach, LatentIt), so capture this or suite state, never a Define local by reference.
	virtual void Define() {}

	MODULARTESTFRAMEWORK_API virtual void PostInitProperties() override;

	// Discovery: runs Define() once and collects the full path of every It.
	MODULARTESTFRAMEWORK_API void EnumerateTestPaths(TArray<FString>& OutPaths);

	// Runs Define() again and executes only the It whose full path is Path, together with the hooks that enclose it.
	MODULARTESTFRAMEWORK_API void RunPath(const FString& Path);

	// Fires AfterAll for every entered scope none of whose own Its is left in RemainingEnabledPaths. The executor calls
	// it after each dispatched It, so a scope closes right after its last It instead of at the end of the run.
	MODULARTESTFRAMEWORK_API void RunAfterAllForFinishedScopes(const TArray<FString>& RemainingEnabledPaths);

	MODULARTESTFRAMEWORK_API virtual bool EnumerateRowPaths(TArray<FString>& OutRowPaths) override;

	MODULARTESTFRAMEWORK_API virtual void RunRow(const FString& RowPath, UModularTestSuite* Suite) override;

protected:
	// Open a nested context node; nest other Describes / Its inside InnerFn.
	MODULARTESTFRAMEWORK_API void Describe(const FString& Desc, TFunction<void()> InnerFn);

	// Declare a runnable test case under the enclosing Describe.
	MODULARTESTFRAMEWORK_API void It(const FString& Name, TFunction<void()> Body);

	// Declare an async test case. Body receives a Done callback; call Done() when async work completes, from any thread.
	// The It completes at the executor's next poll after Done, once any engine latent commands the body queued have
	// drained, and AfterEach runs then, so it observes the final async state. If the phase timeout ends the It first,
	// the executor runs AfterEach then and a late Done is logged and ignored.
	MODULARTESTFRAMEWORK_API void LatentIt(const FString& Name, TFunction<void(TFunction<void()> Done)> Body);

	// Per-It setup hook; runs before each It declared after it in this Describe and any nested Describes. Stack short-circuits
	// on first fatal failure. A latent command queued here runs after the It body and before AfterEach.
	MODULARTESTFRAMEWORK_API void BeforeEach(TFunction<void()> Body);

	// Per-It teardown hook; runs after each It in this Describe and any nested Describes, including after failed setup, so guard
	// reads against partial state. Waits for the It's latent commands. When a fatal failure or the phase timeout ends the It
	// instead, the executor drops the remaining commands and runs it then; a command it queues on that path is dropped too.
	// A cancelled flow (the run stopped, or a new dispatch arriving mid-flow) abandons the It without running it.
	MODULARTESTFRAMEWORK_API void AfterEach(TFunction<void()> Body);

	// Once per enclosing scope, before the first covered It that runs in a pass. Declare it before the scope's Its and nested
	// Describes: the covered It runs while Define is still being read, so a later declaration fails every dispatch of the spec.
	// A fatal failure here fails every later covered It without running its BeforeEach or body, and the scope's AfterAll never fires.
	MODULARTESTFRAMEWORK_API void BeforeAll(TFunction<void()> Body);

	// Once per enclosing scope, after the last covered It dispatched in a pass, judged by the Its still registered and
	// undispatched; reverse registration order. A command-line filter narrows registration, so it fires after the filtered
	// subset, but a SessionFrontend run of a subset leaves the rest undispatched and AfterAll waits for them. Skipped for a
	// scope whose BeforeAll failed. Runs after the test's last phase, so a latent command queued here is dropped.
	MODULARTESTFRAMEWORK_API void AfterAll(TFunction<void()> Body);

	// Pending node; the inner lambda is not invoked.
	MODULARTESTFRAMEWORK_API void xDescribe(const FString&, TFunction<void()>);

	// Pending case; body is not invoked and the case is omitted from discovery.
	MODULARTESTFRAMEWORK_API void xIt(const FString&, TFunction<void()>);

	// Active MTFEnv for E2E tests; null in pure unit tests.
	MODULARTESTFRAMEWORK_API UMTFEnv* Env() const;

private:
	friend class FModularTestExecutor;

	// One Describe, or the spec root when Path is empty, with the scope-level hooks declared directly inside it. Identified by
	// its position in Define order, not by Path: sibling Describes may share a label, and Define is deterministic.
	struct FScopeHooks
	{
		int32 Ordinal = INDEX_NONE;
		FString Path;
		TArray<TFunction<void()>> BeforeAll;
		TArray<TFunction<void()>> AfterAll;

		// Every It declared inside the scope at any depth; AfterAll waits for these, whatever other paths look like.
		TArray<FString> MemberPaths;

		// An It or nested Describe has been declared; a BeforeAll declared after that cannot cover it.
		bool bDeclaredContent = false;
	};

	void PushDescription(const FString& Desc);
	void PopDescription();
	FString GetDescription() const;

	void RunDefinition();
	void RegisterItInOpenScopes();
	bool RunBeforeHooksForCurrentIt();
	void RunAfterEachStack(const TArray<TFunction<void()>>& Stack);
	void ParkAfterEach();
	MODULARTESTFRAMEWORK_API void RunDeferredAfterEach();
	void AbandonLatentDone();

	MODULARTESTFRAMEWORK_API virtual bool IsTestComplete_Implementation() override;

	FString TestIdToExecute;
	TArray<FString> Description;
	TArray<TFunction<void()>> BeforeEachStack;
	TArray<TFunction<void()>> AfterEachStack;

	// An It that queued engine latent commands, or a LatentIt, parks its AfterEach stack here. IsTestComplete runs it once the
	// It is complete and the queue has drained; the executor runs it instead when a fatal failure or the hard timeout ends the It.
	TArray<TFunction<void()>> DeferredAfterEachStack;
	bool bAfterEachDeferred = false;

	// Shared with the Done callback of the current LatentIt. Done may fire on any thread, so it only flips bDone and the game
	// thread completes the It at its next poll; a Done that outlives its It finds bAbandoned set and is ignored.
	struct FLatentDoneState
	{
		std::atomic<bool> bDone{false};
		std::atomic<bool> bAbandoned{false};
		std::atomic<int32> CallCount{0};
		FString ItPath;
	};
	TSharedPtr<FLatentDoneState> LatentDone;

	// Rebuilt by every RunDefinition: the scopes open around the node being declared, and the closed scopes that
	// declared AfterAll, innermost first so a nested scope closes before its parent.
	TArray<FScopeHooks> ScopeStack;
	TArray<FScopeHooks> ScopesWithAfterAll;
	int32 NextScopeOrdinal = 0;

	// Keyed by scope ordinal and kept across RunPath calls, because the executor dispatches every It of a pass through
	// this one object; a new pass rebuilds the object, which is what resets them. Entered and Left record BeforeAll
	// and AfterAll having run, Failed records a fatal BeforeAll, and Touched records any It having run under the scope.
	TSet<int32> EnteredScopes;
	TSet<int32> FailedScopes;
	TSet<int32> TouchedScopes;
	TSet<int32> LeftScopes;

	TArray<FString>* DiscoveredPathsOut = nullptr;
	bool bIsDiscoveryMode = false;
	bool bLatentTestComplete = true;

	UPROPERTY(Transient)
	TWeakObjectPtr<UModularTestSuite> BoundSuite;
};
