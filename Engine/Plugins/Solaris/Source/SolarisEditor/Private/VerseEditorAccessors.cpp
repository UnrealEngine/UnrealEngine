// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseEditorAccessors.h"
#include "SolEditorSettings.h"
#include "HAL/PlatformProcess.h"

#define LOCTEXT_NAMESPACE "VerseEditorAccessors"

const FName FVisualStudioCodeVerseEditorAccessor::Id(TEXT("VisualStudioCode"));
const FName FCustomCommandLineVerseEditorAccessor::Id(TEXT("CustomCommandLine"));

FText FVisualStudioCodeVerseEditorAccessor::GetNameText() const
{
	return LOCTEXT("VSCodeName", "Visual Studio Code");
}

FText FVisualStudioCodeVerseEditorAccessor::GetDescriptionText() const
{
	return LOCTEXT("VSCodeDescription", "Open Verse files in Visual Studio Code, using the project's Verse workspace.");
}

FText FCustomCommandLineVerseEditorAccessor::GetNameText() const
{
	return LOCTEXT("CustomName", "Custom Command Line");
}

FText FCustomCommandLineVerseEditorAccessor::GetDescriptionText() const
{
	return LOCTEXT("CustomDescription", "Run the Custom Script Editor Command Line set in Editor Preferences > Verse Scripting.");
}

bool FCustomCommandLineVerseEditorAccessor::IsAvailable() const
{
	return USolEditorUserSettings::HasCustomScriptEditorCommandLine();
}

bool FCustomCommandLineVerseEditorAccessor::OpenFileAtLine(const FString& FilePath, int32 Line, int32 Column)
{
	bool bIsURL;
	FString Command;
	FString Arguments;
	if (!USolEditorUserSettings::BuildCustomScriptEditorCommandLine(FilePath, Line, Column, bIsURL, Command, Arguments))
	{
		return false;
	}

	// Report launch failures, so EditVerseFile falls back to VS Code and the open result is not a false success.
	if (bIsURL && FPlatformProcess::CanLaunchURL(*Command))
	{
		FString Error;
		FPlatformProcess::LaunchURL(*Command, nullptr, &Error);
		return Error.IsEmpty();
	}

	FProcHandle ProcessHandle = FPlatformProcess::CreateProc(*Command, *Arguments, true, false, false, nullptr, 0, nullptr, nullptr);
	if (!ProcessHandle.IsValid())
	{
		return false;
	}
	FPlatformProcess::CloseProc(ProcessHandle);
	return true;
}

FName GetDefaultVerseEditorId()
{
	return USolEditorUserSettings::HasCustomScriptEditorCommandLine()
		? FCustomCommandLineVerseEditorAccessor::Id
		: FVisualStudioCodeVerseEditorAccessor::Id;
}

#undef LOCTEXT_NAMESPACE
