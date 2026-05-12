// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/SparseSet.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"

struct FAssetData;
struct FSlateBrush;

namespace UE::Insights
{
	class FTableTreeNode;
}

namespace UE::Insights::ObjectProfiler
{

class FObjectNode;
struct FAssetInfoNode;

struct FActorInfo
{
	FSoftObjectPath Path;
	FGuid Guid;

	friend uint32 GetTypeHash(const FActorInfo& Info)
	{
		return HashCombine(GetTypeHash(Info.Path), GetTypeHash(Info.Guid));
	}
	friend bool operator==(const FActorInfo& Left, const FActorInfo& Right)
	{
		return Left.Path == Right.Path
			&& Left.Guid == Right.Guid;
	}
	friend bool operator!=(const FActorInfo& Left, const FActorInfo& Right)
	{
		return !(Left == Right);
	}
};

struct FActorSet
{
	TSet<FActorInfo> Actors;

	FActorSet() = default;
	FActorSet(TSet<FActorInfo>&& InActors)
		: Actors(MoveTemp(InActors))
	{
	}

	int32 Num() const { return Actors.Num(); }
};

class IAssetInfoCategory
{
public:
	IAssetInfoCategory() = default;
	virtual ~IAssetInfoCategory() = default;

	virtual uint64 GetId() const = 0;

	virtual FText GetDisplayName() const = 0;
	virtual FLinearColor GetColor() const = 0;
	virtual const FSlateBrush* GetIcon() const = 0;
};

class IAssetInfoProvider
{
public:
	IAssetInfoProvider() = default;
	virtual ~IAssetInfoProvider() = default;

	virtual const IAssetInfoCategory& GetClassCategory(const FName InClassName) const = 0;
	virtual const IAssetInfoCategory& GetObjectCategory(const FName InClassName, const TCHAR* InObjectName, const TCHAR* InObjectPath = nullptr) const = 0;

	virtual FText GetDisplayName(const FAssetData& InAssetData, const FName InClassName) const = 0;
	virtual FLinearColor GetColor(const FAssetData& InAssetData, const FName InClassName) const = 0;
	virtual const FSlateBrush* GetIcon(const FAssetData& InAssetData, const FName InClassName) const = 0;
	virtual const FSlateBrush* GetThumbnail(const FAssetData& InAssetData, const FName InClassName) const = 0;

	virtual bool GetAssetData(const FObjectNode& InObjectNode, FAssetData& OutAsset) const { return false; }
	virtual bool FindMatchedAsset(const TArray<TSharedPtr<FTableTreeNode>>& InSelectedNodes, FAssetData& OutAsset) const { return false; }

	virtual bool GetActors(const FAssetData& InAssetData, TArray<FSoftObjectPath>& OutActors) const { return false; }
	virtual TMap<FName, TSharedRef<FActorSet>> MatchNamesToActors(const TArray<FName>& PackageNames) const { return TMap<FName, TSharedRef<FActorSet>>(); }

	virtual void GetValidationIssues(const FAssetData& InAssetData, TArray<FText>& OutIssues) const {}

	virtual bool BrowseToAsset(const FAssetInfoNode& InAssetInfo) const { return false; }
	virtual bool BrowseToActor(const FAssetInfoNode& InAssetInfo) const { return false; }

	virtual void ConvertRuntimePathToEditorPath(FString& ObjectPath) const {}

	virtual bool ShouldMaskAssetIdentity(const FAssetData& MatchedAsset) const { return false; }
};

} // namespace UE::Insights::ObjectProfiler
