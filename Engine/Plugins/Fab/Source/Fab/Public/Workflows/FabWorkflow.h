// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "FabWorkflow.generated.h"

struct FFabDownloadStats;
class FFabDownloadRequest;
class SNotificationItem;
class SNotificationProgressWidget;

USTRUCT()
struct FAB_API FFabAssetMetadata
{
	GENERATED_BODY()

	UPROPERTY()
	FString AssetId;

	UPROPERTY()
	FString AssetName;

	UPROPERTY()
	FString AssetType;

	UPROPERTY()
	FString ListingType;

	UPROPERTY()
	FString AssetNamespace;

	UPROPERTY()
	TArray<FString> DistributionPointBaseUrls;

	UPROPERTY()
	bool IsQuixel = false;
};

class FAB_API IFabWorkflow
{
public:
	DECLARE_DELEGATE(FOnFabWorkflowComplete);
	DECLARE_DELEGATE(FOnFabWorkflowCancel);

public:
	IFabWorkflow(const FString& InAssetId, const FString& InAssetName, const FString& InDownloadUrl)
		: AssetId(InAssetId)
		, AssetName(InAssetName)
		, DownloadUrl(InDownloadUrl)
	{}

	virtual ~IFabWorkflow() = default;

	virtual void Execute() = 0;

	FOnFabWorkflowComplete& OnFabWorkflowComplete() { return OnFabWorkflowCompleteDelegate; }
	FOnFabWorkflowCancel& OnFabWorkflowCancel() { return OnFabWorkflowCancelDelegate; }

	virtual const TArray<UObject*>& GetImportedObjects() const { return ImportedObjects; }

	template <class T>
	T* GetImportedObjectOfType() const
	{
		if (UObject* const* FoundObject = ImportedObjects.FindByPredicate([](const auto& O) { return O->IsA(T::StaticClass()); }))
		{
			return Cast<T>(*FoundObject);
		}
		return nullptr;
	}

protected:
	virtual void ImportContent(const TArray<FString>& SourceFiles) {};
	virtual void DownloadContent() = 0;

	virtual void OnContentDownloadProgress(const FFabDownloadRequest* Request, const FFabDownloadStats& DownloadStats) = 0;
	virtual void OnContentDownloadComplete(const FFabDownloadRequest* Request, const FFabDownloadStats& DownloadStats) = 0;

	virtual void CompleteWorkflow() { OnFabWorkflowComplete().ExecuteIfBound(); }
	virtual void CancelWorkflow() { OnFabWorkflowCancel().ExecuteIfBound(); }

	virtual void CreateDownloadNotification();
	virtual void SetDownloadNotificationProgress(const float Progress) const;
	virtual void ExpireDownloadNotification(bool bSuccess) const;

	virtual void CreateImportNotification();
	virtual void ExpireImportNotification(bool bSuccess) const;

public:
	FString AssetId;

protected:
	FString AssetName;
	FString DownloadUrl;

	FString ImportLocation;
	TArray<UObject*> ImportedObjects;

	TSharedPtr<SNotificationItem> DownloadProgressNotification;
	TSharedPtr<SNotificationItem> ImportProgressNotification;
	TSharedPtr<SNotificationProgressWidget> ProgressWidget;

private:
	FOnFabWorkflowComplete OnFabWorkflowCompleteDelegate;
	FOnFabWorkflowCancel OnFabWorkflowCancelDelegate;
};
