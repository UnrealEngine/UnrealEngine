// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantSubsystem.h"

#include "Containers/UnrealString.h"
#include "Editor.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"
#include "UObject/ObjectPtr.h"

#include "AIAssistant.h"
#include "AIAssistantLog.h"
#include "AIAssistantPythonExecutor.h"
#include "AIAssistantWebBrowser.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AIAssistantSubsystem)


using namespace UE::AIAssistant;
using namespace UE::AIAssistant::PythonExecutor;

//
// Statics.
//

TValueOrError<TObjectPtr<UAIAssistantSubsystem>, FString> UAIAssistantSubsystem::Get(
	const FString& WarningMessage)
{
	// Local function to construct error to return and optionally log a warning.
	auto MaybeWarnOnError = [&WarningMessage](const FString& ErrorMessage)
	{
		if (!WarningMessage.IsEmpty())
		{
			UE_LOG(LogAIAssistant, Warning, TEXT("%s: %s"), *WarningMessage, *ErrorMessage);
		}
		return MakeError(ErrorMessage);
	};

	if (!GEditor)
	{
		return MaybeWarnOnError(TEXT("Editor is not available"));
	}

	TObjectPtr<UAIAssistantSubsystem> AssistantSubsystem(
		GEditor->GetEditorSubsystem<UAIAssistantSubsystem>());

	if (!AssistantSubsystem)
	{
		return MaybeWarnOnError(TEXT("AI Assistant subsystem is not available"));
	}

	return MakeValue(AssistantSubsystem);
}

FAIAssistantModule& UAIAssistantSubsystem::GetAIAssistantModule()
{
	return FModuleManager::LoadModuleChecked<FAIAssistantModule>(UE_PLUGIN_NAME);
}

// Get the assistant web browser.
TSharedPtr<SAIAssistantWebBrowser> UAIAssistantSubsystem::GetAIAssistantWebBrowserWidget()
{
	auto AIAssistantWebBrowserWidget = GetAIAssistantModule().GetAIAssistantWebBrowserWidget();
	check(AIAssistantWebBrowserWidget.IsValid());
	return AIAssistantWebBrowserWidget;
}

//
// UAIAssistantSubsystem
//

void UAIAssistantSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
}

void UAIAssistantSubsystem::Deinitialize()
{
	Super::Deinitialize();
}

/*no:static*/ FString UAIAssistantSubsystem::ExecutePythonScriptViaJavaScript(const FString& Code)
{
	FString CodeOutput;
	ExecutePythonScript(Code, &CodeOutput);

	if (CodeOutput.IsEmpty())
	{
		CodeOutput = TEXT("Code executed successfully.");
	}

	return CodeOutput;
}


/*no:static*/ void UAIAssistantSubsystem::ShowContextMenuViaJavaScript(const FString& SelectedString, const int32 ClientX, const int32 ClientY) const
{
	GetAIAssistantModule().ShowContextMenu(SelectedString, FVector2f(ClientX, ClientY));
}

