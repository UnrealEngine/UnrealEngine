// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMassQueryEditorView.h"
#include "MassDebuggerModel.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMassQueryEditor"

namespace UE::MassDebugger
{
	void SQueryEditorView::Construct(const FArguments& InArgs, TSharedRef<FMassDebuggerModel> InDebuggerModel)
	{
		DebuggerModel = InDebuggerModel;
		InDebuggerModel->OnRefreshDelegate.AddSP(this, &SQueryEditorView::OnRefresh);

		ChildSlot
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(2)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(2)
					[
						SNew(SButton)
						.OnClicked(this, &SQueryEditorView::OnSaveQuery)
						.ToolTipText(LOCTEXT("SaveQuery_Tooltip", "Save selected query to disk"))
						.Content()
						[
							SNew(SImage)
							.Image(FAppStyle::Get().GetBrush("Icons.Save"))
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2)
					[
						SNew(SButton)
						.OnClicked(this, &SQueryEditorView::OnSaveAllQueries)
						.ToolTipText(LOCTEXT("SaveAllQueries_Tooltip", "Save all queries to disk"))
						.Content()
						[
							SNew(SImage)
							.Image(FAppStyle::GetBrush("Icons.SaveModified"))
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2)
					[
						SNew(SButton)
						.OnClicked(this, &SQueryEditorView::OnCopyQuery)
						.ToolTipText(LOCTEXT("CopyQuery_Tooltip", "Copy selected query as JSON"))
						.Content()
						[
							SNew(SImage)
							.Image(FAppStyle::Get().GetBrush("Icons.Clipboard"))
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2)
					[
						SNew(SButton)
						.OnClicked(this, &SQueryEditorView::OnPasteQuery)
						.ToolTipText(LOCTEXT("PasteQuery_Tooltip", "Paste JSON from clipboard as new query"))
						.Content()
						[
							SNew(SImage)
							.Image(FAppStyle::GetBrush("GenericCommands.Paste"))
						]
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(2)
				[
					SNew(SButton)
					.Text(LOCTEXT("AddQuery", "Add Query"))
					.OnClicked(this, &SQueryEditorView::OnAddQuery)
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(2)
				[
					SNew(SSeparator)
				]
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				.Padding(2)
				[
					SAssignNew(QueryListView, SListView<TSharedPtr<FEditableQuery>>)
					.ListItemsSource(&QueryList)
					.SelectionMode(ESelectionMode::Single)
					.OnGenerateRow(this, &SQueryEditorView::OnGenerateQueryRow)
					.OnSelectionChanged_Lambda([this](TSharedPtr<FEditableQuery> InQuery, ESelectInfo::Type InSelectType)
					{
						if (!InQuery.IsValid())
						{
							if (SelectedQuery.IsValid() && QueryList.Contains(SelectedQuery))
							{
								QueryListView->SetSelection(SelectedQuery);
							}
							else
							{
								SelectedQuery = QueryList.Num() > 0 ? QueryList[0] : InQuery;
								QueryEditor->SetQuery(SelectedQuery);
							}
						}
						else
						{
							SelectedQuery = InQuery;
							QueryEditor->SetQuery(SelectedQuery);
						}
					})
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.Padding(4)
			[
				SAssignNew(QueryEditor, SQueryEditor)
				.DebuggerModel(InDebuggerModel)
				.InitialRequirements(FMassFragmentRequirements())
				.OnRequirementsChanged(this, &SQueryEditorView::OnRequirementsChanged)
			]
		];

		LoadQueriesFromDisk();
		InDebuggerModel->RegisterQueryEditor(SharedThis(this));
	}

	void SQueryEditorView::OnRefresh()
	{
		if (QueryListView.IsValid())
		{
			QueryListView->RequestListRefresh();
		}
	}

	TSharedRef<ITableRow> SQueryEditorView::OnGenerateQueryRow(TSharedPtr<FEditableQuery> InItem, const TSharedRef<STableViewBase>& OwnerTable)
	{
		return SNew(STableRow<TSharedPtr<FEditableQuery>>, OwnerTable)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(0.3f)
			.VAlign(VAlign_Center)
			.Padding(2)
			[
				SNew(STextBlock)
				.Text_Lambda([InItem]()
				{
					return InItem.IsValid()
						? FText::FromString(InItem->Name)
						: FText::GetEmpty();
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2)
			[
				SNew(SButton)
				.Text(LOCTEXT("ViewEntities", "View Entities"))
				.OnClicked(this, &SQueryEditorView::OnViewEntities, InItem)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2)
			[
				SNew(SButton)
				.OnClicked(this, &SQueryEditorView::OnDeleteQuery, InItem)
				[
					SNew(SImage)
					.Image(FCoreStyle::Get().GetBrush("Icons.Delete"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		];
	}

	FReply SQueryEditorView::OnAddQuery()
	{
		TSharedPtr<FEditableQuery> NewQuery = MakeShared<FEditableQuery>();
		NewQuery->Name = TEXT("NewQuery");

		QueryList.Add(NewQuery);
		if (QueryListView.IsValid())
		{
			QueryListView->RequestListRefresh();
			QueryListView->SetSelection(NewQuery);
			QueryListView->RequestScrollIntoView(NewQuery);
		}
		return FReply::Handled();
	}

	FReply SQueryEditorView::OnDeleteQuery(TSharedPtr<FEditableQuery> InItem)
	{
		QueryList.Remove(InItem);
		if (QueryListView.IsValid())
		{
			QueryListView->RequestListRefresh();
		}

		if (SelectedQuery == InItem && QueryEditor.IsValid())
		{
			SelectedQuery.Reset();
			QueryEditor->SetQuery(SelectedQuery);
		}
		return FReply::Handled();
	}

	FReply SQueryEditorView::OnEditQuery(TSharedPtr<FEditableQuery> InItem)
	{
		if (!InItem.IsValid() || !QueryEditor.IsValid())
		{
			return FReply::Unhandled();
		}

		SelectedQuery = InItem;

		QueryEditor->SetQuery(SelectedQuery);
		return FReply::Handled();
	}

	FReply SQueryEditorView::OnViewEntities(TSharedPtr<FEditableQuery> InItem)
	{
		TSharedPtr<FMassDebuggerModel> Model = DebuggerModel.Pin();
		if (InItem.IsValid() && Model.IsValid() && !Model->IsStale())
		{
			FMassEntityQuery Query = InItem->BuildEntityQuery(Model->Environment->GetMutableEntityManager().ToSharedRef());
			Model->ShowEntitiesView(0, Query);
		}
		return FReply::Handled();
	}

	void SQueryEditorView::OnRequirementsChanged(TSharedPtr<FEditableQuery>& Query)
	{
	}

	void FEditableQuery::InitFromEntityQuery(const FMassEntityQuery& InQuery, FMassDebuggerModel& DebuggerModel)
	{
		FragmentRequirements.Reset();

		for (const FMassFragmentRequirementDescription& Desc : InQuery.GetFragmentRequirements())
		{
			TSharedPtr<FFragmentEntry> Entry = MakeShared<FFragmentEntry>();
			Entry->StructType = Desc.StructType;
			Entry->AccessMode = Desc.AccessMode;
			Entry->Presence = Desc.Presence;
			FragmentRequirements.Add(Entry);
		}

		const FMassTagBitSet& AllTags = InQuery.GetRequiredAllTags();
		const FMassTagBitSet& AnyTags = InQuery.GetRequiredAnyTags();
		const FMassTagBitSet& OptionalTags = InQuery.GetRequiredOptionalTags();
		const FMassTagBitSet& NoneTags = InQuery.GetRequiredNoneTags();

		for (const TSharedPtr<FMassDebuggerFragmentData>& TagData : DebuggerModel.CachedTagData)
		{
			const UScriptStruct& StructType = *TagData->Fragment.Get();
			EMassFragmentPresence Presence = EMassFragmentPresence::All;

			if (AllTags.Contains(StructType))
			{
				Presence = EMassFragmentPresence::All;
			}
			else if (AnyTags.Contains(StructType))
			{
				Presence = EMassFragmentPresence::Any;
			}
			else if (OptionalTags.Contains(StructType))
			{
				Presence = EMassFragmentPresence::Optional;
			}
			else if (NoneTags.Contains(StructType))
			{
				Presence = EMassFragmentPresence::None;
			}
			else
			{
				continue;
			}

			TSharedPtr<FFragmentEntry> Entry = MakeShared<FFragmentEntry>();
			Entry->StructType = &StructType;
			Entry->Presence = Presence;
			TagRequirements.Add(Entry);
		}
	}

	FMassEntityQuery FEditableQuery::BuildEntityQuery(const TSharedRef<FMassEntityManager> EntityManager)
	{
		FMassEntityQuery Query;

		Query.Initialize(EntityManager);

		for (TSharedPtr<FFragmentEntry>& Fragment : FragmentRequirements)
		{
			if (ensure(Fragment->StructType.IsValid()))
			{
				Query.AddRequirement(Fragment->StructType.Get(), Fragment->AccessMode, Fragment->Presence);
			}
		}

		for (TSharedPtr<FFragmentEntry>& TagEntry : TagRequirements)
		{
			if (ensure(TagEntry->StructType.IsValid()))
			{
				Query.AddTagRequirement(*TagEntry->StructType, TagEntry->Presence);
			}
		}
		return Query;
	}

	TSharedPtr<FJsonObject> FFragmentEntry::SerializeToJson() const
	{
		if (!StructType.IsValid())
		{
			return nullptr;
		}
		TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();

		JsonObject->SetStringField(TEXT("StructType"), StructType->GetPathName());
		JsonObject->SetStringField(TEXT("AccessMode"), StaticEnum<EMassFragmentAccess>()->GetNameStringByValue((int64)AccessMode));
		JsonObject->SetStringField(TEXT("Presence"), StaticEnum<EMassFragmentPresence>()->GetNameStringByValue((int64)Presence));

		return JsonObject;
	}

	bool FFragmentEntry::DeserializeFromJson(const TSharedPtr<FJsonObject>& JsonObject)
	{
		if (!JsonObject.IsValid())
		{
			return false;
		}
		const FString StructPath = JsonObject->GetStringField(TEXT("StructType"));
		if (!StructPath.IsEmpty())
		{
			UScriptStruct* Found = FindObject<UScriptStruct>(nullptr, *StructPath);
			StructType = Found;
		}
		else
		{
			StructType = nullptr;
		}

		const FString AccessStr = JsonObject->GetStringField(TEXT("AccessMode"));
		UEnum* AccessEnum = StaticEnum<EMassFragmentAccess>();
		int64 AccessVal = AccessEnum->GetValueByNameString(AccessStr);
		AccessMode = (EMassFragmentAccess)AccessVal;

		const FString PresenceStr = JsonObject->GetStringField(TEXT("Presence"));
		UEnum* PresenceEnum = StaticEnum<EMassFragmentPresence>();
		int64 PresenceVal = PresenceEnum->GetValueByNameString(PresenceStr);
		Presence = (EMassFragmentPresence)PresenceVal;

		return true;
	}

	bool FFragmentEntry::DeserializeFromJsonString(const FString& JsonString)
	{
		TSharedPtr<FJsonObject> JsonObject;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);

		if (!FJsonSerializer::Deserialize(Reader, JsonObject) || !JsonObject.IsValid())
		{
			return false;
		}

		return DeserializeFromJson(JsonObject);
	}

	TSharedPtr<FJsonObject> FEditableQuery::SerializeToJson() const
	{
		TSharedPtr<FJsonObject> JsonObject = MakeShared<FJsonObject>();
		JsonObject->SetStringField(TEXT("Name"), Name);

		TArray<TSharedPtr<FJsonValue>> JsonFragments;
		JsonFragments.Reserve(FragmentRequirements.Num());
		for (auto& Entry : FragmentRequirements)
		{
			JsonFragments.Add(MakeShared<FJsonValueObject>(Entry->SerializeToJson()));
		}
		JsonObject->SetArrayField(TEXT("FragmentRequirements"), MoveTemp(JsonFragments));

		TArray<TSharedPtr<FJsonValue>> JsonTags;
		JsonTags.Reserve(TagRequirements.Num());
		for (auto& Entry : TagRequirements)
		{
			JsonTags.Add(MakeShared<FJsonValueObject>(Entry->SerializeToJson()));
		}
		JsonObject->SetArrayField(TEXT("TagRequirements"), MoveTemp(JsonTags));

		return JsonObject;
	}

	bool FEditableQuery::DeserializeFromJson(const TSharedPtr<FJsonObject>& JsonObject)
	{
		if (!JsonObject.IsValid())
		{
			return false;
		}

		if (JsonObject->HasField(TEXT("Name")))
		{
			Name = JsonObject->GetStringField(TEXT("Name"));
		}

		FragmentRequirements.Reset();
		const TArray<TSharedPtr<FJsonValue>>* JsonFragments = nullptr;
		if (JsonObject->TryGetArrayField(TEXT("FragmentRequirements"), JsonFragments))
		{
			for (const TSharedPtr<FJsonValue>& Val : *JsonFragments)
			{
				if (TSharedPtr<FJsonObject> Obj = Val->AsObject())
				{
					TSharedPtr<FFragmentEntry> Entry = MakeShared<FFragmentEntry>();
					if (!Entry->DeserializeFromJson(Obj))
					{
						return false;
					}
					Entry->bShowAccessMode = true;
					FragmentRequirements.Add(MoveTemp(Entry));
				}
			}
		}

		TagRequirements.Reset();
		const TArray<TSharedPtr<FJsonValue>>* JsonTags = nullptr;
		if (JsonObject->TryGetArrayField(TEXT("TagRequirements"), JsonTags))
		{
			for (const TSharedPtr<FJsonValue>& Val : *JsonTags)
			{
				if (TSharedPtr<FJsonObject> Obj = Val->AsObject())
				{
					TSharedPtr<FFragmentEntry> Entry = MakeShared<FFragmentEntry>();
					if (!Entry->DeserializeFromJson(Obj))
					{
						return false;
					}
					Entry->bShowAccessMode = false;
					TagRequirements.Add(MoveTemp(Entry));
				}
			}
		}

		return true;
	}

	bool FEditableQuery::DeserializeFromJsonString(const FString& JsonString)
	{
		TSharedPtr<FJsonObject> JsonObject;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);

		if (FJsonSerializer::Deserialize(Reader, JsonObject) && JsonObject.IsValid())
		{
			return DeserializeFromJson(JsonObject);
		}

		return false;
	}

	void SQueryEditorView::ShowQuery(const FMassEntityQuery& InQuery, const FString& InQueryName)
	{
		if (TSharedPtr<FMassDebuggerModel> SharedModel = DebuggerModel.Pin())
		{
			TSharedPtr<FEditableQuery> NewQuery = MakeShared<FEditableQuery>();
			NewQuery->Name = InQueryName;
			NewQuery->InitFromEntityQuery(InQuery, *SharedModel);
			QueryList.Add(NewQuery);
			if (QueryListView.IsValid())
			{
				QueryListView->RequestListRefresh();
				QueryListView->SetSelection(NewQuery);
				QueryListView->RequestScrollIntoView(NewQuery);
			}
		}
	}

	FReply SQueryEditorView::OnSaveQuery()
	{
		if (!SelectedQuery.IsValid())
		{
			return FReply::Handled();
		}

		const FString FileName = TEXT("Queries.json");
		const FString SavedDir = FPaths::ProjectSavedDir() / TEXT("MassDebugger");
		IFileManager::Get().MakeDirectory(*SavedDir, true);
		const FString FullPath = SavedDir / FileName;

		TSharedPtr<FJsonObject> RootObject = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> QueriesArray;
		if (FPaths::FileExists(FullPath))
		{
			FString Existing;
			FFileHelper::LoadFileToString(Existing, *FullPath);
			TSharedPtr<FJsonObject> Loaded;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Existing);
			if (FJsonSerializer::Deserialize(Reader, Loaded) && Loaded.IsValid())
			{
				const TArray<TSharedPtr<FJsonValue>>* QueriesArrayJson;;
				Loaded->TryGetArrayField(TEXT("Queries"), QueriesArrayJson);
			}
		}

		const TSharedPtr<FJsonObject> SelJson = SelectedQuery->SerializeToJson();
		bool bReplaced = false;
		for (int32 i = 0; i < QueriesArray.Num(); ++i)
		{
			if (QueriesArray[i]->AsObject()->GetStringField(TEXT("Name")) == SelectedQuery->Name)
			{
				QueriesArray[i] = MakeShared<FJsonValueObject>(SelJson);
				bReplaced = true;
				break;
			}
		}
		if (!bReplaced)
		{
			QueriesArray.Add(MakeShared<FJsonValueObject>(SelJson));
		}

		RootObject->SetArrayField(TEXT("Queries"), QueriesArray);

		FString OutString;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutString);
		FJsonSerializer::Serialize(RootObject.ToSharedRef(), Writer);
		FFileHelper::SaveStringToFile(OutString, *FullPath);

		return FReply::Handled();
	}

	FReply SQueryEditorView::OnSaveAllQueries()
	{
		const FString FileName = TEXT("Queries.json");
		const FString SavedDir = FPaths::ProjectSavedDir() / TEXT("MassDebugger");
		IFileManager::Get().MakeDirectory(*SavedDir, /*Tree=*/true);
		const FString FullPath = SavedDir / FileName;

		TSharedPtr<FJsonObject> RootObject = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> QueriesArray;
		for (auto& Q : QueryList)
		{
			QueriesArray.Add(MakeShared<FJsonValueObject>(Q->SerializeToJson()));
		}
		RootObject->SetArrayField(TEXT("Queries"), MoveTemp(QueriesArray));

		FString OutString;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutString);
		FJsonSerializer::Serialize(RootObject.ToSharedRef(), Writer);
		FFileHelper::SaveStringToFile(OutString, *FullPath);

		return FReply::Handled();
	}

	FReply SQueryEditorView::OnCopyQuery()
	{
		if (!SelectedQuery.IsValid())
		{
			return FReply::Handled();
		}

		FString JsonString;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonString);
		FJsonSerializer::Serialize(SelectedQuery->SerializeToJson().ToSharedRef(), Writer);

		FPlatformApplicationMisc::ClipboardCopy(*JsonString);
		return FReply::Handled();
	}

	FReply SQueryEditorView::OnPasteQuery()
	{
		FString ClipboardText;
		FPlatformApplicationMisc::ClipboardPaste(ClipboardText);

		TSharedPtr<FEditableQuery> NewQuery = MakeShared<FEditableQuery>();
		if (NewQuery->DeserializeFromJsonString(ClipboardText))
		{
			QueryList.Add(NewQuery);
			if (QueryListView.IsValid())
			{
				QueryListView->RequestListRefresh();
				QueryListView->SetSelection(NewQuery);
				QueryListView->RequestScrollIntoView(NewQuery);
			}
		}
		return FReply::Handled();
	}

	void SQueryEditorView::LoadQueriesFromDisk()
	{
		const FString SavedDir = FPaths::ProjectSavedDir() / TEXT("MassDebugger");
		const FString FullPath = SavedDir / TEXT("Queries.json");

		QueryList.Empty();

		if (FPaths::FileExists(FullPath))
		{
			FString FileContent;
			if (FFileHelper::LoadFileToString(FileContent, *FullPath))
			{
				TSharedPtr<FJsonObject> RootObj;
				TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(FileContent);
				if (FJsonSerializer::Deserialize(Reader, RootObj) && RootObj.IsValid())
				{
					const TArray<TSharedPtr<FJsonValue>>* JsonQueries = nullptr;
					if (RootObj->TryGetArrayField(TEXT("Queries"), JsonQueries))
					{
						for (const auto& Val : *JsonQueries)
						{
							if (TSharedPtr<FJsonObject> Obj = Val->AsObject())
							{
								TSharedPtr<FEditableQuery> NewQ = MakeShared<FEditableQuery>();
								if (NewQ->DeserializeFromJson(Obj))
								{
									QueryList.Add(MoveTemp(NewQ));
								}
							}
						}
					}
				}
			}
		}

		if (QueryListView.IsValid())
		{
			QueryListView->RequestListRefresh();
		}

		if (QueryList.Num() > 0)
		{
			SelectedQuery = QueryList[0];
			QueryListView->SetSelection(SelectedQuery);
		}
		else
		{
			SelectedQuery.Reset();
		}
		if (QueryEditor.IsValid())
		{
			QueryEditor->SetQuery(SelectedQuery);
		}
	}
} // namespace UE::MassDebugger

#undef LOCTEXT_NAMESPACE
