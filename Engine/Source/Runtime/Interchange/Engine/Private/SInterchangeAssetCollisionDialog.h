// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InterchangeAssetCollisionHandling.h"
#include "Input/Reply.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SWindow;

/** Asks the user what to do with an asset that already exists at the location where an import must make a new asset. */
class SInterchangeAssetCollisionDialog : public SCompoundWidget
{
public:
	/** The two assets that the dialog shows. */
	struct FAssetCollision
	{
		/** The asset that already exists. */
		const UObject* ExistingAsset = nullptr;

		/** The package name of the new asset. */
		FString NewAssetPackageName;

		/** The class of the new asset. */
		const UClass* NewAssetClass = nullptr;

		/** The file that the import reads. */
		FString NewAssetSourceFilename;

		/** The name that the new asset gets if the user selects Append. */
		FString AppendedAssetName;
	};

	SLATE_BEGIN_ARGS(SInterchangeAssetCollisionDialog)
		: _Collision(nullptr)
	{}
		SLATE_ARGUMENT(const FAssetCollision*, Collision)
		SLATE_ARGUMENT(TWeakPtr<SWindow>, ParentWindow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/**
	 * Shows the dialog in a modal window, and returns the choice of the user. This is never Ask.
	 * If the user closes the window and does not click a button, this returns Skip.
	 * @param bOutApplyToAll Set to true if the user selects "Apply to all".
	 */
	static EInterchangeAssetCollisionHandling ShowModal(const FAssetCollision& Collision, bool& bOutApplyToAll);

private:
	FReply OnChoiceClicked(EInterchangeAssetCollisionHandling InCollisionHandling);

	TWeakPtr<SWindow> ParentWindow;
	EInterchangeAssetCollisionHandling CollisionHandling = EInterchangeAssetCollisionHandling::Skip;
	bool bApplyToAll = false;
	bool bChoiceClicked = false;
};
