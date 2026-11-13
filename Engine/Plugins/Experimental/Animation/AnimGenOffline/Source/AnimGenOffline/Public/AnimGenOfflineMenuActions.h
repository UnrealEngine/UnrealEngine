// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimGenOfflineEditorHelpers.h"
#include "Containers/Array.h"
#include "Math/Color.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

#define UE_API ANIMGENOFFLINE_API

class ISequencer;
class SNotificationItem;

namespace UE::AnimGenOffline
{
	struct FAnimGenOfflineAddCharacterOptions;

	// The action handlers behind the Sequencer toolbar's AnimGenOffline dropdown. Each validates its
	// own preconditions, so any caller may invoke them.
	class FAnimGenOfflineMenuActions
	{
	public:
		static void OnAddCharacter();
		// Resolve the character selected through rig controls, Sequencer, or editor objects. Only an empty selection uses the sequence fallback.
		UE_API static FName FindSelectedCharacterFavoriteId();

		// Capture the active level viewport without editor overlays and restore its display settings afterward.
		static bool CaptureCharacterThumbnail(TArray<FColor>& OutBitmap, FText& OutError);

		// Creates the character in one transaction, or accepts a deferred request with an empty OutCreation.
		// An unset PoseGeneratorClass leaves the generated animation section without a pose generator.
		UE_API static bool AddCharacter(const FAnimGenOfflineAddCharacterOptions& Options,
		                                FAnimGenOfflineEditorHelpers::FAnimGenOfflineCreateCharacterOutput& OutCreation);

		// Cancels pending character creation and rig setup before editor object teardown or module shutdown.
		static void CancelPendingCharacterRigSetups();
#if WITH_DEV_AUTOMATION_TESTS
		UE_API static int32 GetNumPendingCharacterTasks();
		UE_API static void GetPendingCharacterNotifications(TArray<TSharedPtr<SNotificationItem>>& OutNotifications);
#endif

		static void OnGenerateAllAnimations();
		static void OnExportAllAnimations();
		static void OnDeleteSelected();
		static void OnCreateLevelSequence();

		// Whether Delete Selected has anything to act on: a selected actor bound in the open sequence
		// (the level viewport and the World Outliner share that selection), or a selected sequencer folder.
		static bool CanDeleteSelected();
		static void OnOpenAnimGenOfflineSettings();
		// Cancels deferred settings selection before module shutdown or editor teardown.
		static void CancelPendingSettingsSelection();

		// The level editor sequencer, or null after logging and showing a dialog when there is none.
		static TSharedPtr<ISequencer> GetLevelEditorSequencerChecked();

		// The combined VRAM figure shown in the toolbar dropdown's Statistics entry, e.g. "12.3 GB":
		// this process's RHI usage plus the inference workers, or the workers alone without RHI stats.
		static FText GetVramUsedValueText();
	};
} // namespace UE::AnimGenOffline

#undef UE_API
