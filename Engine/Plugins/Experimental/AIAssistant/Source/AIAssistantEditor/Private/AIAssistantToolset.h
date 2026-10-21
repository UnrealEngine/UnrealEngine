// Copyright Epic Games, Inc. All Rights Reserved. 

#pragma once

#include "Containers/Array.h"
#include "Engine/DeveloperSettings.h"
#include "UObject/ObjectPtr.h"

#include "ToolsetRegistry/ToolsetDefinition.h"

#include "AIAssistantToolAccessPreference.h"

#include "AIAssistantToolset.generated.h"

class SWindow;

UCLASS(config=EditorPerProjectUserSettings, meta=(DisplayName="Epic Developer Assistant"))
class UAIAssistantContextUser : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	/// This field is used to help the Epic Developer Assistant understand important info about you,
	/// and can include things like your role, preferences, current goals, etc. The EDA
	/// will automatically consider this information whenever you ask it to do anything.
	UPROPERTY(Config, EditAnywhere, Category="Epic Developer Assistant", Meta=(Multiline=true))
	FString Prompt;

	/// The tool-call permission the assistant starts at. Sent to the assistant every time its
	/// environment is configured; the assistant asks before running anything above it. The
	/// editor only advertises the value; enforcement lives with the assistant service.
	UPROPERTY(Config, EditAnywhere, Category="Epic Developer Assistant")
	EAIAssistantToolAccessPreference DefaultToolAccessPreference =
		EAIAssistantToolAccessPreference::Write;

	virtual void OverrideConfigSection(FString& InOutSectionName) override { InOutSectionName = TEXT("/Script/AIAssistant.AIAssistantContextUser"); }
};

UCLASS(config=Editor, defaultconfig, meta=(DisplayName="Epic Developer Assistant"))
class UAIAssistantContextProject : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	/// This field is used to help the Epic Developer Assistant understand important info about your
	/// project, and can include things like game genre, naming conventions, art style, etc. The EDA
	/// will automatically consider this information whenever you ask it to do anything.
	UPROPERTY(Config, EditAnywhere, Category = "Epic Developer Assistant", Meta=(Multiline=true))
	FString Prompt;

	virtual void OverrideConfigSection(FString& InOutSectionName) override { InOutSectionName = TEXT("/Script/AIAssistant.AIAssistantContextProject"); }
};

/// Contains information about the current Unreal project and user.
USTRUCT(BlueprintType)
struct FAIAssistantContext
{
	GENERATED_USTRUCT_BODY()
public:
	/// Describes important context about how to work with the Unreal engine.
	UPROPERTY(BlueprintReadOnly, Category = "AIAssistant")
	FString UnrealContext;

	/// Describes important context about the currently active Unreal project.
	UPROPERTY(BlueprintReadOnly, Category = "AIAssistant")
	FString ProjectContext;

	/// Describes important context about the currently active UnrealEd user.
	UPROPERTY(BlueprintReadOnly, Category = "AIAssistant")
	FString UserContext;
};

/// Describes the UE tabs and editor in the window hosting the assistant.
USTRUCT(BlueprintType)
struct FAIAssistantDockContext
{
	GENERATED_USTRUCT_BODY()
public:
	/// The asset being edited in the docked asset editor, if any.
	UPROPERTY(BlueprintReadOnly, Category = "AIAssistant")
	TObjectPtr<UObject> Asset;

	/// Human-readable name of the docked asset editor's toolkit, if any.
	UPROPERTY(BlueprintReadOnly, Category = "AIAssistant")
	FString ToolkitName;

	/// Label of the owning major or nomad tab, if any.
	UPROPERTY(BlueprintReadOnly, Category = "AIAssistant")
	FString HostTabName;

	/// Labels of the foreground tabs in this window; background tabs in each tab well are excluded.
	UPROPERTY(BlueprintReadOnly, Category = "AIAssistant")
	TArray<FString> ForegroundTabNames;
};

/// These functions help the AI assistant inspect its state as it relates to the larger Unreal Editor.
UCLASS(BlueprintType, Hidden)
class UAIAssistantToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/// Returns important information about the current project and/or current user.
	UFUNCTION(meta = (AICallable, AIAccessMode="Read"), Category = "AI Assistant")
	static FAIAssistantContext GetProjectContext();

	/// Returns the UE tab layout and editor context in the window hosting the assistant.
	/// Tab information is available for tool windows with no asset editor.
	/// The result is empty when the assistant is closed or detached from a window.
	UFUNCTION(meta = (AICallable, AIAccessMode="Read"), Category = "AI Assistant")
	static FAIAssistantDockContext GetDockedContext();

	/// Resolves the UE tabs and asset editor (or level editor) for a given host window.
	/// GetDockedContext() forwards the window the assistant browser is shown in.
	/// Exposed (not AICallable) so tests can drive it with a constructed window instead of the live
	/// browser singleton.
	static FAIAssistantDockContext GetDockedContextForWindow(const TSharedRef<SWindow>& HostWindow);
};
