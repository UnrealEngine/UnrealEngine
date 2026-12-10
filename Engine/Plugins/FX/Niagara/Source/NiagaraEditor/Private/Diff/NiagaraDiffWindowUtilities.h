// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetDefinition.h"
#include "Internationalization/Text.h"
#include "Templates/Casts.h"

class SWindow;
class UObject;

namespace UE::Niagara::Diff
{
	FText GetRevisionText(const FRevisionInfo& Revision);

	/** Revisions and external files load into temp packages whose paths mean nothing to the user, so those show only the asset name. */
	FText GetAssetDisplayText(const UObject& Asset);

	/** Assets the user can open elsewhere are duplicated into a temp package so nothing done in a diff window reaches them; revisions and files already live in one. */
	UObject* MakeIsolatedObjectCopy(UObject& Asset);

	template<typename TAsset>
	TAsset* MakeIsolatedCopy(TAsset& Asset)
	{
		return CastChecked<TAsset>(MakeIsolatedObjectCopy(Asset));
	}

	/** True when the asset's package has been saved to disk, so its unsaved changes can be diffed. */
	bool CanDiffAgainstSaved(const UObject& Asset);

	/** Names the asset's file on disk as the old revision of a diff against saved. */
	FRevisionInfo MakeSavedRevision(const UObject& Asset);

	/** Parents the window to an active modal, such as the source control history, so it isn't hidden behind it. */
	void ShowDiffWindow(const TSharedRef<SWindow>& Window);
}
