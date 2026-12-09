// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "UObject/Object.h"

#include "EditorCrashesMenuContext.generated.h"

/**
 * Holds the right-clicked crash for the entries of the crash row context menu
 *
 * SEditorCrashesPanel fills the fields when the menu opens, because a menu entry polls CanExecute every frame
 */
UCLASS()
class UEditorCrashesMenuContext : public UObject
{
	GENERATED_BODY()

public:
	/** The right-clicked row */
	UE::Editor::DataStorage::RowHandle CrashRow = UE::Editor::DataStorage::InvalidRowHandle;

	/** Full path, empty when the row has no file report */
	FString CrashReportFolder;

	/** Whether CrashRow held a crash to analyze when the menu opened */
	bool bCanAnalyzeCrash = false;

	/** Whether CrashReportFolder was on disk when the menu opened */
	bool bCrashReportFolderExists = false;

	/** Whether a known issues query could start for CrashRow when the menu opened */
	bool bCanQueryKnownIssues = false;
};
