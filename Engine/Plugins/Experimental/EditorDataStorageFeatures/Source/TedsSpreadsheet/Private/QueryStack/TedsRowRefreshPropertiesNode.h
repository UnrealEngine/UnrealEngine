// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/NumericLimits.h"
#include "TedsQueryStackInterfaces.h"

namespace UE::Editor::DataStorage
{
	/**
	 * Passes its parent's rows through unchanged, but reports a new revision on MarkDirty so the nodes stacked
	 * on top of it (sorting) re-run after a row's property values were edited.
	 */
	class FTedsRowRefreshPropertiesNode final : public QueryStack::IRowNode
	{
	public:
		explicit FTedsRowRefreshPropertiesNode(TSharedPtr<QueryStack::IRowNode> InParent);

		void MarkDirty();

		virtual RevisionId GetRevision() const override;
		virtual void VisitParents(ParentListCallback Callback) override;
		virtual FRowHandleArrayView GetRows() const override;
		virtual FRowHandleArray& GetMutableRows() override;

	protected:
		virtual void Update(FTimespan AllottedTime) override;

	private:
		TSharedPtr<QueryStack::IRowNode> Parent;
		RevisionId CachedParentRevision = TNumericLimits<RevisionId>::Max();
		RevisionId Revision = UninitializedRevisionId;
		bool bDirty = false;
	};
} // namespace UE::Editor::DataStorage
