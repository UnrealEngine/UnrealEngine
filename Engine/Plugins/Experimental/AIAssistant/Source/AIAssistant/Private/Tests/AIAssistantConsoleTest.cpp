// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "Misc/StringOutputDevice.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/NameTypes.h"

#include "AIAssistantConsole.h"
#include "Tests/AIAssistantProjectIdConsoleVar.h"
#include "Tests/AIAssistantTestFlags.h"
#include "Tests/AIAssistantUefnModeConsoleVar.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::AIAssistant;

BEGIN_DEFINE_SPEC(
	FAIAssistantConsoleSpec,
	"AIAssistant.Assistant.Console",
	AIAssistantTest::Flags)
END_DEFINE_SPEC(FAIAssistantConsoleSpec)

void FAIAssistantConsoleSpec::Define()
{
	Describe(TEXT("UefnMode"), [this]
	{
		It(TEXT("registers its console variable"), [this]
		{
			TestTrue(
				*FString::Printf(TEXT("%s Exists"), *UefnModeConsoleVariableName),
				FindUefnModeConsoleVariable() != nullptr);
		});
	});

	Describe(TEXT("UefnModeSubscription"), [this]
	{
		It(TEXT("notifies its callback on construction"), [this]
		{
			if (!TestNotNull(TEXT("UefnModeConsoleVariable"), FindUefnModeConsoleVariable()))
			{
				return;
			}

			ScopedUefnModeConsoleVariableRestorer Restorer;
			bool bCalledOnConstruction = false;
			FUefnModeSubscription Subscription(
				[&bCalledOnConstruction](bool) -> void
				{
					bCalledOnConstruction = true;
				});

			TestTrue(TEXT("NotifiedOnConstruction"), bCalledOnConstruction);
		});

		It(TEXT("notifies its callback when the value changes"), [this]
		{
			auto* UefnModeConsoleVariable = FindUefnModeConsoleVariable();
			if (!TestNotNull(TEXT("UefnModeConsoleVariable"), UefnModeConsoleVariable))
			{
				return;
			}

			auto Restorer = MakeShared<ScopedUefnModeConsoleVariableRestorer>();
			auto NumberOfNotifications = MakeShared<int>(0);
			auto bLastValue = MakeShared<TOptional<bool>>();
			auto Subscription = MakeShared<FUefnModeSubscription>(
				[NumberOfNotifications, bLastValue](bool bValue) -> void
				{
					(*NumberOfNotifications)++;
					bLastValue->Emplace(bValue);
				});

			bool bNewValue = !IsUefnMode();
			UefnModeConsoleVariable->Set(bNewValue);

			// Console variables update notifications are batched and sent asynchronously so check
			// for the change from a latent command.
			AddCommand(
				new FDelayedFunctionLatentCommand(
					[this, NumberOfNotifications, bLastValue, UefnModeConsoleVariable, bNewValue,
					 Subscription, Restorer]
					{
						// 1 for construction + 1 for an initial change.
						int ExpectedNumberOfNotifications = 2;
						TestEqual(
							TEXT("ExpectedNotifications"),
							*NumberOfNotifications, ExpectedNumberOfNotifications);

						if (bLastValue->IsSet())
						{
							TestEqual(
								TEXT("NotifiedWithValue"), bNewValue, bLastValue->GetValue());
						}
					},
					ConsoleVariableUpdateDelayInSeconds));
		});

		It(TEXT("does not notify when the value is rewritten unchanged"), [this]
		{
			auto* UefnModeConsoleVariable = FindUefnModeConsoleVariable();
			if (!TestNotNull(TEXT("UefnModeConsoleVariable"), UefnModeConsoleVariable))
			{
				return;
			}

			auto Restorer = MakeShared<ScopedUefnModeConsoleVariableRestorer>();
			auto NumberOfNotifications = MakeShared<int>(0);
			auto Subscription = MakeShared<FUefnModeSubscription>(
				[NumberOfNotifications](bool) -> void
				{
					(*NumberOfNotifications)++;
				});

			bool bNewValue = IsUefnMode();
			UefnModeConsoleVariable->Set(bNewValue);

			// Console variables update notifications are batched and sent asynchronously so check
			// for the change from a latent command.
			AddCommand(
				new FDelayedFunctionLatentCommand(
					[this, NumberOfNotifications, UefnModeConsoleVariable, Subscription, Restorer]
					{
						int ExpectedNumberOfNotifications = 1;  // 1 for construction
						TestEqual(
							TEXT("ExpectedNotifications"),
							*NumberOfNotifications, ExpectedNumberOfNotifications);
					},
					ConsoleVariableUpdateDelayInSeconds));
		});

		It(TEXT("does not notify once it has been destroyed"), [this]
		{
			auto* UefnModeConsoleVariable = FindUefnModeConsoleVariable();
			if (!TestNotNull(TEXT("UefnModeConsoleVariable"), UefnModeConsoleVariable))
			{
				return;
			}

			auto Restorer = MakeShared<ScopedUefnModeConsoleVariableRestorer>();
			auto NumberOfNotifications = MakeShared<int>(0);
			{
				FUefnModeSubscription Subscription(
					[NumberOfNotifications](bool) -> void
					{
						(*NumberOfNotifications)++;
					});
			}

			bool bNewValue = !IsUefnMode();
			UefnModeConsoleVariable->Set(bNewValue);

			// Console variables update notifications are batched and sent asynchronously so check
			// for the change from a latent command.
			AddCommand(
				new FDelayedFunctionLatentCommand(
					[this, NumberOfNotifications, UefnModeConsoleVariable, Restorer]
					{
						int ExpectedNumberOfNotifications = 1;  // 1 for construction
						TestEqual(
							TEXT("ExpectedNotifications"),
							*NumberOfNotifications, ExpectedNumberOfNotifications);
					},
					ConsoleVariableUpdateDelayInSeconds));
		});
	});

	Describe(TEXT("HostMode"), [this]
	{
		It(TEXT("rejects console overrides of the host's value"), [this]
		{
			IConsoleVariable* HostMode = FindUefnModeConsoleVariable();
			if (!TestNotNull(TEXT("Host mode variable"), HostMode))
			{
				return;
			}

			ScopedUefnModeConsoleVariableRestorer Restorer;
			TestTrue(TEXT("Console is read-only"), HostMode->TestFlags(ECVF_ReadOnly));
			TestEqual(TEXT("Host priority"), HostMode->GetFlags() & ECVF_SetByMask, uint32(ECVF_SetByCode));

			for (bool bHostMode : {false, true})
			{
				HostMode->Set(bHostMode, ECVF_SetByCode);
				TestEqual(TEXT("Native host update"), HostMode->GetBool(), bHostMode);
				for (const TCHAR* Command : {TEXT("ai.assistant.uefn"), TEXT("setcvar ai.assistant.uefn")})
				{
					FStringOutputDevice Output;
					IConsoleManager::Get().ProcessUserConsoleInput(
						*FString::Printf(TEXT("%s %d"), Command, bHostMode ? 0 : 1), Output, nullptr);
					TestEqual(*FString::Printf(TEXT("'%s' cannot override host"), Command), HostMode->GetBool(), bHostMode);
				}
			}
		});

		It(TEXT("restores the default when an override has no host value beneath it"), [this]
		{
			IConsoleVariable* HostMode = FindUefnModeConsoleVariable();
			if (!TestNotNull(TEXT("Host mode variable"), HostMode))
			{
				return;
			}

			ScopedUefnModeConsoleVariableRestorer Restorer;
			// Without a host, the history holds no Code entry but can hold a configuration value. Preview
			// priority keeps tagged entries apart, so cleanup removes only the entry this test adds. The
			// Code entry is set first so that the unset removes it even when nothing has set Code yet.
			const FName Tag(TEXT("OverrideWithoutHostRestoresDefault"));
			HostMode->Set(HostMode->GetBool(), ECVF_SetByCode);
			HostMode->Unset(ECVF_SetByCode);
			HostMode->Set(true, ECVF_SetByPreview, Tag);

			FStringOutputDevice Output;
			IConsoleManager::Get().ProcessUserConsoleInput(TEXT("setcvar ai.assistant.uefn 1"), Output, nullptr);
			TestFalse(TEXT("Override falls back to the UE default"), HostMode->GetBool());
			TestEqual(TEXT("Default priority"), HostMode->GetFlags() & ECVF_SetByMask, uint32(ECVF_SetByCode));

			HostMode->Unset(ECVF_SetByPreview, Tag);
		});

		It(TEXT("notifies existing subscribers of a change pending when another subscribes"), [this]
		{
			IConsoleVariable* HostMode = FindUefnModeConsoleVariable();
			if (!TestNotNull(TEXT("Host mode variable"), HostMode))
			{
				return;
			}

			ScopedUefnModeConsoleVariableRestorer Restorer;
			IConsoleManager::Get().CallAllConsoleVariableSinks();
			const bool bInitialMode = HostMode->GetBool();
			TArray<bool> FirstValues;
			FUefnModeSubscription FirstSubscriber([&FirstValues](bool bValue) { FirstValues.Add(bValue); });

			HostMode->Set(!bInitialMode, ECVF_SetByCode);
			// Subscribing again while the change is pending must not hide it from the first subscriber.
			TArray<bool> SecondValues;
			FUefnModeSubscription SecondSubscriber([&SecondValues](bool bValue) { SecondValues.Add(bValue); });
			IConsoleManager::Get().CallAllConsoleVariableSinks();

			TestEqual(TEXT("First subscriber receives the pending change"), FirstValues, TArray<bool>({bInitialMode, !bInitialMode}));
			TestEqual(TEXT("Second subscriber receives the pending mode once"), SecondValues, TArray<bool>({!bInitialMode}));
		});

		It(TEXT("notifies a new subscriber when a pending change reverts"), [this]
		{
			IConsoleVariable* HostMode = FindUefnModeConsoleVariable();
			if (!TestNotNull(TEXT("Host mode variable"), HostMode))
			{
				return;
			}

			ScopedUefnModeConsoleVariableRestorer Restorer;
			IConsoleManager::Get().CallAllConsoleVariableSinks();
			const bool bInitialMode = HostMode->GetBool();
			TArray<bool> ExistingValues;
			FUefnModeSubscription ExistingSubscriber([&ExistingValues](bool bValue) { ExistingValues.Add(bValue); });

			// The new subscriber starts with the pending mode, which then changes back before the sink runs.
			HostMode->Set(!bInitialMode, ECVF_SetByCode);
			TArray<bool> NewValues;
			FUefnModeSubscription NewSubscriber([&NewValues](bool bValue) { NewValues.Add(bValue); });
			HostMode->Set(bInitialMode, ECVF_SetByCode);
			IConsoleManager::Get().CallAllConsoleVariableSinks();

			TestEqual(TEXT("Existing subscriber sees no net change"), ExistingValues, TArray<bool>({bInitialMode}));
			TestEqual(TEXT("New subscriber returns to the host mode"), NewValues, TArray<bool>({!bInitialMode, bInitialMode}));
		});
	});
}

BEGIN_DEFINE_SPEC(
	FAIAssistantConsoleProjectId,
	"AIAssistant.Assistant.Console.ProjectId",
	AIAssistantTest::Flags)
	IConsoleVariable* ProjectIdConsoleVariable = nullptr;
	TUniquePtr<ScopedProjectIdConsoleVariableRestorer> Restorer;

	// Runs Work after the engine tick that delivers batched console variable change
	// notifications. Work settles the latent test itself, so it can chain another wait.
	void RunAfterConsoleVariableUpdate(TFunction<void()>&& Work);
END_DEFINE_SPEC(FAIAssistantConsoleProjectId)

namespace
{
	// A distinct value per test. Notification is edge triggered on the console variable's
	// value, and the restore an earlier test queued may not have been delivered yet, so a
	// value shared between tests would make them order dependent.
	const TCHAR* ChangedProjectId = TEXT("2b0a5f1c-3d4e-4a6b-8c9d-0e1f2a3b4c5d");
	const TCHAR* RepeatedProjectId = TEXT("7f6e5d4c-3b2a-4190-8877-665544332211");
	const TCHAR* UnsubscribedProjectId = TEXT("9a8b7c6d-5e4f-4302-9110-aabbccddeeff");
}

void FAIAssistantConsoleProjectId::RunAfterConsoleVariableUpdate(TFunction<void()>&& Work)
{
	AddCommand(new FDelayedFunctionLatentCommand(
		MoveTemp(Work), ConsoleVariableUpdateDelayInSeconds));
}

void FAIAssistantConsoleProjectId::Define()
{
	BeforeEach([this]
		{
			ProjectIdConsoleVariable = FindProjectIdConsoleVariable();
			Restorer = MakeUnique<ScopedProjectIdConsoleVariableRestorer>();
		});

	AfterEach([this]
		{
			Restorer.Reset();
		});

	It(TEXT("registers a console variable for the host's project id"), [this]
		{
			TestNotNull(TEXT("ProjectIdConsoleVariable"), ProjectIdConsoleVariable);
		});

	LatentIt(TEXT("notifies a subscriber when the project id changes"),
		[this](const FDoneDelegate& Done)
		{
			if (!TestNotNull(TEXT("ProjectIdConsoleVariable"), ProjectIdConsoleVariable) ||
				!ProjectIdConsoleVariable)
			{
				Done.Execute();
				return;
			}

			const TSharedRef<int32> NotificationCount = MakeShared<int32>(0);
			const TSharedRef<FProjectIdSubscription> Subscription =
				MakeShared<FProjectIdSubscription>(
					[NotificationCount]() -> void { ++(*NotificationCount); });

			ProjectIdConsoleVariable->Set(ChangedProjectId);

			RunAfterConsoleVariableUpdate(
				[this, Done, NotificationCount, Subscription]
				{
					TestEqual(TEXT("NotificationCount"), *NotificationCount, 1);
					Done.Execute();
				});
		});

	// Writing the same value again is not a change, so the guard must suppress the second
	// notification.
	LatentIt(TEXT("does not notify a subscriber again when the project id is rewritten unchanged"),
		[this](const FDoneDelegate& Done)
		{
			if (!TestNotNull(TEXT("ProjectIdConsoleVariable"), ProjectIdConsoleVariable) ||
				!ProjectIdConsoleVariable)
			{
				Done.Execute();
				return;
			}

			const TSharedRef<int32> NotificationCount = MakeShared<int32>(0);
			const TSharedRef<FProjectIdSubscription> Subscription =
				MakeShared<FProjectIdSubscription>(
					[NotificationCount]() -> void { ++(*NotificationCount); });

			ProjectIdConsoleVariable->Set(RepeatedProjectId);

			// The first write has to reach the sink before the second one is made. Both in
			// one frame would collapse into a single change and never exercise the guard.
			RunAfterConsoleVariableUpdate(
				[this, Done, NotificationCount, Subscription]
				{
					if (!TestEqual(
						TEXT("NotificationCountAfterChange"), *NotificationCount, 1))
					{
						Done.Execute();
						return;
					}

					ProjectIdConsoleVariable->Set(RepeatedProjectId);

					RunAfterConsoleVariableUpdate(
						[this, Done, NotificationCount, Subscription]
						{
							TestEqual(
								TEXT("NotificationCountAfterRewrite"), *NotificationCount, 1);
							Done.Execute();
						});
				});
		});

	LatentIt(TEXT("does not notify a subscriber that has been destroyed"),
		[this](const FDoneDelegate& Done)
		{
			if (!TestNotNull(TEXT("ProjectIdConsoleVariable"), ProjectIdConsoleVariable) ||
				!ProjectIdConsoleVariable)
			{
				Done.Execute();
				return;
			}

			const TSharedRef<int32> NotificationCount = MakeShared<int32>(0);
			{
				FProjectIdSubscription Subscription(
					[NotificationCount]() -> void { ++(*NotificationCount); });
			}

			ProjectIdConsoleVariable->Set(UnsubscribedProjectId);

			RunAfterConsoleVariableUpdate(
				[this, Done, NotificationCount]
				{
					TestEqual(TEXT("NotificationCount"), *NotificationCount, 0);
					Done.Execute();
				});
		});
}

#endif