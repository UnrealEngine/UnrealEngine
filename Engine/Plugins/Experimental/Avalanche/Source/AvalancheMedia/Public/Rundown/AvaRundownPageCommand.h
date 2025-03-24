// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

#include "AvaRundownPageCommand.generated.h"

class FAvaRundownPageTransitionBuilder;
class UAvaRundown;
struct FAvaRundownPage;

/** Base class for page commands */
USTRUCT(BlueprintType)
struct FAvaRundownPageCommand
{
	GENERATED_BODY()

	virtual ~FAvaRundownPageCommand() = default;

	/** Returns this command's description. Used for page summary. */
	virtual FString GetDescription() const { return FString();}
	
	/** Returns true if the command will act as transition logic. */
	virtual bool HasTransitionLogic() const { return false; }

	/** Returns a string representing the transition layers. This is used for the page list "layer" column. */
	virtual FString GetTransitionLayerString(const FString& InSeparator) const { return FString(); }
	
	/** Returns true if the command can be executed. Used by UI for button status. */
	virtual bool CanExecute(const UAvaRundown& InRundown, const FAvaRundownPage& InPage, FName InChannelName, FString* OutFailureReason) const { return false; }

	/** Execute the command. */
	virtual bool Execute(FAvaRundownPageTransitionBuilder& InTransitionBuilder, const UAvaRundown& InRundown, const FAvaRundownPage& InPage, FName InChannelName) const { return false; }
};
