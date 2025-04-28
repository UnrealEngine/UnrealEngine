// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "Library/MediaViewerLibraryGroup.h"
#include "Library/MediaViewerLibraryItem.h"
#include "Misc/Guid.h"

#include "MediaViewerLibraryIni.generated.h"

namespace UE::MediaViewer::Private
{
	class FMediaViewerLibrary;
}

USTRUCT()
struct FMediaViewerLibraryItemData
{
	GENERATED_BODY()

	UPROPERTY()
	FName ItemType;

	UPROPERTY()
	FMediaViewerLibraryItem Item;
};

UCLASS(Config = EditorPerProjectUserSettings)
class UMediaViewerLibraryIni : public UObject
{
	GENERATED_BODY()

public:
	static UMediaViewerLibraryIni& Get();

	void SaveLibrary(const TSharedRef<UE::MediaViewer::Private::FMediaViewerLibrary>& InLibrary);

	void LoadLibrary(const TSharedRef<UE::MediaViewer::Private::FMediaViewerLibrary>& InLibrary) const;

	bool HasGroup(const FGuid& InGroupId) const;

	bool HasItem(const FGuid& InItemId) const;

protected:
	UPROPERTY(Config)
	TArray<FMediaViewerLibraryGroup> Groups;

	UPROPERTY(Config)
	TArray<FMediaViewerLibraryItemData> Items;
};
