// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once


#include "EditorSubsystem.h"

#include "AIAssistantSubsystem.generated.h"


class FAIAssistantModule;

namespace UE::AIAssistant
{
	class FWebApi;
}

//
// UAIAssistantSubsystem
//


UCLASS(BlueprintType)
class AIASSISTANT_API UAIAssistantSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

	
public:

	
	// UEditorSubsystem interface
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;


	//
	// Chat.
	//


	static void NewChatThread();
	
	static void SendUserPrompt(const FString& VisiblePrompt, const FString& HiddenContext = FString());

	
	//
	// JavaScript exposed functions.
	//


public:


	// See NOTE_JAVASCRIPT_CPP_FUNCTIONS in C++ code for how to call this from JavaScript.
	UFUNCTION(BlueprintCallable, Category="JavaScript")
	FString ExecutePythonScriptViaJavaScript(const FString& Code);
	
	// See NOTE_JAVASCRIPT_CPP_FUNCTIONS in C++ code for how to call this from JavaScript.
	UFUNCTION(BlueprintCallable, Category="JavaScript")
	void ShowContextMenuViaJavaScript(const FString& SelectedString, const int32 ClientX, const int32 ClientY) const;

private:
	// Get the assistant module.
	static FAIAssistantModule& GetAIAssistantModule();

	// Get the API to interact with the application in the browser.
	static UE::AIAssistant::FWebApi& GetWebApi();
};
