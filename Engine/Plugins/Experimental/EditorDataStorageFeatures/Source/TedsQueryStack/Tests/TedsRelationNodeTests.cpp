// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include <initializer_list>

#include "Containers/Array.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TedsQueryStackExecutor.h"
#include "TedsQueryStackInterfaces.h"
#include "TedsRelationNode.h"
#include "TedsRowArrayNode.h"
#include "Templates/SharedPointer.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/NameTypes.h"

namespace UE::Editor::DataStorage::Testing
{
	/** Owns one scenario's rows and removes them on exit; the relation's CleanUp policy takes their edges along. */
	class FRelationRowNodeFixture
	{
	public:
		explicit FRelationRowNodeFixture(ICoreProvider& InStorage)
			: Storage(InStorage)
		{
			// Tables and relation types cannot be unregistered, so repeated runs reuse the ones from the first run.
			Table = Storage.FindTable(TableName);
			if (Table == InvalidTableHandle)
			{
				Table = Storage.RegisterTable({ FTypedElementLabelColumn::StaticStruct() }, TableName);
			}
			Relation = Storage.FindRelationType(RelationName);
			if (Relation == InvalidRelationTypeHandle)
			{
				// Both roles stay non-exclusive so fan-out can be exercised in either direction.
				Relation = Storage.RegisterRelationType(FRelationRegistrationParams{ .Name = RelationName });
			}
		}

		~FRelationRowNodeFixture()
		{
			for (RowHandle Row : Rows)
			{
				if (Storage.IsRowAvailable(Row))
				{
					Storage.RemoveRow(Row);
				}
			}
		}

		RowHandle AddRow()
		{
			const RowHandle Row = Storage.AddRow(Table);
			Rows.Add(Row);
			return Row;
		}

		void Link(RowHandle Subject, RowHandle Object)
		{
			Storage.CreateRelation(Relation, Subject, Object);
		}

		void Unlink(RowHandle Subject, RowHandle Object)
		{
			Storage.DestroyRelation(Relation, Subject, Object);
		}

		TSharedRef<QueryStack::FRowArrayNode> MakeSource(std::initializer_list<RowHandle> SourceRows) const
		{
			FRowHandleArray Array;
			for (RowHandle Row : SourceRows)
			{
				Array.Add(Row);
			}
			return MakeShared<QueryStack::FRowArrayNode>(MoveTemp(Array));
		}

		TSharedRef<QueryStack::FRelationRowNode> MakeNode(const TSharedPtr<QueryStack::IRowNode>& Source, QueryStack::FRelationRowNode::FOptions Options) const
		{
			return MakeShared<QueryStack::FRelationRowNode>(Storage, Source, Relation, MoveTemp(Options));
		}

		static void Update(const TSharedPtr<QueryStack::INode>& Node)
		{
			QueryStack::FExplicitUpdateExecutor("RelationRowNodeTestExecutor", Node).Update();
		}

	private:
		static inline const FName TableName = "RelationRowNodeTest";
		static inline const FName RelationName = "RelationRowNodeTest";

		ICoreProvider& Storage;
		TableHandle Table = InvalidTableHandle;
		RelationTypeHandle Relation = InvalidRelationTypeHandle;
		TArray<RowHandle> Rows;
	};
}

TEST_CASE_NAMED(TEDS_QueryStack_RelationRowNode_Tests, "Editor::DataStorage::QueryStack::FRelationRowNode", "[ApplicationContextMask][EngineFilter]")
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::QueryStack;
	using namespace UE::Editor::DataStorage::Testing;
	using FOptions = FRelationRowNode::FOptions;
	using ERelationDirection = FRelationRowNode::ERelationDirection;

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		SECTION("First evaluation publishes")
		{
			FRelationRowNodeFixture Fixture(*Storage);
			TSharedRef<FRelationRowNode> Node = Fixture.MakeNode(Fixture.MakeSource({}), FOptions{});
			CHECK_EQUALS(TEXT("Revision before the first update"), Node->GetRevision(), 0);
			FRelationRowNodeFixture::Update(Node);
			CHECK_EQUALS(TEXT("Revision after the first update"), Node->GetRevision(), 1);
			CHECK_MESSAGE(TEXT("An empty source yields no rows."), Node->GetRows().IsEmpty());
		}

		SECTION("Direction selects the role of the source rows")
		{
			FRelationRowNodeFixture Fixture(*Storage);
			const RowHandle Subject = Fixture.AddRow();
			const RowHandle FirstObject = Fixture.AddRow();
			const RowHandle SecondObject = Fixture.AddRow();
			Fixture.Link(Subject, FirstObject);
			Fixture.Link(Subject, SecondObject);

			TSharedRef<FRelationRowNode> Objects = Fixture.MakeNode(Fixture.MakeSource({ Subject }), FOptions{ .Direction = ERelationDirection::SubjectToObject });
			FRelationRowNodeFixture::Update(Objects);
			CHECK_EQUALS(TEXT("Object count"), Objects->GetRows().Num(), 2);
			CHECK_MESSAGE(TEXT("The first object is reached."), Objects->GetRows().Contains(FirstObject));
			CHECK_MESSAGE(TEXT("The second object is reached."), Objects->GetRows().Contains(SecondObject));

			TSharedRef<FRelationRowNode> Subjects = Fixture.MakeNode(Fixture.MakeSource({ FirstObject }), FOptions{ .Direction = ERelationDirection::ObjectToSubject });
			FRelationRowNodeFixture::Update(Subjects);
			CHECK_EQUALS(TEXT("Subject count"), Subjects->GetRows().Num(), 1);
			CHECK_MESSAGE(TEXT("The subject is reached from its object."), Subjects->GetRows().Contains(Subject));
		}

		SECTION("Source rows are excluded unless requested")
		{
			FRelationRowNodeFixture Fixture(*Storage);
			const RowHandle Subject = Fixture.AddRow();
			const RowHandle Object = Fixture.AddRow();
			Fixture.Link(Subject, Object);

			TSharedRef<FRelationRowNode> Exclusive = Fixture.MakeNode(Fixture.MakeSource({ Subject, Object }), FOptions{});
			FRelationRowNodeFixture::Update(Exclusive);
			CHECK_MESSAGE(TEXT("A related row that is also a source row is excluded."), Exclusive->GetRows().IsEmpty());

			TSharedRef<FRelationRowNode> Inclusive = Fixture.MakeNode(Fixture.MakeSource({ Subject, Object }), FOptions{ .bIncludeSourceRows = true });
			FRelationRowNodeFixture::Update(Inclusive);
			CHECK_EQUALS(TEXT("Inclusive count"), Inclusive->GetRows().Num(), 2);
			CHECK_MESSAGE(TEXT("The source subject is included."), Inclusive->GetRows().Contains(Subject));
			CHECK_MESSAGE(TEXT("The source object is included."), Inclusive->GetRows().Contains(Object));
		}

		SECTION("Recursion follows chains")
		{
			FRelationRowNodeFixture Fixture(*Storage);
			const RowHandle Root = Fixture.AddRow();
			const RowHandle Middle = Fixture.AddRow();
			const RowHandle Leaf = Fixture.AddRow();
			Fixture.Link(Root, Middle);
			Fixture.Link(Middle, Leaf);

			TSharedRef<FRelationRowNode> Direct = Fixture.MakeNode(Fixture.MakeSource({ Root }), FOptions{});
			FRelationRowNodeFixture::Update(Direct);
			CHECK_EQUALS(TEXT("Direct count"), Direct->GetRows().Num(), 1);
			CHECK_MESSAGE(TEXT("Only the direct object is reached."), Direct->GetRows().Contains(Middle));

			TSharedRef<FRelationRowNode> Recursive = Fixture.MakeNode(Fixture.MakeSource({ Root }), FOptions{ .bRecursive = true });
			FRelationRowNodeFixture::Update(Recursive);
			CHECK_EQUALS(TEXT("Recursive count"), Recursive->GetRows().Num(), 2);
			CHECK_MESSAGE(TEXT("The transitive object is reached."), Recursive->GetRows().Contains(Leaf));
		}

		SECTION("Diamonds are deduplicated")
		{
			FRelationRowNodeFixture Fixture(*Storage);
			const RowHandle Top = Fixture.AddRow();
			const RowHandle Left = Fixture.AddRow();
			const RowHandle Right = Fixture.AddRow();
			const RowHandle Bottom = Fixture.AddRow();
			Fixture.Link(Top, Left);
			Fixture.Link(Top, Right);
			Fixture.Link(Left, Bottom);
			Fixture.Link(Right, Bottom);

			TSharedRef<FRelationRowNode> Node = Fixture.MakeNode(Fixture.MakeSource({ Top }), FOptions{ .bRecursive = true });
			FRelationRowNodeFixture::Update(Node);
			CHECK_EQUALS(TEXT("Diamond count"), Node->GetRows().Num(), 3);
			CHECK_MESSAGE(TEXT("The shared row is reached."), Node->GetRows().Contains(Bottom));
		}

		SECTION("Cycles terminate")
		{
			FRelationRowNodeFixture Fixture(*Storage);
			const RowHandle First = Fixture.AddRow();
			const RowHandle Second = Fixture.AddRow();
			Fixture.Link(First, Second);
			Fixture.Link(Second, First);

			TSharedRef<FRelationRowNode> Node = Fixture.MakeNode(Fixture.MakeSource({ First }), FOptions{ .bRecursive = true });
			FRelationRowNodeFixture::Update(Node);
			CHECK_EQUALS(TEXT("Cycle count"), Node->GetRows().Num(), 1);
			CHECK_MESSAGE(TEXT("The source row is not re-added through the cycle."), !Node->GetRows().Contains(First));
		}

		SECTION("Revision tracks relation changes when refreshing on update")
		{
			FRelationRowNodeFixture Fixture(*Storage);
			const RowHandle Subject = Fixture.AddRow();
			const RowHandle FirstObject = Fixture.AddRow();
			const RowHandle SecondObject = Fixture.AddRow();
			Fixture.Link(Subject, FirstObject);

			TSharedRef<FRelationRowNode> Node = Fixture.MakeNode(Fixture.MakeSource({ Subject }), FOptions{ .bRefreshOnUpdate = true });
			FRelationRowNodeFixture::Update(Node);
			const INode::RevisionId Initial = Node->GetRevision();
			FRelationRowNodeFixture::Update(Node);
			CHECK_EQUALS(TEXT("Unchanged relations keep the revision"), Node->GetRevision(), Initial);

			Fixture.Link(Subject, SecondObject);
			FRelationRowNodeFixture::Update(Node);
			CHECK_EQUALS(TEXT("Count after linking"), Node->GetRows().Num(), 2);
			CHECK_EQUALS(TEXT("Revision after linking"), Node->GetRevision(), Initial + 1);

			Fixture.Unlink(Subject, SecondObject);
			FRelationRowNodeFixture::Update(Node);
			CHECK_EQUALS(TEXT("Count after unlinking"), Node->GetRows().Num(), 1);
			CHECK_EQUALS(TEXT("Revision after unlinking"), Node->GetRevision(), Initial + 2);
		}

		SECTION("Relation changes wait for a refresh or a source change otherwise")
		{
			FRelationRowNodeFixture Fixture(*Storage);
			const RowHandle Subject = Fixture.AddRow();
			const RowHandle FirstObject = Fixture.AddRow();
			const RowHandle SecondObject = Fixture.AddRow();
			const RowHandle ThirdObject = Fixture.AddRow();
			Fixture.Link(Subject, FirstObject);

			TSharedRef<FRowArrayNode> Source = Fixture.MakeSource({ Subject });
			TSharedRef<FRelationRowNode> Node = Fixture.MakeNode(Source, FOptions{});
			FRelationRowNodeFixture::Update(Node);
			const INode::RevisionId Initial = Node->GetRevision();

			Fixture.Link(Subject, SecondObject);
			FRelationRowNodeFixture::Update(Node);
			CHECK_EQUALS(TEXT("Count before a refresh"), Node->GetRows().Num(), 1);
			CHECK_EQUALS(TEXT("Revision before a refresh"), Node->GetRevision(), Initial);

			Node->ForceRefresh();
			FRelationRowNodeFixture::Update(Node);
			CHECK_EQUALS(TEXT("Count after ForceRefresh"), Node->GetRows().Num(), 2);
			CHECK_EQUALS(TEXT("Revision after ForceRefresh"), Node->GetRevision(), Initial + 1);

			Fixture.Link(Subject, ThirdObject);
			Source->MarkDirty();
			FRelationRowNodeFixture::Update(Node);
			CHECK_EQUALS(TEXT("Count after a source change"), Node->GetRows().Num(), 3);
			CHECK_EQUALS(TEXT("Revision after a source change"), Node->GetRevision(), Initial + 2);
		}

		SECTION("Downstream reordering survives an unchanged refresh")
		{
			FRelationRowNodeFixture Fixture(*Storage);
			const RowHandle Subject = Fixture.AddRow();
			Fixture.Link(Subject, Fixture.AddRow());
			Fixture.Link(Subject, Fixture.AddRow());
			Fixture.Link(Subject, Fixture.AddRow());

			TSharedRef<FRelationRowNode> Node = Fixture.MakeNode(Fixture.MakeSource({ Subject }), FOptions{ .bRefreshOnUpdate = true });
			FRelationRowNodeFixture::Update(Node);
			const INode::RevisionId Published = Node->GetRevision();
			// Sort and inversion nodes permute the parent's array in place and only redo it when the revision changes.
			Node->GetMutableRows().InvertOrder();
			const RowHandle FirstAfterInversion = Node->GetRows()[0];

			FRelationRowNodeFixture::Update(Node);
			CHECK_EQUALS(TEXT("Revision after an unchanged refresh"), Node->GetRevision(), Published);
			CHECK_EQUALS(TEXT("First row after an unchanged refresh"), Node->GetRows()[0], FirstAfterInversion);
			CHECK_MESSAGE(TEXT("The inverted order is preserved."), !Node->GetRows().IsSorted());
		}

		SECTION("Removed rows drop out")
		{
			FRelationRowNodeFixture Fixture(*Storage);
			const RowHandle Subject = Fixture.AddRow();
			const RowHandle Kept = Fixture.AddRow();
			const RowHandle Removed = Fixture.AddRow();
			const RowHandle RemovedSource = Fixture.AddRow();
			Fixture.Link(Subject, Kept);
			Fixture.Link(Subject, Removed);
			Storage->RemoveRow(RemovedSource);

			TSharedRef<FRelationRowNode> Node = Fixture.MakeNode(Fixture.MakeSource({ Subject, RemovedSource }), FOptions{ .bRefreshOnUpdate = true });
			FRelationRowNodeFixture::Update(Node);
			CHECK_EQUALS(TEXT("Count with a removed source row"), Node->GetRows().Num(), 2);
			const INode::RevisionId Published = Node->GetRevision();

			Storage->RemoveRow(Removed);
			FRelationRowNodeFixture::Update(Node);
			CHECK_EQUALS(TEXT("Count after removing a related row"), Node->GetRows().Num(), 1);
			CHECK_MESSAGE(TEXT("The remaining related row is kept."), Node->GetRows().Contains(Kept));
			CHECK_EQUALS(TEXT("Revision after removing a related row"), Node->GetRevision(), Published + 1);
		}
	}
}

#endif // #if WITH_TESTS
