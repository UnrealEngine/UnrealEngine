// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Streaming/EntityStreamingAssetUserData.h"
#include "AssetUserDataEntity.generated.h"

UCLASS()
class UEntityStreamingAssetUserDataEntity : public UEntityStreamingAssetUserData
{
	GENERATED_UCLASS_BODY()

public:
	virtual TUniquePtr<IEntityInitializer> MakeEntityInitializer(const IEntityInitializer::FParams& InParams) const override;
	virtual void PopulateLoadedEntities(FStreamingCellInstance& Cell, const UPackage* LoadedPackage) override;

#if WITH_EDITOR
	virtual void OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext) override;

	/** External entity packages the cell list is compiled from, set when linking for a cook. */
	TArray<FName> CookEntityPackages;
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
	static void AppendToClassSchema(FAppendToClassSchemaContext& Context);
#endif // WITH_EDITORONLY_DATA
};
