// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeature.h"

/**
 * A way of editing .verse source files: an external IDE, an in-editor editor, a user command line...
 * Implementations register with IModularFeatures under GetModularFeatureName(). The user picks one in
 * Editor Preferences > Content Editors > Verse > Verse Editor, and ISolarisEditorModule::EditVerseFile
 * routes every open through the chosen implementation.
 *
 * Implementations must unregister before they are destroyed (normally in ShutdownModule).
 */
class IVerseEditorAccessor : public IModularFeature
{
public:
	static FName GetModularFeatureName()
	{
		static const FName FeatureName(TEXT("VerseEditorAccessor"));
		return FeatureName;
	}

	virtual ~IVerseEditorAccessor() = default;

	/** Stable identifier, persisted in UVerseEditorSettings::PreferredVerseEditor. */
	virtual FName GetFName() const = 0;

	/** Name shown in the Verse Editor setting. */
	virtual FText GetNameText() const = 0;

	/** Tooltip shown in the Verse Editor setting. */
	virtual FText GetDescriptionText() const = 0;

	/** False when this editor cannot open files right now (not installed, not configured...). */
	virtual bool IsAvailable() const { return true; }

	/**
	 * Open a .verse file. The path has already passed sanitization and exists on disk.
	 * @param Line    1-based line to navigate to; 0 = no specific line
	 * @param Column  1-based column to navigate to; 0 = no specific column
	 * @return true if the file was opened
	 */
	virtual bool OpenFileAtLine(const FString& FilePath, int32 Line, int32 Column) = 0;
};
