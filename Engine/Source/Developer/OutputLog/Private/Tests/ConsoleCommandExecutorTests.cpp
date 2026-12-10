// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "ConsoleInputBoxParameters.h"
#include "Containers/Array.h"
#include "Features/IModularFeatures.h"
#include "Framework/Commands/InputChord.h"
#include "HAL/IConsoleManager.h"
#include "Internationalization/Text.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/NamePermissionList.h"
#include "Misc/ScopeExit.h"
#include "OutputLogModule.h"
#include "SOutputLog.h"
#include "UObject/NameTypes.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"

namespace UE::OutputLog::Tests
{
	class FTestCommandExecutor : public IConsoleCommandExecutor
	{
	public:
		explicit FTestCommandExecutor(FName InName, const FText& InDisplayName)
			: Name(InName)
			, DisplayName(InDisplayName)
		{
		}

		virtual FName GetName() const override
		{
			return Name;
		}
		virtual FText GetDisplayName() const override
		{
			return DisplayName;
		}
		virtual FText GetDescription() const override
		{
			return DisplayName;
		}
		virtual FText GetHintText() const override
		{
			return DisplayName;
		}
		virtual void GetSuggestedCompletions(const TCHAR* Input, TArray<FConsoleSuggestion>& Out) override
		{
		}
		virtual void GetExecHistory(TArray<FString>& Out) override
		{
		}
		virtual bool Exec(const TCHAR* Input) override
		{
			return true;
		}
		virtual bool AllowHotKeyClose() const override
		{
			return true;
		}
		virtual bool AllowMultiLine() const override
		{
			return false;
		}
		virtual FInputChord GetHotKey() const override
		{
			return FInputChord();
		}
		virtual FInputChord GetIterateExecutorHotKey() const override
		{
			return FInputChord();
		}

	private:
		FName Name;
		FText DisplayName;
	};

	class STestConsoleInputBox : public SConsoleInputBox
	{
	public:
		void CycleExecutor()
		{
			MakeNextCommandExecutorActive();
		}

		void SubmitCommand(const FText& Command)
		{
			OnTextCommitted(Command, ETextCommit::OnEnter);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOutputLogExecutorUpdatesTest, "System.OutputLog.ConsoleCommandExecutors.RegistrationAndPermissions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOutputLogExecutorUpdatesTest::RunTest(const FString& Parameters)
{
	using namespace UE::OutputLog::Tests;
	FOutputLogModule& Module = FOutputLogModule::Get();
	FNamePermissionList& Permissions = *Module.GetConsoleCommandExecutorPermissionList();
	const FName Owner = "OutputLogExecutorUpdatesTest";
	FString SavedPreferredExecutor;
	const bool bHadPreferredExecutor = GConfig->GetString(TEXT("OutputLog"), TEXT("PreferredCommandExecutor"), SavedPreferredExecutor, GEditorPerProjectIni);
	ON_SCOPE_EXIT
	{
		if (bHadPreferredExecutor)
		{
			GConfig->SetString(TEXT("OutputLog"), TEXT("PreferredCommandExecutor"), *SavedPreferredExecutor, GEditorPerProjectIni);
		}
		else
		{
			GConfig->RemoveKey(TEXT("OutputLog"), TEXT("PreferredCommandExecutor"), GEditorPerProjectIni);
		}
	};
	FNamePermissionList SavedPermissions;
	SavedPermissions.Append(Permissions);
	Permissions.UnregisterOwners(Permissions.GetOwnerNames());
	ON_SCOPE_EXIT
	{
		Permissions.UnregisterOwner(Owner);
		Permissions.Append(SavedPermissions);
	};

	FTestCommandExecutor First("OutputLogTestFirst", FText::FromString(TEXT("A test executor")));
	FTestCommandExecutor Second("OutputLogTestSecond", FText::FromString(TEXT("B test executor")));
	Permissions.AddAllowListItem(Owner, First.GetName());
	Permissions.AddAllowListItem(Owner, Second.GetName());
	IModularFeatures& Features = IModularFeatures::Get();
	bool bFirstRegistered = false;
	bool bSecondRegistered = false;
	ON_SCOPE_EXIT
	{
		if (bFirstRegistered)
		{
			Features.UnregisterModularFeature(IConsoleCommandExecutor::ModularFeatureName(), &First);
		}
		if (bSecondRegistered)
		{
			Features.UnregisterModularFeature(IConsoleCommandExecutor::ModularFeatureName(), &Second);
		}
	};

	int32 NotifiedExecutorCount = INDEX_NONE;
	const FDelegateHandle Handle = Module.OnAllowedConsoleCommandExecutorsChanged().AddLambda([&Module, &NotifiedExecutorCount]()
	{
		NotifiedExecutorCount = Module.GetAllowedConsoleCommandExecutors().Num();
	});
	ON_SCOPE_EXIT
	{
		Module.OnAllowedConsoleCommandExecutorsChanged().Remove(Handle);
	};

	const UE::OutputLog::FConsoleInputBoxCreationResult Input = Module.MakeConsoleInputBox(UE::OutputLog::FConsoleInputBoxCreationParams());
	Input.ConsoleInputBox->SlatePrepass();
	TestTrue(TEXT("No registered permitted executor hides the local console"), Input.ConsoleInputBox->GetVisibility() == EVisibility::Collapsed);

	Features.RegisterModularFeature(IConsoleCommandExecutor::ModularFeatureName(), &Second);
	bSecondRegistered = true;
	Input.ConsoleInputBox->SlatePrepass();
	TestEqual(TEXT("Registration notifications see the refreshed cache"), NotifiedExecutorCount, 1);
	TestEqual(TEXT("The existing input selects the newly registered executor"), Input.ExposedEditableTextBox->GetHintText().ToString(), Second.GetHintText().ToString());
	TestTrue(TEXT("A permitted executor shows the local console unless globally hidden"), Input.ConsoleInputBox->GetVisibility() == (Module.ShouldHideConsole() ? EVisibility::Collapsed : EVisibility::Visible));

	Features.RegisterModularFeature(IConsoleCommandExecutor::ModularFeatureName(), &First);
	bFirstRegistered = true;
	Input.ConsoleInputBox->SlatePrepass();
	TestEqual(TEXT("The default executor follows display-name order"), Input.ExposedEditableTextBox->GetHintText().ToString(), First.GetHintText().ToString());
	TSharedRef<STestConsoleInputBox> CyclingInput = SNew(STestConsoleInputBox);
	CyclingInput->CycleExecutor();
	CyclingInput->SlatePrepass();
	TestEqual(TEXT("Keyboard cycling follows the same order"), CyclingInput->GetEditableTextBox()->GetHintText().ToString(), Second.GetHintText().ToString());

	Permissions.AddDenyListItem(Owner, First.GetName());
	Input.ConsoleInputBox->SlatePrepass();
	TestEqual(TEXT("Permission notifications see the refreshed cache"), NotifiedExecutorCount, 1);
	TestEqual(TEXT("Denying the active executor selects a permitted replacement"), Input.ExposedEditableTextBox->GetHintText().ToString(), Second.GetHintText().ToString());

	Features.UnregisterModularFeature(IConsoleCommandExecutor::ModularFeatureName(), &Second);
	bSecondRegistered = false;
	Input.ConsoleInputBox->SlatePrepass();
	TestEqual(TEXT("Unregistration notifications exclude the removed executor"), NotifiedExecutorCount, 0);
	TestTrue(TEXT("Removing the last permitted executor hides an existing console"), Input.ConsoleInputBox->GetVisibility() == EVisibility::Collapsed);
	TestTrue(TEXT("The input no longer retains the removed executor"), Input.ExposedEditableTextBox->GetHintText().IsEmpty());

	Permissions.RemoveDenyListItem(Owner, First.GetName());
	Input.ConsoleInputBox->SlatePrepass();
	TestEqual(TEXT("Restoring permission reselects a registered executor"), Input.ExposedEditableTextBox->GetHintText().ToString(), First.GetHintText().ToString());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOutputLogCustomHandlersTest, "System.OutputLog.ConsoleCommandExecutors.CustomHandlers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOutputLogCustomHandlersTest::RunTest(const FString& Parameters)
{
	using namespace UE::OutputLog::Tests;
	FOutputLogModule& Module = FOutputLogModule::Get();
	FNamePermissionList& Permissions = *Module.GetConsoleCommandExecutorPermissionList();
	const FName Owner = "OutputLogCustomHandlersTest";
	Permissions.AddDenyListAll(Owner);
	ON_SCOPE_EXIT
	{
		Permissions.UnregisterOwner(Owner);
	};
	TestTrue(TEXT("The test runs without local executors"), Module.GetAllowedConsoleCommandExecutors().IsEmpty());

	UE::OutputLog::FConsoleInputBoxCreationParams Params;
	FName InterceptedExecutor;
	FString InterceptedCommand;
	Params.OnInterceptConsoleCommand = UE::OutputLog::FInterceptConsoleCommandDelegate::CreateLambda([&InterceptedExecutor, &InterceptedCommand](const FName& Executor, const FString& Command)
	{
		InterceptedExecutor = Executor;
		InterceptedCommand = Command;
		return true;
	});
	const UE::OutputLog::FConsoleInputBoxCreationResult Input = Module.MakeConsoleInputBox(Params);
	Input.ConsoleInputBox->SlatePrepass();
	TestTrue(TEXT("A bound interceptor keeps the input visible unless globally hidden"), Input.ConsoleInputBox->GetVisibility() == (Module.ShouldHideConsole() ? EVisibility::Collapsed : EVisibility::Visible));
	TSharedRef<STestConsoleInputBox> InterceptInput = SNew(STestConsoleInputBox).OnInterceptConsoleCommand(Params.OnInterceptConsoleCommand);
	InterceptInput->SubmitCommand(FText::FromString(TEXT("test intercepted command")));
	TestEqual(TEXT("Interception works without a local executor"), InterceptedCommand, FString(TEXT("test intercepted command")));
	TestEqual(TEXT("Interception uses NAME_None without a local executor"), InterceptedExecutor, NAME_None);

	FString CustomCommand;
	TSharedRef<STestConsoleInputBox> CustomInput = SNew(STestConsoleInputBox)
		.ConsoleCommandCustomExec(SConsoleInputBox::FExecuteConsoleCommand::CreateLambda([&CustomCommand](const FString& Command)
		{
			CustomCommand = Command;
		}));
	CustomInput->SubmitCommand(FText::FromString(TEXT("test custom command")));
	TestEqual(TEXT("Custom execution works without a local executor"), CustomCommand, FString(TEXT("test custom command")));
	IConsoleVariable* HideConsole = IConsoleManager::Get().FindConsoleVariable(TEXT("OutputLogModule.HideConsole"));
	if (!TestNotNull(TEXT("The global hide override exists"), HideConsole))
	{
		return false;
	}
	const bool bWasHidden = HideConsole->GetBool();
	ON_SCOPE_EXIT
	{
		HideConsole->SetWithCurrentPriority(bWasHidden);
	};
	HideConsole->SetWithCurrentPriority(true);
	Input.ConsoleInputBox->SlatePrepass();
	TestTrue(TEXT("The global hide override hides an intercepted console"), Input.ConsoleInputBox->GetVisibility() == EVisibility::Collapsed);
	HideConsole->SetWithCurrentPriority(false);
	Input.ConsoleInputBox->SlatePrepass();
	TestTrue(TEXT("Clearing the global override restores the intercepted console"), Input.ConsoleInputBox->GetVisibility() == EVisibility::Visible);
	return true;
}

#endif
