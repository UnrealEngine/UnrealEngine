// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorldBookmark/WorldBookmark.h"
#include "EditorState/EditorStateSubsystem.h"
#include "EditorState/WorldEditorState.h"

#include "AssetRegistry/AssetRegistryHelpers.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "FileHelpers.h"
#include "Misc/MessageDialog.h"
#include "EngineUtils.h"
#include "ScopedTransaction.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WorldBookmark)

#define LOCTEXT_NAMESPACE "WorldBookmark"

UWorldBookmark::UWorldBookmark(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UWorldBookmark::PostInitProperties()
{
	Super::PostInitProperties();

	if (!HasAnyFlags(RF_ClassDefaultObject | RF_NeedLoad))
	{
		BookmarkGuid = FGuid::NewGuid();
		BookmarkAssetPath = GetPathName();
	}
}

void UWorldBookmark::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);

	BookmarkGuid = FGuid::NewGuid();
	BookmarkAssetPath = GetPathName();
}

void UWorldBookmark::PostLoad()
{
	Super::PostLoad();

	check(BookmarkGuid.IsValid());
	BookmarkAssetPath = GetPathName();
}

void UWorldBookmark::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
	Super::PreSave(ObjectSaveContext);
	SaveConfig();
}

void UWorldBookmark::OverridePerObjectConfigSection(FString& SectionName)
{
	SectionName = FString::Printf(TEXT("WorldBookmark %s"), *BookmarkGuid.ToString());
}

void UWorldBookmark::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

	if (EditorState.HasState<UWorldEditorState>())
	{
		TSoftObjectPtr<UWorld> World = EditorState.GetStateChecked<UWorldEditorState>().GetStateWorld();
		if (!World.IsNull())
		{
			FSoftObjectPath WorldPath = FSoftObjectPath(World.ToString());
			UAssetRegistryHelpers::FixupRedirectedAssetPath(WorldPath);

			static const FName NAME_BookmarkWorld = "WorldName";
			Context.AddTag(FAssetRegistryTag(NAME_BookmarkWorld, WorldPath.ToString(), FAssetRegistryTag::TT_Hidden));
		}
	}
}

void UWorldBookmark::Load()
{
	UEditorStateSubsystem::Get()->RestoreEditorState(EditorState);

	SetUserLastLoadedTimeStampUTC(FDateTime::UtcNow());
	SaveConfig();
}

void UWorldBookmark::Update()
{
	UWorld* CurrentWorld = GWorld;
	if (CurrentWorld != nullptr && !CurrentWorld->IsGameWorld())
	{
		FScopedTransaction ScopedTransaction(LOCTEXT("UpdateWorldBookmarkTransaction", "Update World Bookmark"));

		UWorld* BookmarkWorld = EditorState.HasState<UWorldEditorState>() ? EditorState.GetState<UWorldEditorState>()->GetStateWorld().Get() : nullptr;
		if (BookmarkWorld != nullptr && BookmarkWorld != CurrentWorld)
		{
			FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("CannotUpdateWorldBookmark", "The bookmark you are trying to update does not belong to the current world."));
			return;
		}

		Modify();

		UEditorStateSubsystem::Get()->CaptureEditorState(EditorState, this);

		PostEditChange();
	}
}

bool UWorldBookmark::GetIsUserFavorite() const
{
	return bFavorite;
}

void UWorldBookmark::SetIsUserFavorite(bool bIsUserFavorite)
{
	if (bIsUserFavorite != bFavorite)
	{
		bFavorite = bIsUserFavorite;
		SaveConfig();
	}
}

FDateTime UWorldBookmark::GetUserLastLoadedTimeStampUTC() const
{
	return LastLoadedTimeStampUTC;
}

void UWorldBookmark::SetUserLastLoadedTimeStampUTC(const FDateTime& InLastLoadedTimeStampUTC)
{
	LastLoadedTimeStampUTC = InLastLoadedTimeStampUTC;
	SaveConfig();
}

#undef LOCTEXT_NAMESPACE
