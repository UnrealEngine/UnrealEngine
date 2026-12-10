// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"


namespace UE::Subsonic::Editor
{
	/**
	 * The tags of one audio object (see SubsonicDataStoreHandle.h), as the Details panel edits them: a chip per tag in
	 * alphabetical order, each with a remove button, then an Add Tag dropdown. The dropdown offers the tags
	 * OnGetTagsToOffer returns that the object doesn't carry, and adds a typed tag no one uses yet.
	 *
	 * The widget keeps no tags of its own: it shows Tags and reports a new set through OnTagsChanged for the owner to
	 * store, after which the owner builds it again.
	 */
	class SSubsonicAudioObjectTags : public SCompoundWidget
	{
	public:
		DECLARE_DELEGATE_RetVal(TArray<FName>, FOnGetTagsToOffer);
		DECLARE_DELEGATE_OneParam(FOnTagsChanged, TArray<FName> /*Tags*/);

		SLATE_BEGIN_ARGS(SSubsonicAudioObjectTags)
			: _bIsReadOnly(false)
		{ }
			SLATE_ARGUMENT(TArray<FName>, Tags)

			// Shows the tags without remove buttons or the Add Tag dropdown.
			SLATE_ARGUMENT(bool, bIsReadOnly)

			SLATE_EVENT(FOnGetTagsToOffer, OnGetTagsToOffer)

			SLATE_EVENT(FOnTagsChanged, OnTagsChanged)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		TSharedRef<SWidget> BuildAddTagButton();

		TArray<FName> Tags;
		FOnGetTagsToOffer OnGetTagsToOffer;
		FOnTagsChanged OnTagsChanged;
	};
} // namespace UE::Subsonic::Editor
