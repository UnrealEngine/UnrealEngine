// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "SMassDebuggerViewBase.h"
#include "MassEntityQuery.h"
#include "SMassQueryEditor.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

class FJsonObject;

namespace UE::MassDebugger
{
	struct FFragmentEntry
	{
		TSharedPtr<FJsonObject> SerializeToJson() const;
		bool DeserializeFromJson(const TSharedPtr<FJsonObject>& JsonObject);
		bool DeserializeFromJsonString(const FString& JsonString);
		TWeakObjectPtr<const UScriptStruct> StructType = nullptr;
		EMassFragmentAccess AccessMode = EMassFragmentAccess::ReadOnly;
		EMassFragmentPresence Presence = EMassFragmentPresence::All;
		bool bShowAccessMode = true;
	};

	struct FEditableQuery
	{
		TSharedPtr<FJsonObject> SerializeToJson() const;	
		bool DeserializeFromJson(const TSharedPtr<FJsonObject>& JsonObject);
		bool DeserializeFromJsonString(const FString& JsonString);
		void InitFromEntityQuery(const FMassEntityQuery& InQuery, FMassDebuggerModel& DebuggerModel);
		FString Name;
		TArray<TSharedPtr<FFragmentEntry>> FragmentRequirements;
		TArray<TSharedPtr<FFragmentEntry>> TagRequirements;
		FMassEntityQuery BuildEntityQuery(const TSharedRef<FMassEntityManager> EntityManager);
	};

	class SQueryEditorView : public SMassDebuggerViewBase
	{
	public:
		SLATE_BEGIN_ARGS(SQueryEditorView) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, TSharedRef<FMassDebuggerModel> InDebuggerModel);

		// ~SMassDebuggerViewBase interface
		virtual void OnRefresh() override;
		virtual void OnProcessorsSelected(TConstArrayView<TSharedPtr<FMassDebuggerProcessorData>> SelectedProcessors, ESelectInfo::Type SelectInfo) override
		{}
		virtual void OnArchetypesSelected(TConstArrayView<TSharedPtr<FMassDebuggerArchetypeData>> SelectedArchetypes, ESelectInfo::Type SelectInfo) override
		{}

		void ShowQuery(const FMassEntityQuery& InQuery, const FString& InQueryName);

		FReply OnSaveQuery();
		FReply OnSaveAllQueries();
		FReply OnCopyQuery();
		FReply OnPasteQuery();
		void LoadQueriesFromDisk();

	protected:

		TArray<TSharedPtr<FEditableQuery>> QueryList;
		TSharedPtr<SListView<TSharedPtr<FEditableQuery>>> QueryListView;
		TSharedPtr<SQueryEditor> QueryEditor;
		TSharedPtr<FEditableQuery> SelectedQuery;

		TWeakPtr<FMassDebuggerModel> DebuggerModel;

		TSharedRef<ITableRow> OnGenerateQueryRow(TSharedPtr<FEditableQuery> InItem, const TSharedRef<STableViewBase>& OwnerTable);
		FReply OnAddQuery();
		FReply OnDeleteQuery(TSharedPtr<FEditableQuery> InItem);
		FReply OnEditQuery(TSharedPtr<FEditableQuery> InItem);
		FReply OnViewEntities(TSharedPtr<FEditableQuery> InItem);
		void OnRequirementsChanged(TSharedPtr<FEditableQuery>& Query);
	};

} // namespace UE::MassDebugger
