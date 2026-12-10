// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IVerseEditorAccessor.h"
#include "Templates/Function.h"

/**
 * Opens .verse files in Visual Studio Code. The launch itself stays in FSolarisEditorModule, which owns the
 * workspace file and the VS Code install checks; this accessor is handed that function.
 */
class FVisualStudioCodeVerseEditorAccessor final : public IVerseEditorAccessor
{
public:
	static const FName Id;

	using FOpenFunction = TFunction<bool(const FString& /*FilePath*/, int32 /*Line*/, int32 /*Column*/)>;

	explicit FVisualStudioCodeVerseEditorAccessor(FOpenFunction InOpen)
		: Open(MoveTemp(InOpen))
	{
	}

	virtual FName GetFName() const override { return Id; }
	virtual FText GetNameText() const override;
	virtual FText GetDescriptionText() const override;
	virtual bool OpenFileAtLine(const FString& FilePath, int32 Line, int32 Column) override { return Open(FilePath, Line, Column); }

private:
	FOpenFunction Open;
};

/** Runs the Custom Script Editor Command Line from the Verse Scripting settings. */
class FCustomCommandLineVerseEditorAccessor final : public IVerseEditorAccessor
{
public:
	static const FName Id;

	virtual FName GetFName() const override { return Id; }
	virtual FText GetNameText() const override;
	virtual FText GetDescriptionText() const override;
	virtual bool IsAvailable() const override;
	virtual bool OpenFileAtLine(const FString& FilePath, int32 Line, int32 Column) override;
};

/**
 * The editor used while the Verse Editor setting is Default: the Custom Command Line when the user has set one
 * (it took precedence before editors were selectable), otherwise Visual Studio Code.
 */
FName GetDefaultVerseEditorId();
