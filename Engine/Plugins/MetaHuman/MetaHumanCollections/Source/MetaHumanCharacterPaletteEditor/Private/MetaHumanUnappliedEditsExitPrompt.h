// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::MetaHuman
{
	/**
	 * Staged edits live in transient objects, so quitting the editor loses them. Lists every editing session that still
	 * holds unapplied edits and lets the user apply, review or discard them.
	 *
	 * Returns false to cancel the editor exit.
	 */
	bool PromptForUnappliedEditsBeforeEditorExit();
}
