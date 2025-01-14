// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestRunner.h"

#if !UE_BUILD_SHIPPING && !WITH_EDITOR

#include "ISessionManager.h"
#include "ISessionServicesModule.h"
#include "Misc/App.h"

#include "IAutomationControllerModule.h"
#include "IAutomationControllerManager.h"
#include "IAutomationWindowModule.h"
#include "IAutomationWorkerModule.h"
#include "UObject/UObjectGlobals.h" // for StaticExec()

////////////////////////////////////////////////////////////////////////////////////////////////////

DEFINE_LOG_CATEGORY(InsightsTestRunner);

#define LOCTEXT_NAMESPACE "UE::Insights::TestRunner"

namespace UE::Insights
{

TSharedPtr<FTestRunner> FTestRunner::Instance;

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTestRunner::Run()
{
	FString ActualCmd = ScheduledCommand.Replace(TEXT("\""), TEXT(""));
	if (!ActualCmd.StartsWith(TEXT("Automation RunTests")))
	{
		UE_LOG(InsightsTestRunner, Warning, TEXT("[InsightsTestRunner] Command %s does not start with Automation RunTests. Command will be ignored."), *ScheduledCommand);
		return;
	}

	IAutomationControllerModule& AutomationControllerModule = FModuleManager::LoadModuleChecked<IAutomationControllerModule>(TEXT("AutomationController"));
	IAutomationControllerManagerRef AutomationControllerManager = AutomationControllerModule.GetAutomationController();

	AutomationControllerManager->OnTestsComplete().AddLambda([this]() { bIsRunningTests = false; });
	bIsRunningTests = true;

	OnTick = FTickerDelegate::CreateSP(this, &FTestRunner::Tick);
	OnTickHandle = FTSTicker::GetCoreTicker().AddTicker(OnTick, 1.0f);

	::StaticExec(NULL, *ActualCmd);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<FTestRunner> FTestRunner::CreateInstance()
{
	ensure(!FTestRunner::Instance.IsValid());
	if (FTestRunner::Instance.IsValid())
	{
		FTestRunner::Instance.Reset();
	}

	FTestRunner::Instance = MakeShared<FTestRunner>();

	return FTestRunner::Instance;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<FTestRunner> FTestRunner::Get()
{
	return FTestRunner::Instance;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FTestRunner::Tick(float DeltaTime)
{
	IAutomationWorkerModule& AutomationWorkerModule = FModuleManager::LoadModuleChecked<IAutomationWorkerModule>("AutomationWorker");
	IAutomationControllerModule& AutomationControllerModule = FModuleManager::LoadModuleChecked<IAutomationControllerModule>(TEXT("AutomationController"));

	AutomationControllerModule.Tick();
	AutomationWorkerModule.Tick();

	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FTestRunner::Initialize()
{
	ISessionServicesModule& SessionServicesModule = FModuleManager::LoadModuleChecked<ISessionServicesModule>("SessionServices");

	FApp::SetSessionName(TEXT("UnrealInsights"));
	auto SessionService = SessionServicesModule.GetSessionService();
	SessionService->Start();

	auto SessionManager = SessionServicesModule.GetSessionManager();

	FModuleManager::Get().LoadModule("AutomationWorker");
}

} // namespace UE::Insights

#undef LOCTEXT_NAMESPACE

#endif //UE_BUILD_SHIPPING && !WITH_EDITOR
