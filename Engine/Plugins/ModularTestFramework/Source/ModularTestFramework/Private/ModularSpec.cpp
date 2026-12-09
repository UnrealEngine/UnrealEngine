// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModularSpec.h"

#include "E2E/MTFEnv.h"
#include "E2E/ModularTestE2ESuite.h"
#include "ModularSpecInternal.h"
#include "ModularTestLog.h"
#include "ModularTestSuite.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ModularSpec)

namespace UE::MTF::Private
{
	bool HasRemainingMember(const TArray<FString>& MemberPaths, const TArray<FString>& RemainingEnabledPaths)
	{
		return MemberPaths.ContainsByPredicate([&RemainingEnabledPaths](const FString& MemberPath)
		{
			return RemainingEnabledPaths.Contains(MemberPath);
		});
	}
}

void UModularSpec::PostInitProperties()
{
	Super::PostInitProperties();

	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

	for (TFieldIterator<FProperty> Iter(GetClass()); Iter; ++Iter)
	{
		FProperty* Property = *Iter;
		if (Property->GetOwnerClass() == UModularSpec::StaticClass()
			|| Property->GetOwnerClass() == UModularTest::StaticClass()
			|| Property->GetOwnerClass() == UObject::StaticClass())
		{
			continue;
		}
		ensureMsgf(Property->HasAnyPropertyFlags(CPF_Transient),
			TEXT("UModularSpec subclass '%ls' has non-Transient UPROPERTY '%ls'. Per-test state belongs on the Suite. Mark Transient or move."),
			*GetClass()->GetName(), *Property->GetName());
	}
}

void UModularSpec::Describe(const FString& Desc, TFunction<void()> InnerFn)
{
	ScopeStack.Last().bDeclaredContent = true;

	PushDescription(Desc);
	ScopeStack.Add(FScopeHooks{ NextScopeOrdinal++, GetDescription() });

	const int32 OriginalBeforeEachCount = BeforeEachStack.Num();
	const int32 OriginalAfterEachCount = AfterEachStack.Num();

	InnerFn();

	ensureMsgf(OriginalBeforeEachCount <= BeforeEachStack.Num(), TEXT("UModularSpec::Describe: BeforeEachStack underflow inside '%ls'"), *Desc);
	BeforeEachStack.SetNum(OriginalBeforeEachCount, EAllowShrinking::No);

	ensureMsgf(OriginalAfterEachCount <= AfterEachStack.Num(), TEXT("UModularSpec::Describe: AfterEachStack underflow inside '%ls'"), *Desc);
	AfterEachStack.SetNum(OriginalAfterEachCount, EAllowShrinking::No);

	FScopeHooks ClosedScope = ScopeStack.Pop();

	if (!ClosedScope.AfterAll.IsEmpty())
	{
		ScopesWithAfterAll.Add(MoveTemp(ClosedScope));
	}

	PopDescription();
}

bool UModularSpec::IsTestComplete_Implementation()
{
	if (!PumpLatentCommands())
	{
		return false;
	}

	// Done may have fired on another thread; the It completes here, on the game thread, after the queue has drained.
	if (LatentDone.IsValid() && LatentDone->bDone.load(std::memory_order_acquire))
	{
		bLatentTestComplete = true;
	}

	if (!bLatentTestComplete)
	{
		return false;
	}

	// The It parked its AfterEach stack so the hooks observe the state its latent commands left behind.
	RunDeferredAfterEach();

	// AfterEach may itself queue commands; the phase stays open until they have run.
	return !HasQueuedLatentCommands();
}

void UModularSpec::It(const FString& Name, TFunction<void()> Body)
{
	PushDescription(Name);
	RegisterItInOpenScopes();

	if (bIsDiscoveryMode)
	{
		DiscoveredPathsOut->Add(GetDescription());
	}
	else if (GetDescription() == TestIdToExecute)
	{
		ensureAlwaysMsgf(bLatentTestComplete, TEXT("bLatentTestComplete was false when test '%s' started!"), *Name);

		if (RunBeforeHooksForCurrentIt())
		{
			Body();
		}

		// A fatal failure in the body ends the It here, so only a live queue defers AfterEach behind the commands.
		if (HasQueuedLatentCommands() && !HasFatalFailure())
		{
			ParkAfterEach();
		}
		else
		{
			RunAfterEachStack(AfterEachStack);
		}
	}

	PopDescription();
}

void UModularSpec::LatentIt(const FString& Name, TFunction<void(TFunction<void()>)> Body)
{
	PushDescription(Name);
	RegisterItInOpenScopes();

	if (bIsDiscoveryMode)
	{
		DiscoveredPathsOut->Add(GetDescription());
	}
	else if (GetDescription() == TestIdToExecute)
	{
		ensureAlwaysMsgf(bLatentTestComplete, TEXT("bLatentTestComplete was false when test '%s' started!"), *Name);

		if (RunBeforeHooksForCurrentIt())
		{
			bLatentTestComplete = false;
			ParkAfterEach();

			LatentDone = MakeShared<FLatentDoneState>();
			LatentDone->ItPath = TestIdToExecute;

			Body([DoneState = LatentDone]()
			{
				if (DoneState->CallCount.fetch_add(1, std::memory_order_acq_rel) > 0)
				{
					ensureAlwaysMsgf(false, TEXT("LatentIt Done() called more than once -- ignoring duplicate call."));
					return;
				}

				// The It already ended (phase timeout, or the flow moved on); nothing is left for this Done to complete.
				if (DoneState->bAbandoned.load(std::memory_order_acquire))
				{
					UE_LOGF(LogModularTest, Display, "LatentIt Done() for '%ls' arrived after its It ended; ignored.", *DoneState->ItPath);
					return;
				}

				DoneState->bDone.store(true, std::memory_order_release);
			});
		}
		else
		{
			RunAfterEachStack(AfterEachStack);
		}
	}

	PopDescription();
}

void UModularSpec::BeforeEach(TFunction<void()> Body)
{
	BeforeEachStack.Push(Body);
}

void UModularSpec::AfterEach(TFunction<void()> Body)
{
	AfterEachStack.Push(Body);
}

void UModularSpec::BeforeAll(TFunction<void()> Body)
{
	FScopeHooks& Scope = ScopeStack.Last();

	// The covered It runs while Define is still being read, so a hook declared after it could never have covered it.
	if (Scope.bDeclaredContent && !bIsDiscoveryMode)
	{
		const FString ScopeLabel = Scope.Path.IsEmpty() ? GetClass()->GetName() : Scope.Path;
		RequireTrue(FString::Printf(TEXT("BeforeAll of '%ls' is declared before the scope's first It or nested Describe"), *ScopeLabel), false);
	}

	Scope.BeforeAll.Push(MoveTemp(Body));
}

void UModularSpec::AfterAll(TFunction<void()> Body)
{
	ScopeStack.Last().AfterAll.Push(MoveTemp(Body));
}

void UModularSpec::xDescribe(const FString&, TFunction<void()>)
{
}

void UModularSpec::xIt(const FString&, TFunction<void()>)
{
}

UMTFEnv* UModularSpec::Env() const
{
	UModularTestSuite* Suite = BoundSuite.Get();
	checkf(Suite != nullptr, TEXT("UModularSpec::Env() called outside an active test dispatch. Only valid inside It / Before* / After* lambdas."));
	return UE2EModularTestSuite::GetEnv(Suite);
}

void UModularSpec::EnumerateTestPaths(TArray<FString>& OutPaths)
{
	bIsDiscoveryMode = true;
	DiscoveredPathsOut = &OutPaths;

	RunDefinition();

	bIsDiscoveryMode = false;
	DiscoveredPathsOut = nullptr;
}

void UModularSpec::RunPath(const FString& Path)
{
	AbandonLatentDone();
	TestIdToExecute = Path;
	bLatentTestComplete = true;
	bAfterEachDeferred = false;
	DeferredAfterEachStack.Reset();

	RunDefinition();

	TestIdToExecute.Reset();
}

bool UModularSpec::EnumerateRowPaths(TArray<FString>& OutRowPaths)
{
	EnumerateTestPaths(OutRowPaths);

	return true;
}

void UModularSpec::RunRow(const FString& RowPath, UModularTestSuite* Suite)
{
	ensureMsgf(!RowPath.IsEmpty(), TEXT("Spec dispatch missing its It path for '%ls'"), *GetClass()->GetName());

	RunPath(RowPath);
}

void UModularSpec::RunAfterAllForFinishedScopes(const TArray<FString>& RemainingEnabledPaths)
{
	for (const FScopeHooks& Scope : ScopesWithAfterAll)
	{
		// A BeforeAll that failed stopped partway, so its AfterAll has no known state to undo.
		const bool bOwed = TouchedScopes.Contains(Scope.Ordinal) && !LeftScopes.Contains(Scope.Ordinal) && !FailedScopes.Contains(Scope.Ordinal);
		if (!bOwed || UE::MTF::Private::HasRemainingMember(Scope.MemberPaths, RemainingEnabledPaths))
		{
			continue;
		}

		LeftScopes.Add(Scope.Ordinal);

		for (int32 Index = Scope.AfterAll.Num() - 1; Index >= 0; --Index)
		{
			Scope.AfterAll[Index]();
		}
	}
}

void UModularSpec::RunDefinition()
{
	Description.Reset();
	BeforeEachStack.Reset();
	AfterEachStack.Reset();
	ScopeStack.Reset();
	ScopesWithAfterAll.Reset();
	NextScopeOrdinal = 0;
	ScopeStack.Add(FScopeHooks{ NextScopeOrdinal++ });

	Define();

	FScopeHooks RootScope = ScopeStack.Pop();

	if (!RootScope.AfterAll.IsEmpty())
	{
		ScopesWithAfterAll.Add(MoveTemp(RootScope));
	}
}

void UModularSpec::RegisterItInOpenScopes()
{
	const FString Path = GetDescription();

	for (FScopeHooks& Scope : ScopeStack)
	{
		Scope.MemberPaths.Add(Path);
	}

	ScopeStack.Last().bDeclaredContent = true;
}

bool UModularSpec::RunBeforeHooksForCurrentIt()
{
	for (const FScopeHooks& Scope : ScopeStack)
	{
		TouchedScopes.Add(Scope.Ordinal);

		// Its BeforeAll failed for an earlier It; running this It would exercise broken setup and report an unrelated failure.
		if (FailedScopes.Contains(Scope.Ordinal))
		{
			const FString ScopeLabel = Scope.Path.IsEmpty() ? GetClass()->GetName() : Scope.Path;
			RequireTrue(FString::Printf(TEXT("BeforeAll of '%ls' passed earlier in this run, so '%ls' can run"), *ScopeLabel, *TestIdToExecute), false);
			return false;
		}

		if (Scope.BeforeAll.IsEmpty() || EnteredScopes.Contains(Scope.Ordinal))
		{
			continue;
		}

		EnteredScopes.Add(Scope.Ordinal);

		for (const TFunction<void()>& Hook : Scope.BeforeAll)
		{
			Hook();

			if (HasFatalFailure())
			{
				FailedScopes.Add(Scope.Ordinal);
				return false;
			}
		}
	}

	for (int32 Index = 0; Index < BeforeEachStack.Num(); ++Index)
	{
		BeforeEachStack[Index]();

		if (HasFatalFailure())
		{
			return false;
		}
	}

	return true;
}

void UModularSpec::RunAfterEachStack(const TArray<TFunction<void()>>& Stack)
{
	for (int32 Index = Stack.Num() - 1; Index >= 0; --Index)
	{
		Stack[Index]();
	}
}

void UModularSpec::ParkAfterEach()
{
	bAfterEachDeferred = true;
	DeferredAfterEachStack = AfterEachStack;
}

void UModularSpec::RunDeferredAfterEach()
{
	if (!bAfterEachDeferred)
	{
		return;
	}

	bAfterEachDeferred = false;
	AbandonLatentDone();

	const TArray<TFunction<void()>> Deferred = MoveTemp(DeferredAfterEachStack);
	DeferredAfterEachStack.Reset();

	RunAfterEachStack(Deferred);
}

void UModularSpec::AbandonLatentDone()
{
	if (LatentDone.IsValid())
	{
		LatentDone->bAbandoned.store(true, std::memory_order_release);
		LatentDone.Reset();
	}
}

void UModularSpec::PushDescription(const FString& Desc)
{
	Description.Add(Desc);
}

void UModularSpec::PopDescription()
{
	Description.RemoveAt(Description.Num() - 1);
}

FString UModularSpec::GetDescription() const
{
	FString Composed;
	for (int32 Index = 0; Index < Description.Num(); ++Index)
	{
		if (Description[Index].IsEmpty())
		{
			continue;
		}
		if (Composed.IsEmpty())
		{
			Composed = Description[Index];
		}
		else
		{
			Composed = FString::Printf(TEXT("%ls.%ls"), *Composed, *Description[Index]);
		}
	}
	return Composed;
}
