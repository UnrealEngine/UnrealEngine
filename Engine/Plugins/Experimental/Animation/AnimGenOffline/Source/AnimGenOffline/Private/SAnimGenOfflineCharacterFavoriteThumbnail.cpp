// Copyright Epic Games, Inc. All Rights Reserved.

#include "SAnimGenOfflineAddCharacterDialog.h"

#include "ProfilingDebugging/MiscTrace.h"
#include "AnimGenOfflineFavoriteThumbnailLoader.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "Styling/SlateBrush.h"
#include "ThumbnailExternalCache.h"

namespace UE::AnimGenOffline
{
	void SAnimGenOfflineAddCharacterDialog::CancelFavoriteThumbnails()
	{
		check(IsInGameThread());
		PendingThumbnailItems.Reset();
		ActiveThumbnailItems.Reset();
		TArray<TSharedPtr<FStreamableHandle>> PreviousHandles;
		PreviousHandles.Reserve(FavoriteItems.Num());
		for (const TSharedPtr<FAnimGenOfflineCharacterFavoriteItem>& Item : FavoriteItems)
		{
			if (!Item)
			{
				continue;
			}
			if (Item->ThumbnailRequest)
			{
				if (!Item->ThumbnailRequest->bComplete.Load() && !Item->ThumbnailRequest->bCanceled.Load())
				{
					TRACE_BOOKMARK(TEXT("AnimGenOffline Thumbnail cancel requested Request=%p"), Item->ThumbnailRequest.Get());
				}
				Item->ThumbnailRequest->bCanceled.Store(true);
				Item->ThumbnailRequest.Reset();
			}
			if (Item->ThumbnailLoadHandle)
			{
				PreviousHandles.Add(MoveTemp(Item->ThumbnailLoadHandle));
			}
		}
		for (const TSharedPtr<FStreamableHandle>& Handle : PreviousHandles)
		{
			if (Handle)
			{
				Handle->CancelHandle();
			}
		}
	}

	EVisibility SAnimGenOfflineAddCharacterDialog::GetFavoriteProgressVisibility() const
	{
		if (bClosing)
		{
			return EVisibility::Collapsed;
		}
		const bool bDiscoveringFavorites = bAsyncInitialization && bInitializing && InitializationStage <= EInitializationStage::BuildFavorites;
		if (bDiscoveringFavorites)
		{
			return EVisibility::HitTestInvisible;
		}
		for (const TWeakPtr<FAnimGenOfflineCharacterFavoriteItem>& PendingItem : PendingThumbnailItems)
		{
			const TSharedPtr<FAnimGenOfflineCharacterFavoriteItem> Item = PendingItem.Pin();
			if (Item && FavoriteItems.Contains(Item) && FilteredFavoriteItems.Contains(Item) &&
				!Item->CapturedThumbnailBrush && !Item->bThumbnailLoadRequested)
			{
				return EVisibility::HitTestInvisible;
			}
		}
		for (const TWeakPtr<FAnimGenOfflineCharacterFavoriteItem>& ActiveItem : ActiveThumbnailItems)
		{
			const TSharedPtr<FAnimGenOfflineCharacterFavoriteItem> Item = ActiveItem.Pin();
			if (!Item || !FavoriteItems.Contains(Item))
			{
				continue;
			}
			if ((Item->ThumbnailRequest && !Item->ThumbnailRequest->bCanceled.Load()) ||
				(Item->ThumbnailLoadHandle && !Item->ThumbnailLoadHandle->HasLoadCompleted() && !Item->ThumbnailLoadHandle->WasCanceled()))
			{
				return EVisibility::HitTestInvisible;
			}
		}
		return EVisibility::Collapsed;
	}

	void SAnimGenOfflineAddCharacterDialog::QueueFavoriteThumbnail(const TSharedPtr<FAnimGenOfflineCharacterFavoriteItem>& Item)
	{
		check(IsInGameThread());
		if (bClosing || !Item || Item->CapturedThumbnailBrush.IsValid() || Item->bThumbnailLoadRequested)
		{
			return;
		}
		const bool bAlreadyQueued = PendingThumbnailItems.ContainsByPredicate([&Item](const TWeakPtr<FAnimGenOfflineCharacterFavoriteItem>& PendingItem)
			{
				return PendingItem.Pin() == Item;
			});
		if (bAlreadyQueued)
		{
			return;
		}
		PendingThumbnailItems.Add(Item);
		if (!ThumbnailTimer)
		{
			ThumbnailTimer = RegisterActiveTimer(0.0f,
				FWidgetActiveTimerDelegate::CreateSP(this, &SAnimGenOfflineAddCharacterDialog::LoadFavoriteThumbnailOnTick));
		}
	}

	EActiveTimerReturnType SAnimGenOfflineAddCharacterDialog::LoadFavoriteThumbnailOnTick(double CurrentTime, float DeltaTime)
	{
		check(IsInGameThread());
		if (bClosing)
		{
			CancelFavoriteThumbnails();
			ThumbnailTimer.Reset();
			return EActiveTimerReturnType::Stop;
		}
		PendingThumbnailItems.RemoveAll([this](const TWeakPtr<FAnimGenOfflineCharacterFavoriteItem>& PendingItem)
		{
			const TSharedPtr<FAnimGenOfflineCharacterFavoriteItem> Item = PendingItem.Pin();
			return !Item || !FavoriteItems.Contains(Item) || !FilteredFavoriteItems.Contains(Item) ||
				Item->CapturedThumbnailBrush || Item->bThumbnailLoadRequested;
		});
		for (int32 ItemIndex = 0; ItemIndex < ActiveThumbnailItems.Num(); ++ItemIndex)
		{
			const TSharedPtr<FAnimGenOfflineCharacterFavoriteItem> Item = ActiveThumbnailItems[ItemIndex].Pin();
			if (!Item || !FavoriteItems.Contains(Item))
			{
				ActiveThumbnailItems.RemoveAt(ItemIndex--, EAllowShrinking::No);
				continue;
			}
			if (Item->ThumbnailLoadHandle && Item->ThumbnailLoadHandle->WasCanceled())
			{
				Item->ThumbnailLoadHandle.Reset();
			}
			if (Item->ThumbnailRequest && Item->ThumbnailRequest->bComplete.Load())
			{
				if (!Item->ThumbnailRequest->bCanceled.Load())
				{
					CreateCapturedThumbnailBrush(*Item, Item->ThumbnailRequest->Thumbnail);
				}
				const bool bFavoriteCapture = Item->bHasFavoriteThumbnailSource && Item->ThumbnailRequest->SourceIndex == 0;
				Item->ThumbnailRequest.Reset();
				if (!bFavoriteCapture && !Item->ThumbnailTexturePath.IsNull())
				{
					RequestFavoriteThumbnailTexture(Item);
				}
				if (!Item->ThumbnailLoadHandle)
				{
					ActiveThumbnailItems.RemoveAt(ItemIndex, EAllowShrinking::No);
				}
				break;
			}
			if (!Item->ThumbnailRequest && !Item->ThumbnailLoadHandle)
			{
				ActiveThumbnailItems.RemoveAt(ItemIndex--, EAllowShrinking::No);
			}
		}
		if (ActiveThumbnailItems.Num() < 4 && CanStartFavoriteThumbnailLoad())
		{
			while (!PendingThumbnailItems.IsEmpty())
			{
				const TSharedPtr<FAnimGenOfflineCharacterFavoriteItem> Item = PendingThumbnailItems[0].Pin();
				PendingThumbnailItems.RemoveAt(0, EAllowShrinking::No);
				if (!Item || !FavoriteItems.Contains(Item) || !FilteredFavoriteItems.Contains(Item))
				{
					continue;
				}
				RequestFavoriteThumbnail(Item);
				break;
			}
		}
		if (PendingThumbnailItems.IsEmpty() && ActiveThumbnailItems.IsEmpty())
		{
			ThumbnailTimer.Reset();
			return EActiveTimerReturnType::Stop;
		}
		return EActiveTimerReturnType::Continue;
	}

	void SAnimGenOfflineAddCharacterDialog::RequestFavoriteThumbnail(const TSharedPtr<FAnimGenOfflineCharacterFavoriteItem>& Item)
	{
		check(IsInGameThread());
		if (bClosing || !Item || Item->CapturedThumbnailBrush || Item->bThumbnailLoadRequested)
		{
			return;
		}
		Item->bThumbnailLoadRequested = true;
		TArray<FAnimGenOfflineFavoriteThumbnailSource> Sources;
		Sources.Reserve(3);
		TArray<FSoftObjectPath, TInlineAllocator<3>> Paths;
		Paths.Add(Item->FavoriteAssetPath);
		Paths.AddUnique(Item->ThumbnailAssetPath);
		Paths.AddUnique(Item->ThumbnailMeshPath);
		const IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
		for (const FSoftObjectPath& Path : Paths)
		{
			if (Path.IsNull())
			{
				continue;
			}
			const FAssetData AssetData = Registry.GetAssetByObjectPath(Path);
			if (!AssetData.IsValid())
			{
				continue;
			}
			if (AssetData.IsInstanceOf(UTexture2D::StaticClass()) && Item->ThumbnailTexturePath.IsNull())
			{
				Item->ThumbnailTexturePath = Path;
			}
			Item->bHasFavoriteThumbnailSource |= Path == Item->FavoriteAssetPath;
			FAnimGenOfflineFavoriteThumbnailSource& Source = Sources.AddDefaulted_GetRef();
			Source.AssetFullName = FName(*AssetData.GetFullName());
			if (const FObjectThumbnail* Cached = ThumbnailTools::FindCachedThumbnail(AssetData.GetFullName()))
			{
				Source.CachedThumbnail = *Cached;
			}
			FPackageName::TryConvertLongPackageNameToFilename(AssetData.PackageName.ToString(), Source.PackageFilename,
				FPackageName::GetAssetPackageExtension());
			Source.ExternalCacheFilenames.Add(FPaths::ProjectDir() / FThumbnailExternalCache::GetCachedEditorThumbnailsFilename());
			const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPluginFromPath(Path.ToString());
			if (Plugin)
			{
				Source.ExternalCacheFilenames.Add(Plugin->GetBaseDir() / FThumbnailExternalCache::GetCachedEditorThumbnailsFilename());
			}
		}
		Item->ThumbnailRequest = LoadFavoriteThumbnailAsync(MoveTemp(Sources));
		if (Item->ThumbnailRequest)
		{
			ActiveThumbnailItems.Add(Item);
		}
		else
		{
			Item->bThumbnailLoadRequested = false;
			QueueFavoriteThumbnail(Item);
		}
	}

	void SAnimGenOfflineAddCharacterDialog::RequestFavoriteThumbnailTexture(const TSharedPtr<FAnimGenOfflineCharacterFavoriteItem>& Item)
	{
		if (!Item || bClosing || !FavoriteItems.Contains(Item))
		{
			return;
		}
		const FSoftObjectPath TexturePath = Item->ThumbnailTexturePath;
		UTexture2D* LoadedTexture = Cast<UTexture2D>(TexturePath.ResolveObject());
		if (LoadedTexture)
		{
			Item->CapturedThumbnailTexture.Reset(LoadedTexture);
			Item->CapturedThumbnailBrush = MakeShared<FSlateBrush>();
			Item->CapturedThumbnailBrush->SetResourceObject(LoadedTexture);
			Item->CapturedThumbnailBrush->ImageSize = FVector2f(static_cast<float>(LoadedTexture->GetSizeX()), static_cast<float>(LoadedTexture->GetSizeY()));
			return;
		}
		const TWeakPtr<SAnimGenOfflineAddCharacterDialog> WeakDialog = SharedThis(this);
		const TWeakPtr<FAnimGenOfflineCharacterFavoriteItem> WeakItem = Item;
		const FStreamableDelegate Completion = FStreamableDelegate::CreateLambda([WeakDialog, WeakItem, TexturePath]()
			{
				const TSharedPtr<SAnimGenOfflineAddCharacterDialog> Dialog = WeakDialog.Pin();
				const TSharedPtr<FAnimGenOfflineCharacterFavoriteItem> LoadedItem = WeakItem.Pin();
				if (!Dialog || Dialog->bClosing || !LoadedItem || !Dialog->FavoriteItems.Contains(LoadedItem) ||
					LoadedItem->ThumbnailTexturePath != TexturePath)
				{
					return;
				}
				UTexture2D* Texture = Cast<UTexture2D>(TexturePath.ResolveObject());
				if (Texture)
				{
					LoadedItem->CapturedThumbnailTexture.Reset(Texture);
					LoadedItem->CapturedThumbnailBrush = MakeShared<FSlateBrush>();
					LoadedItem->CapturedThumbnailBrush->SetResourceObject(Texture);
					LoadedItem->CapturedThumbnailBrush->ImageSize = FVector2f(static_cast<float>(Texture->GetSizeX()), static_cast<float>(Texture->GetSizeY()));
				}
				LoadedItem->ThumbnailLoadHandle.Reset();
			});
		Item->ThumbnailLoadHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(TexturePath, Completion);
	}
}
