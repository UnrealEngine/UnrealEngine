// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ImportUtils/PlayInEditorImportPrompt.h"

#include "CoreGlobals.h"
#include "Dialog/SCustomDialog.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "InterchangeProjectSettings.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Logging/LogMacros.h"
#include "Math/NumericLimits.h"
#include "Misc/App.h"
#include "Styling/AppStyle.h"
#include "Widgets/Text/STextBlock.h"

DEFINE_LOG_CATEGORY_STATIC(LogImportPlayInEditor, Log, All);

namespace UE::Editor
{
	namespace Private
	{
		//One import runs in a single frame, so a drop of several files, or a re-import that goes through
		//ValidateAllSourceFileAndReimport then ReimportMultiple then ReimportAsync then the importer, asks once.
		//The next import asks again.
		static uint64 PlayInEditorPromptFrame = TNumericLimits<uint64>::Max();
		static bool bPlayInEditorImportAllowed = false;

		//The button index is the value returned by SCustomDialog::ShowModal.
		enum class EPlayInEditorImportChoice : int32
		{
			ProceedAnyway,
			StopPlayInEditorAndProceed,
			CancelImport,
		};
	}

	bool PromptForImportDuringPlayInEditor(bool bIsAutomated)
	{
		using namespace Private;

		//An import started from inside the play world is a runtime import meant to run in PIE.
		if (!GEditor || !GEditor->PlayWorld || GIsPlayInEditorWorld)
		{
			return true;
		}

		if (!GetDefault<UInterchangeEditorSettings>()->bPromptForImportDuringPlayInEditor)
		{
			return true;
		}

		if (PlayInEditorPromptFrame == GFrameCounter)
		{
			if (!bPlayInEditorImportAllowed)
			{
				UE_LOGF(LogImportPlayInEditor, Error, "Cannot start an import while PIE is running.");
			}
			return bPlayInEditorImportAllowed;
		}

		if (bIsAutomated || FApp::IsUnattended() || GIsAutomationTesting || UE::IsRunningUnattendedScript() || IsRunningCommandlet())
		{
			UE_LOGF(LogImportPlayInEditor, Warning, "Starting an import while PIE is running.");
			return true;
		}

		const FText WarnMsg = NSLOCTEXT("PlayInEditorImportPrompt", "ImportWhilePlayInEditor", "Importing while PIE is running can have unexpected effects.\n\nStopping PIE before the import is recommended.");
		const FText WarnTitle = NSLOCTEXT("PlayInEditorImportPrompt", "ImportWhilePlayInEditorTitle", "Import while PIE is running");

		const TSharedRef<SCustomDialog> WarnDialog = SNew(SCustomDialog)
			.Title(WarnTitle)
			.Icon(FAppStyle::Get().GetBrush("NotificationList.DefaultMessage"))
			.Content()
			[
				SNew(STextBlock)
				.Text(WarnMsg)
			]
			.Buttons({
				SCustomDialog::FButton(NSLOCTEXT("PlayInEditorImportPrompt", "ProceedAnyway", "Proceed Anyway")),
				SCustomDialog::FButton(NSLOCTEXT("PlayInEditorImportPrompt", "StopPlayInEditorAndProceed", "Stop PIE and Proceed")).SetPrimary(true),
				SCustomDialog::FButton(NSLOCTEXT("PlayInEditorImportPrompt", "CancelImport", "Cancel Import"), FSimpleDelegate(), SCustomDialog::EButtonRole::Cancel)
			});

		//Closing the window without pressing a button gives INDEX_NONE, which is a cancel.
		const int32 ChoiceIndex = WarnDialog->ShowModal(static_cast<int32>(EPlayInEditorImportChoice::CancelImport));
		const bool bProceedAnyway = ChoiceIndex == static_cast<int32>(EPlayInEditorImportChoice::ProceedAnyway);
		const bool bStopPlayInEditor = ChoiceIndex == static_cast<int32>(EPlayInEditorImportChoice::StopPlayInEditorAndProceed);

		bPlayInEditorImportAllowed = bProceedAnyway || bStopPlayInEditor;
		PlayInEditorPromptFrame = GFrameCounter;

		if (bStopPlayInEditor)
		{
			//The import reads the editor world right away, so PIE must be gone before returning.
			GEditor->EndPlayMap();
			return true;
		}

		if (bProceedAnyway)
		{
			UE_LOGF(LogImportPlayInEditor, Warning, "Performing import while PIE is running may silently fail.");
			return true;
		}

		UE_LOGF(LogImportPlayInEditor, Error, "Cannot start an import while PIE is running.");
		return false;
	}
}
