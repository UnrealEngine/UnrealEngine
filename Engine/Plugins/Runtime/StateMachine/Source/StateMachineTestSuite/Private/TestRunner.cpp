// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestRunner.h"

#include "Engine/Level.h"
#include "Engine/World.h"
#include "VerseVM/VVMContentScope.h"

#include "StateMachineTestSuite.test_runner_base.gen.ipp"
#include "StateMachineTestSuite.test_runner_native_base.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TestRunner)

namespace verse
{
	TEST_RUNNER_BASE_IMPL();

	void test_runner_base::BeginPlay()
	{
		Super::BeginPlay();

		UObject* ContentScopeInstantiationOuter = GetLevel();
		UWorld* World = GetWorld();
		if (ContentScopeInstantiationOuter && World && World->GetAuthGameMode())
		{
			TSharedRef<verse::FContentScope> ContentScope = verse::MakeContentScope(ContentScopeInstantiationOuter);
			ContentScope->SetOwner(this);
			ContentScope->SetCreatorDebugNameFromObject(this);

			FContentScopeGuard ContentScopeGuard(ContentScope);
			AutoRTFM::Transact([this]
				{
					OnBeginTask = OnBegin(FExecutionContext::GetActiveContext());
				});
			ContentScope->ResetTerminationState();
		}
	}

	void test_runner_base::EndPlay(const EEndPlayReason::Type EndPlayReason)
	{
		UWorld* World = GetWorld();
		if (World && World->GetAuthGameMode())
		{
			FExecutionContext ExecContext = FExecutionContext::GetActiveContext();

			if (OnBeginTask)
			{
				if (OnBeginTask.Active())
				{
					OnBeginTask.Cancel(ExecContext);
				}
				OnBeginTask = nullptr;
			}
		}
		Super::EndPlay(EndPlayReason);
	}

} // namespace verse
