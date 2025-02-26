// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Common/TypedElementQueryDescription.h"
#include "TedsQueryStackInterfaces.h"

class IEditorDataStorageProvider;

namespace UE::Editor::DataStorage::QueryStack
{
	/**
	 * Stores a query and manages its registration.
	 */
	class FQueryNode : public IQueryNode
	{
	public:
		TEDSQUERYSTACK_API explicit FQueryNode(IEditorDataStorageProvider& Storage);
		TEDSQUERYSTACK_API FQueryNode(IEditorDataStorageProvider& Storage, UE::Editor::DataStorage::FQueryDescription Query);
		TEDSQUERYSTACK_API virtual ~FQueryNode() override;

		TEDSQUERYSTACK_API void SetQuery(UE::Editor::DataStorage::FQueryDescription Query);
		TEDSQUERYSTACK_API void ClearQuery();

		TEDSQUERYSTACK_API virtual RevisionId GetRevision() const override;
		TEDSQUERYSTACK_API virtual void Update() override;
		TEDSQUERYSTACK_API virtual QueryHandle GetQuery() const override;

	private:
		QueryHandle QueryHandle = InvalidQueryHandle;
		IEditorDataStorageProvider& Storage;
		RevisionId Revision = 0;
	};
} // namespace UE::Editor::DataStorage::QueryStack
