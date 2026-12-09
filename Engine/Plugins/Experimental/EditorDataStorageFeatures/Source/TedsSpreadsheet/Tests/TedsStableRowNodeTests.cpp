// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Containers/UnrealString.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "QueryStack/TedsStableRowNode.h"
#include "TedsQueryStackExecutor.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/NameTypes.h"

namespace UE::Editor::DataStorage::Testing
{
	/**
	 * Test TTedsStableRowNode subclass using FName as a stable mapping
	 */
	class FTestStableRowNode : public TTedsStableRowNode<FName>
	{
	public:
		using TTedsStableRowNode::TTedsStableRowNode;
		
		void Bind(RowHandle Row, FName Identity)
		{
			IdentityForRow.Add(Row, Identity);
			RowForIdentity.Add(Identity, Row);
		}

		void ClearRowForIdentity(FName Identity)
		{
			RowForIdentity.Remove(Identity);
		}

	protected:
		virtual FName GetStableRowIdentity(const ICoreProvider& Storage, RowHandle Row) const override
		{
			const FName* Identity = IdentityForRow.Find(Row);
			return Identity ? *Identity : NAME_None;
		}

		virtual RowHandle ResolveStableRowIdentity(const ICoreProvider& Storage, const ICompatibilityProvider& Compatibility,
			const FName& Identity) const override
		{
			return RowForIdentity.FindRef(Identity);
		}

		virtual bool IsIdentityValid(const FName& Identity) const override
		{
			return Identity != NAME_None;
		}

	private:
		TMap<RowHandle, FName> IdentityForRow;
		TMap<FName, RowHandle> RowForIdentity;
	};
} // namespace UE::Editor::DataStorage::Testing

TEST_CASE_NAMED(TEDS_Spreadsheet_StableRowNode_Tests, "Editor::DataStorage::TTedsStableRowNode", "[ApplicationContextMask][EngineFilter]")
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Testing;

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		static const FName TableName = "StableRowNodeTest";
		TableHandle Table = Storage->FindTable(TableName);
		if (Table == InvalidTableHandle)
		{
			Table = Storage->RegisterTable({ FTypedElementLabelColumn::StaticStruct() }, TableName);
		}

		auto Update = [](const TSharedPtr<QueryStack::INode>& Node)
		{
			QueryStack::FExplicitUpdateExecutor("StableRowNodeTestExecutor", Node).Update();
		};

		SECTION("A destroyed row is replaced by its recreation under the same identity")
		{
			const RowHandle First = Storage->AddRow(Table);
			const RowHandle Original = Storage->AddRow(Table);
			const RowHandle Last = Storage->AddRow(Table);

			FRowHandleArray InitialRows;
			InitialRows.Add(First);
			InitialRows.Add(Original);
			InitialRows.Add(Last);

			TSharedRef<FTestStableRowNode> Node = MakeShared<FTestStableRowNode>(InitialRows.GetRows());
			Node->Bind(First, TEXT("First"));
			Node->Bind(Original, TEXT("Middle"));
			Node->Bind(Last, TEXT("Last"));

			Update(Node);
			CHECK_EQUALS(TEXT("Rows before recreation"), Node->GetRows().Num(), 3);
			CHECK_EQUALS(TEXT("Middle row's position before recreation"), Node->GetRows()[1], Original);

			Storage->RemoveRow(Original);
			Node->ClearRowForIdentity(TEXT("Middle"));
			Update(Node);
			CHECK_EQUALS(TEXT("Rows while the middle row is gone"), Node->GetRows().Num(), 2);

			const RowHandle Recreated = Storage->AddRow(Table);
			Node->Bind(Recreated, TEXT("Middle"));
			Update(Node);

			CHECK_EQUALS(TEXT("Rows after recreation"), Node->GetRows().Num(), 3);
			CHECK_EQUALS(TEXT("The recreated row keeps the middle position"), Node->GetRows()[1], Recreated);

			Storage->RemoveRow(First);
			Storage->RemoveRow(Recreated);
			Storage->RemoveRow(Last);
		}

		SECTION("The revision only increases when the rows actually change")
		{
			const RowHandle Row = Storage->AddRow(Table);

			FRowHandleArray InitialRows;
			InitialRows.Add(Row);

			TSharedRef<FTestStableRowNode> Node = MakeShared<FTestStableRowNode>(InitialRows.GetRows());
			Node->Bind(Row, TEXT("Only"));

			Update(Node);
			const QueryStack::INode::RevisionId AfterFirstUpdate = Node->GetRevision();

			Update(Node);
			Update(Node);
			CHECK_EQUALS(TEXT("Revision after repeated no-op updates"), Node->GetRevision(), AfterFirstUpdate);

			Storage->RemoveRow(Row);
			Node->ClearRowForIdentity(TEXT("Only"));
			Update(Node);
			CHECK_EQUALS(TEXT("Revision increases exactly once when the row drops out"), Node->GetRevision(), AfterFirstUpdate + 1);

			Update(Node);
			Update(Node);
			CHECK_EQUALS(TEXT("Revision stays put once the drop has been published"), Node->GetRevision(), AfterFirstUpdate + 1);
		}

		SECTION("An entry that never resolves again is excluded permanently")
		{
			const RowHandle Kept = Storage->AddRow(Table);
			const RowHandle Lost = Storage->AddRow(Table);

			FRowHandleArray InitialRows;
			InitialRows.Add(Kept);
			InitialRows.Add(Lost);

			TSharedRef<FTestStableRowNode> Node = MakeShared<FTestStableRowNode>(InitialRows.GetRows());
			Node->Bind(Kept, TEXT("Kept"));
			Node->Bind(Lost, TEXT("Lost"));

			Update(Node);
			CHECK_EQUALS(TEXT("Rows before the loss"), Node->GetRows().Num(), 2);

			Storage->RemoveRow(Lost);
			Node->ClearRowForIdentity(TEXT("Lost"));

			Update(Node);
			CHECK_EQUALS(TEXT("Rows once the entry can't resolve"), Node->GetRows().Num(), 1);
			CHECK_MESSAGE(TEXT("The remaining row is kept."), Node->GetRows().Contains(Kept));

			const QueryStack::INode::RevisionId AfterLoss = Node->GetRevision();
			Update(Node);
			Update(Node);
			CHECK_EQUALS(TEXT("Rows stay put across repeated retries"), Node->GetRows().Num(), 1);
			CHECK_EQUALS(TEXT("Revision stays put across repeated retries"), Node->GetRevision(), AfterLoss);

			Storage->RemoveRow(Kept);
		}

		SECTION("A zero time budget makes no progress")
		{
			const RowHandle First = Storage->AddRow(Table);
			const RowHandle Second = Storage->AddRow(Table);

			FRowHandleArray InitialRows;
			InitialRows.Add(First);
			InitialRows.Add(Second);

			TSharedRef<FTestStableRowNode> Node = MakeShared<FTestStableRowNode>(InitialRows.GetRows());
			Node->Bind(First, TEXT("First"));
			Node->Bind(Second, TEXT("Second"));
			
			QueryStack::FExplicitCooperativeExecutor Executor("StableRowNodeZeroBudgetExecutor", Node);
			Executor.Update(QueryStack::INode::UnlimitedTime);
			const QueryStack::INode::RevisionId AfterFirstUpdate = Node->GetRevision();

			Storage->RemoveRow(Second);
			Node->ClearRowForIdentity(TEXT("Second"));
			
			Executor.Update(FTimespan::Zero());
			CHECK_EQUALS(TEXT("Revision after a zero-budget update"), Node->GetRevision(), AfterFirstUpdate);
			CHECK_EQUALS(TEXT("Rows are untouched by a zero-budget update"), Node->GetRows().Num(), 2);

			Executor.Update(QueryStack::INode::UnlimitedTime);
			CHECK_EQUALS(TEXT("Rows after a real update"), Node->GetRows().Num(), 1);
			CHECK_MESSAGE(TEXT("The remaining row is kept."), Node->GetRows().Contains(First));

			Storage->RemoveRow(First);
		}

		SECTION("A tiny time budget still makes forward progress across repeated updates")
		{
			constexpr int32 EntryCount = 3;
			TArray<RowHandle> RowHandles;
			FRowHandleArray InitialRows;
			for (int32 Index = 0; Index < EntryCount; ++Index)
			{
				const RowHandle Row = Storage->AddRow(Table);
				RowHandles.Add(Row);
				InitialRows.Add(Row);
			}

			TSharedRef<FTestStableRowNode> Node = MakeShared<FTestStableRowNode>(InitialRows.GetRows());
			for (int32 Index = 0; Index < EntryCount; ++Index)
			{
				const FName Identity = *FString::Printf(TEXT("Row%d"), Index);
				Node->Bind(RowHandles[Index], Identity);
			}

			QueryStack::FExplicitCooperativeExecutor Executor("StableRowNodeTinyBudgetExecutor", Node);
			
			constexpr int32 MaxUpdates = 128;
			for (int32 Index = 0; Index < MaxUpdates; ++Index)
			{
				Executor.Update(FTimespan::FromMicroseconds(1.0));
			}

			CHECK_EQUALS(TEXT("All rows eventually resolve even with a tiny budget per call"), Node->GetRows().Num(), EntryCount);
			for (RowHandle Row : RowHandles)
			{
				CHECK_MESSAGE(TEXT("Row present after enough small updates."), Node->GetRows().Contains(Row));
			}

			for (RowHandle Row : RowHandles)
			{
				Storage->RemoveRow(Row);
			}
		}
	}
}

#endif // #if WITH_TESTS
