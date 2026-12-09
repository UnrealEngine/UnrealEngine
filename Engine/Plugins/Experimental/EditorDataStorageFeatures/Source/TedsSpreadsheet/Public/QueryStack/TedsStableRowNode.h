// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "DataStorage/Handles.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Misc/Timespan.h"
#include "TedsQueryStackInterfaces.h"

#define UE_API TEDSSPREADSHEET_API

namespace UE::Editor::DataStorage
{
	class ICompatibilityProvider;
	class ICoreProvider;

	/**
	 * Stores a row handle array and a persistant identifier for each row that 
	 * allows it to be mapped to a new row if a row ever become invalid.
	 */
	template<typename IdentityType>
	class TTedsStableRowNode : public QueryStack::IRowNode
	{
	public:
		static constexpr int32 CompletedIndex = -1;
		
		explicit TTedsStableRowNode(FRowHandleArrayView InRows);

		virtual ~TTedsStableRowNode() override = default;
		
		void RefreshRowIdentities();

		virtual RevisionId GetRevision() const override final;
		virtual void VisitParents(ParentListCallback Callback) override final;
		virtual FRowHandleArrayView GetRows() const override final;
		virtual FRowHandleArray& GetMutableRows() override final;

	protected:
		virtual void Update(FTimespan AllottedTime) override final;

		virtual IdentityType GetStableRowIdentity(const ICoreProvider& Storage, RowHandle Row) const = 0;
		virtual RowHandle ResolveStableRowIdentity(const ICoreProvider& Storage, const ICompatibilityProvider& Compatibility, 
			const IdentityType& Identity) const = 0;
		virtual bool IsIdentityValid(const IdentityType& Identity) const = 0;

	private:
		struct FEntry
		{
			IdentityType Identity;
			RowHandle Row = InvalidRowHandle;
		};

		void RebuildRows(FTimespan AllottedTime = UnlimitedTime);

		TArray<FEntry> Entries;
		FRowHandleArray Rows;
		RevisionId Revision = UninitializedRevisionId;
		
		/** Index of the next FEntry that needs its stable identity set */
		int32 NextEntryIndexToInitialize = 0;
		/** Index of the next FEntry to update */
		int32 NextEntryIndexToUpdate = 0;
		/** Index of the next FEntry to copy into Rows */
		int32 NextEntryIndexToRebuild = 0;
		/** Rows already copied into Rows by the rebuild in progress */
		TSet<RowHandle> RebuildUniqueRows;
	};
} // namespace UE::Editor::DataStorage

#include "QueryStack/TedsStableRowNode.inl"

#undef UE_API
