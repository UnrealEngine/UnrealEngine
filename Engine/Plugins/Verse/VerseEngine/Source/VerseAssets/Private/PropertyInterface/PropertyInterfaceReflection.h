// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseAssetReflection.h"

struct FAssetData;
struct FTopLevelAssetPath;

namespace verse::VerseAssetsReflection
{
#if WITH_VERSE_COMPILER
struct FPropertyInterfaceAssetReflection : public Verse::AssetReflection::FOverrideImpl
{
	using Verse::AssetReflection::FOverrideImpl::FOverrideImpl;
	virtual FString GetAssetObjectPath(const FAssetData& AssetData) const override;
	virtual FString GetAssetName(const FAssetData& AssetData) const override;


	static const FTopLevelAssetPath& GetPropertyInterfaceBlueprintAssetPath();
	static const FTopLevelAssetPath& GetPropertyInterfaceBlueprintGeneratedClassAssetPath();
	static const FTopLevelAssetPath& GetVersePropertyInterfaceClassAssetPath();
};

struct FInstancedPropertyInterfaceAssetReflection : public Verse::AssetReflection::FInstancedAssetImpl
{
	FInstancedPropertyInterfaceAssetReflection(const FString& AssetTypeName);

	virtual void QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;

protected:
	virtual bool CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const override;
	virtual void AddRedirectorFragments(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;

private:
	void ReflectInstancedAsset(FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input,
		const FDefinition& PropertyInterfaceDefinition, const FDefinition& HasPropertyInterfaceDefinition, 
		const FDefinition& SubscribablePropertyChangedEventDefinition) const;
};
#endif
}
