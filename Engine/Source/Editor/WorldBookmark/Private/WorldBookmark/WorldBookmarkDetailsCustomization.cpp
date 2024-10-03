// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorldBookmark/WorldBookmarkDetailsCustomization.h"
#include "WorldBookmark/WorldBookmark.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "Editor.h"
#include "EditorState/WorldEditorState.h"

FWorldBookmarkDetailsCustomization::FWorldBookmarkDetailsCustomization()
	: CachedDetailBuilder()
{
	GEditor->RegisterForUndo(this);
}

FWorldBookmarkDetailsCustomization::~FWorldBookmarkDetailsCustomization()
{
	GEditor->UnregisterForUndo(this);
}

TSharedRef<IDetailCustomization> FWorldBookmarkDetailsCustomization::MakeInstance()
{
	return MakeShareable(new FWorldBookmarkDetailsCustomization);
}

void FWorldBookmarkDetailsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	CachedDetailBuilder = &DetailBuilder;

	TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
	DetailBuilder.GetObjectsBeingCustomized(ObjectsBeingCustomized);
	if (ObjectsBeingCustomized.Num() > 1)
	{
		return;
	}

	UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(ObjectsBeingCustomized[0].Get());
	if (WorldBookmark == nullptr)
	{
		return;
	}

	// Sort categories alphabetically
	TArray<UEditorState*> SortedEditorStateObjects = WorldBookmark->EditorState.GetStates();
	SortedEditorStateObjects.Sort([](UEditorState& A, UEditorState& B)
	{
		return A.GetCategoryText().CompareTo(B.GetCategoryText()) < 0;
	});

	for (UEditorState* EditorStateObject : SortedEditorStateObjects)
	{
		IDetailCategoryBuilder& EditorStateObjectCategory = DetailBuilder.EditCategory(EditorStateObject->GetFName(), EditorStateObject->GetCategoryText());
		EditorStateObjectCategory.AddExternalObjects({ EditorStateObject }, EPropertyLocation::Default, FAddPropertyParams().HideRootObjectNode(true).CreateCategoryNodes(false));
	}
}

void FWorldBookmarkDetailsCustomization::RefreshCustomDetail()
{
	if (CachedDetailBuilder)
	{
		CachedDetailBuilder->ForceRefreshDetails();
	}
}

void FWorldBookmarkDetailsCustomization::PostUndo(bool bSuccess)
{
	// Refresh the UI
	RefreshCustomDetail();
}

void FWorldBookmarkDetailsCustomization::PostRedo(bool bSuccess)
{
	// Refresh the UI
	RefreshCustomDetail();
}
