// Copyright Epic Games, Inc. All Rights Reserved.


#include "AIAssistantSubsystem.h"

#include "Editor.h"
#include "Internationalization/Regex.h"
#include "Modules/ModuleManager.h"
#include "Templates/Tuple.h"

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


FAIAssistantModule& UAIAssistantSubsystem::GetAIAssistantModule()
{
	return FModuleManager::LoadModuleChecked<FAIAssistantModule>(UE_PLUGIN_NAME);
}


FWebApi& UAIAssistantSubsystem::GetWebApi()
{
	auto WebBrowserWidget = GetAIAssistantModule().GetAIAssistantWebBrowserWidget();
	check(WebBrowserWidget);
	return WebBrowserWidget->GetWebApi();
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


/*static*/ void UAIAssistantSubsystem::NewChatThread()
{
	GetWebApi().CreateConversation();
}


/*static*/ void UAIAssistantSubsystem::SendUserPrompt(
	const FString& VisiblePrompt, const FString& HiddenContext)
{
	FAddMessageToConversationOptions Options;
	auto& Message = Options.Message;
	Message.MessageRole = EMessageRole::User;
	auto& MessageContent = Message.MessageContent;
	for (const auto& PromptAndVisible : {
			TPair<const FString&, bool>(VisiblePrompt, true),
			TPair<const FString&, bool>(HiddenContext, false),
		})
	{
		const auto& Prompt = PromptAndVisible.Key;
		bool bVisible = PromptAndVisible.Value;
		if (Prompt.IsEmpty()) continue;

		auto& MessageContentItem = MessageContent.Emplace_GetRef();
		MessageContentItem.bVisibleToUser = bVisible;
		MessageContentItem.ContentType = EMessageContentType::Text;
		MessageContentItem.Content.Emplace<FTextMessageContent>();
		MessageContentItem.Content.Get<FTextMessageContent>().Text = Prompt;
	}
	GetWebApi().AddMessageToConversation(Options);
}


/*no:static*/ FString UAIAssistantSubsystem::ExecutePythonScriptViaJavaScript(const FString& Code)
{
	FString CodeOutput;
	ExecutePythonScript(Code, &CodeOutput);

	if (CodeOutput.IsEmpty())
	{
		CodeOutput = "Code executed successfully.";	
	}
	
	return CodeOutput;
}


/*no:static*/ void UAIAssistantSubsystem::ShowContextMenuViaJavaScript(const FString& SelectedString, const int32 ClientX, const int32 ClientY) const
{
	GetAIAssistantModule().ShowContextMenu(SelectedString, FVector2f(ClientX, ClientY));
}

