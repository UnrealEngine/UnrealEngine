// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

namespace TedsContentBrowser::Private
{
	/** The search of SNavigableContentView: the search text, in the syntax of the search of SAssetView */
	class FContentSourceSearch final : public TSharedFromThis<FContentSourceSearch>
	{
	public:
		/** Returns the text of the search box, which filters the rows */
		const FText& GetSearchText() const;

		/** Sets the search text, while the user types it */
		void SetSearchText(const FText& InSearchText);

		/** Sets the search text which the user commits */
		void CommitSearchText(const FText& InSearchText);

		/** Returns the search text which filters the rows, cut to fewer than NAME_SIZE characters */
		FString GetFilteringSearchText() const;

		/** Returns the error of the search text, such as for "Name=", as SContentBrowser::SetSearchBoxText shows it. Empty for a valid search */
		FText GetSearchError() const;

		/** Broadcasts after the search text changes */
		FSimpleMulticastDelegate OnSearchTextChanged;

	private:
		FText SearchText;
	};
}
