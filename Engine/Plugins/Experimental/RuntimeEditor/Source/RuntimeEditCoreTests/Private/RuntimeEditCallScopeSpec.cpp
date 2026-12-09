// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditCore/RuntimeEditCallScope.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/Async.h"
#include "Async/Future.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectGlobals.h"

BEGIN_DEFINE_SPEC(FRuntimeEditCallScopeSpec, "RuntimeEdit.Core.CallScope", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	FRuntimeEditRequester AssistantRequester;
	FRuntimeEditRequester SystemRequester;
END_DEFINE_SPEC(FRuntimeEditCallScopeSpec)

void FRuntimeEditCallScopeSpec::Define()
{
	using namespace UE::RuntimeEdit;

	BeforeEach([this]()
	{
		// The default object stands in for a player: the scope only copies the pointer and never resolves it.
		AssistantRequester.PlayerController = GetMutableDefault<APlayerController>();
		AssistantRequester.AccountableId = TEXT("RuntimeEditTest.Player");
		AssistantRequester.Origin = ERuntimeEditOrigin::PlayerConnection;
		AssistantRequester.bRequestedByAI = true;
		AssistantRequester.bApprovedByRequester = true;
		AssistantRequester.ApprovalId = TEXT("RuntimeEditTest.Approval");
		AssistantRequester.ToolCallId = TEXT("RuntimeEditTest.ToolCall");

		SystemRequester = FRuntimeEditRequester();
		SystemRequester.Origin = ERuntimeEditOrigin::System;
	});

	It(TEXT("captures nothing outside any scope"), [this]()
	{
		TestFalse(TEXT("Unset"), FCallScope::Capture().IsSet());
	});

	It(TEXT("captures the requester of the open scope"), [this]()
	{
		const FCallScope Scope(AssistantRequester);

		const TOptional<FRuntimeEditRequester> Captured = FCallScope::Capture();
		if (TestTrue(TEXT("Set"), Captured.IsSet()))
		{
			TestTrue(TEXT("Player"), Captured->PlayerController == AssistantRequester.PlayerController);
			TestEqual(TEXT("Accountable id"), Captured->AccountableId, AssistantRequester.AccountableId);
			TestEqual(TEXT("Origin"), Captured->Origin, ERuntimeEditOrigin::PlayerConnection);
			TestTrue(TEXT("Requested by an AI"), Captured->bRequestedByAI);
			TestTrue(TEXT("Approved"), Captured->bApprovedByRequester);
			TestEqual(TEXT("Approval id"), Captured->ApprovalId, AssistantRequester.ApprovalId);
			TestEqual(TEXT("Tool call id"), Captured->ToolCallId, AssistantRequester.ToolCallId);
		}
	});

	It(TEXT("captures the innermost scope, and the outer one again once the inner one closes"), [this]()
	{
		const FCallScope OuterScope(AssistantRequester);
		{
			const FCallScope InnerScope(SystemRequester);
			const TOptional<FRuntimeEditRequester> Inner = FCallScope::Capture();
			if (TestTrue(TEXT("Inner set"), Inner.IsSet()))
			{
				TestFalse(TEXT("Inner has no player"), Inner->PlayerController.IsValid());
				TestEqual(TEXT("Inner origin"), Inner->Origin, ERuntimeEditOrigin::System);
				TestFalse(TEXT("Inner not by an AI"), Inner->bRequestedByAI);
				TestFalse(TEXT("Inner not approved"), Inner->bApprovedByRequester);
			}
		}

		const TOptional<FRuntimeEditRequester> Outer = FCallScope::Capture();
		if (TestTrue(TEXT("Outer set"), Outer.IsSet()))
		{
			TestTrue(TEXT("Outer player"), Outer->PlayerController == AssistantRequester.PlayerController);
			TestEqual(TEXT("Outer origin"), Outer->Origin, ERuntimeEditOrigin::PlayerConnection);
			TestTrue(TEXT("Outer by an AI"), Outer->bRequestedByAI);
			TestTrue(TEXT("Outer approved"), Outer->bApprovedByRequester);
		}
	});

	It(TEXT("keeps a captured copy after its scope closed"), [this]()
	{
		TOptional<FRuntimeEditRequester> Captured;
		{
			const FCallScope Scope(AssistantRequester);
			Captured = FCallScope::Capture();
		}

		TestFalse(TEXT("Nothing open any more"), FCallScope::Capture().IsSet());
		if (TestTrue(TEXT("Copy set"), Captured.IsSet()))
		{
			TestTrue(TEXT("Copy player"), Captured->PlayerController == AssistantRequester.PlayerController);
			TestEqual(TEXT("Copy origin"), Captured->Origin, ERuntimeEditOrigin::PlayerConnection);
			TestEqual(TEXT("Copy tool call id"), Captured->ToolCallId, AssistantRequester.ToolCallId);
		}
	});

	It(TEXT("hands a captured copy to another thread intact"), [this]()
	{
		if (!FPlatformProcess::SupportsMultithreading())
		{
			AddInfo(TEXT("Skipped: this process runs without threads."));
			return;
		}

		TOptional<FRuntimeEditRequester> Captured;
		{
			const FCallScope Scope(AssistantRequester);
			Captured = FCallScope::Capture();
		}

		const FRuntimeEditRequester Expected = AssistantRequester;
		TFuture<bool> OtherThreadSawTheCopy = Async(EAsyncExecution::Thread, [Captured, Expected]()
		{
			// Compares the weak pointers without resolving them: resolving is for the game thread only.
			return Captured.IsSet()
				&& Captured->PlayerController.HasSameIndexAndSerialNumber(Expected.PlayerController)
				&& Captured->AccountableId == Expected.AccountableId
				&& Captured->Origin == Expected.Origin
				&& Captured->bRequestedByAI == Expected.bRequestedByAI
				&& Captured->bApprovedByRequester == Expected.bApprovedByRequester
				&& Captured->ApprovalId == Expected.ApprovalId
				&& Captured->ToolCallId == Expected.ToolCallId;
		});

		TestTrue(TEXT("Other thread saw the copy"), OtherThreadSawTheCopy.Get());
	});

	It(TEXT("is not seen from another thread"), [this]()
	{
		if (!FPlatformProcess::SupportsMultithreading())
		{
			// Async would run the check on this thread, where the scope is open.
			AddInfo(TEXT("Skipped: this process runs without threads."));
			return;
		}

		const FCallScope Scope(AssistantRequester);

		TFuture<bool> OtherThreadSawNothing = Async(EAsyncExecution::Thread, []()
		{
			return !FCallScope::Capture().IsSet();
		});

		TestTrue(TEXT("Other thread saw no scope"), OtherThreadSawNothing.Get());
		TestTrue(TEXT("This thread still sees it"), FCallScope::Capture().IsSet());
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
