// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "DataStorage/CommonTypes.h"
#include "DataStorage/MapKey.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Math/Color.h"
#include "Misc/Optional.h"
#include "Styling/SlateColor.h"
#include "UObject/NameTypes.h"

#include "AssetProcessors.generated.h"

class UAssetDefinitionRegistry;
struct FAssetData;
struct FContentBrowserItemPath;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
} // namespace UE::Editor::DataStorage

namespace UE::TedsAssetDataFactory
{
	/** Live value of the TEDS.TedsAssetDataFactory cvar; effective only when set at boot. */
	bool IsFactoryEnabled();

	/**
	 * Asset-definition color for the asset's class, if any. Shared by the color-sync processor and
	 * born-complete row creation so the two cannot drift.
	 */
	TOptional<FSlateColor> GetAssetDefinitionColor(const UAssetDefinitionRegistry& Registry, const FAssetData& AssetData);
} // namespace UE::TedsAssetDataFactory

/**
 * Temp tag added to a row when it is a favorite before TEDS asset data has processed it
 */
USTRUCT(meta = (DisplayName = "Unresolved Favorite"))
struct FUnresolvedFavoriteColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UE::Editor::DataStorage::FMapKey MappingIndex;
};

UCLASS()
class UTedsAssetDataFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UTedsAssetDataFactory() override = default;

	virtual void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void PreRegister(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void PostRegister(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;

protected:

	void OnSetFolderColor(const FString& Path, UE::Editor::DataStorage::ICoreProvider* DataStorage);
	void OnFavoritesChanged(const FContentBrowserItemPath& ItemPath, bool bAdded, UE::Editor::DataStorage::ICoreProvider* DataStorage);
	void OnAssetDataStorageEnabled(UE::Editor::DataStorage::ICoreProvider* DataStorage);

	void LoadCustomFolderColors();

protected:
	FDelegateHandle OnFavoritesChangedDelegateHandle;

	/**
	 * Mirror of the editor config's custom folder colors ([PathColor] section), keyed by internal folder path.
	 */
	TMap<FName, FLinearColor> CustomFolderColors;
};
