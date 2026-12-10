// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "ConsoleSettings.generated.h"

#if !UE_BUILD_SHIPPING
class UFunction;
/* Client/server destination classification attached to an autocomplete entry. */
enum class EConsoleCommandExecutionTarget : uint8
{
	Legacy,
	Client,
	Server,
	Both
};
#endif

/**
 * Structure for auto-complete commands and their descriptions.
 */
USTRUCT()
struct FAutoCompleteCommand
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(config, EditAnywhere, Category=Command)
	FString Command;

	UPROPERTY(config, EditAnywhere, Category=Command)
	FString Desc;

	FColor Color = FColor(180, 180, 180);

#if !UE_BUILD_SHIPPING
	/* Command text used for searching and display, without the execution prefix. */
	FString SearchCommand;

	/* True when this entry is run through the Cheat routing prefix. */
	bool bUsesCheatPrefix = false;

	/* True for a registered console variable; enables value validation and current-value display. */
	bool bIsConsoleVariable = false;

	/* True for a recalled history entry, regardless of the text in its description. */
	bool bIsHistoryEntry = false;

	/* Argument placeholders inserted by completion, such as <WeaponName:String> and <Count:Int>. */
	TArray<FString> ParameterHints;

	/* Reflected exec function used to read parameter names and types and validate entered arguments. */
	TWeakObjectPtr<UFunction> ExecFunction;

	/* Allowed destination: Client, Server, or Both; Legacy means no destination restriction was supplied. */
	EConsoleCommandExecutionTarget AllowedExecutionTargets = EConsoleCommandExecutionTarget::Legacy;
#endif

#if !UE_BUILD_SHIPPING
	/* Text prepended when running this entry, such as "Cheat " for a server command. */
	FStringView GetExecutionPrefix() const
	{
		return bUsesCheatPrefix ? FStringView(TEXT("Cheat ")) : FStringView();
	}
#endif

	bool operator<(const FAutoCompleteCommand& rhs) const
	{
		return Command < rhs.Command;
	}

	// for game console 
	const FString& GetLeft() const
	{
#if !UE_BUILD_SHIPPING
		if (bIsHistoryEntry)
		{
			return Command;
		}
#endif
		return IsHistory() ? Desc : Command;
	}

	// for game console 
	const FString& GetRight() const
	{
#if !UE_BUILD_SHIPPING
		if (bIsHistoryEntry)
		{
			return Desc;
		}
#endif
		return IsHistory() ? Command : Desc;
	}

	// @return true:history, false: autocompletion
	bool IsHistory() const
	{
#if !UE_BUILD_SHIPPING
		if (bIsHistoryEntry)
		{
			return true;
		}
#endif
		return Desc == TEXT(">");
	}
	void SetHistory()
	{
		Desc = TEXT(">");
	}
};


/**
 * Implements the settings for the UConsole class.
 */
UCLASS(config=Input, defaultconfig, MinimalAPI)
class UConsoleSettings
	: public UObject
{
	GENERATED_UCLASS_BODY()

	/** The maximum number of lines the console keeps in its output history. */
	UPROPERTY(globalconfig, EditAnywhere, Category=General)
	int32 MaxScrollbackSize;

	/** Manual list of auto-complete commands and info specified in BaseInput.ini */
	UPROPERTY(config, EditAnywhere, Category=AutoComplete)
	TArray<struct FAutoCompleteCommand> ManualAutoCompleteList;

	/** List of relative paths (e.g. Content/Maps) to search for map names for auto-complete usage. Specified in BaseInput.ini. */
	UPROPERTY(config, EditAnywhere, Category=AutoComplete)
	TArray<FString> AutoCompleteMapPaths;

	/** Amount of transparency of the console background. */
	UPROPERTY(config, EditAnywhere, Category=Colors, meta=(UIMin="0", UIMax="100", ClampMin="0", ClampMax="100"))
	float BackgroundOpacityPercentage;

	/** Whether we legacy bottom-to-top ordering or regular top-to-bottom ordering */
	UPROPERTY(config, EditAnywhere, Category = AutoComplete)
	bool bOrderTopToBottom;

	/** Display the first line of any available help text in the auto-complete window, if a description isn't available */
	UPROPERTY(config, EditAnywhere, Category = AutoComplete)
	bool bDisplayHelpInAutoComplete = true;

	/** The color used for text input. */
	UPROPERTY(config, EditAnywhere, Category=Colors)
	FColor InputColor;

	/** The color used for the previously typed commands history. */
	UPROPERTY(config, EditAnywhere, Category=Colors)
	FColor HistoryColor;

	/** The autocomplete color used for executable commands. */
	UPROPERTY(config, EditAnywhere, Category=Colors)
	FColor AutoCompleteCommandColor;

	/** The autocomplete color used for mutable CVars. */
	UPROPERTY(config, EditAnywhere, Category=Colors)
	FColor AutoCompleteCVarColor;

	/** The autocomplete color used for command descriptions and read-only CVars. */
	UPROPERTY(config, EditAnywhere, Category=Colors)
	FColor AutoCompleteFadedColor;

	/** Returns an array with the auto-complete command names that match all the words in the substring. */
	ENGINESETTINGS_API TArray<FString> GetFilteredManualAutoCompleteCommands(FStringView Substring) const;
};
