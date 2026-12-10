// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "ContentSources/IContentSource.h"
#include "DataStorage/Handles.h"
#include "Math/Color.h"
#include "TedsFilter.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace TedsContentBrowser::Private
{
	/**
	 * The TEDS filter of a query of a content source, such as "type:mesh", for a badge of the search box of SNavigableContentView.
	 * Its test, its tooltip and its color come from the FSearchBadge which the content source makes for the query
	 */
	class FContentSourceItemFilter : public UE::Editor::DataStorage::FTedsFilterBase<UE::Editor::DataStorage::RowHandle>
	{
	public:
		/** Make the filter of Query, which Badge describes. Badge must have a PassesFilter test or Conditions, compiled for Storage */
		FContentSourceItemFilter(const FString& Query, UE::Editor::ContentBrowser::FSearchBadge Badge, const UE::Editor::DataStorage::ICoreProvider& Storage);

		virtual FLinearColor GetColor() const override;
		virtual void ActiveStateChanged(bool bActive) override;
		virtual bool PassesFilter(UE::Editor::DataStorage::RowHandle Row) const override;

		/** Returns the conditions of the badge, or null for a badge with a PassesFilter test */
		const UE::Editor::DataStorage::Queries::FConditions* GetConditions() const;

		/** Returns true if PassesFilter can run on worker threads: the conditions only read the columns of the row */
		bool CanTestOnAnyThread() const
		{
			return Badge.Conditions.IsSet() || Badge.bCanTestOnAnyThread;
		}

	private:
		UE::Editor::ContentBrowser::FSearchBadge Badge;

		const UE::Editor::DataStorage::ICoreProvider& Storage;
	};
}
