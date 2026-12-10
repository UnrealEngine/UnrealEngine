// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseContentBrowserFactory.h"

#include "VerseContentSource.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ContentBrowserItemWidgets.h"
#include "Containers/VersePath.h"
#include "ContentSources/IContentSource.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "IContentBrowserSingleton.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "TedsVersePathRegistry.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "VersePathKinds.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseContentBrowserFactory)

/**
 * Returns the favorite key of the item of VersePath in the view, with ItemSuffix after the name of the item, and with the domain in the
 * case of the name of its domain row. Verse ignores the case of a domain only, so a Verse path and the domain row can spell the domain
 * in two ways
 */
static FString MakeItemPathKey(const UE::Editor::DataStorage::ICoreProvider& Storage, const UE::Core::FVersePath& VersePath, FStringView ItemSuffix)
{
	using namespace UE::Editor::DataStorage;

	TArray<FString> FolderNames;
	VersePath.ToString().ParseIntoArray(FolderNames, TEXT("/"));
	if (FolderNames.Num() < 2)
	{
		return FString();
	}
	const RowHandle DomainRow = Storage.LookupMappedRow(GetVersePathRootMapping().Key, FMapKey(NormalizeVersePathForLookup(TEXT("/") + FolderNames[0])));
	const FString DomainName = Storage.IsRowAvailable(DomainRow) ? VerseContentBrowser::GetVersePathNameString(Storage, DomainRow) : FString();
	if (!DomainName.IsEmpty())
	{
		FolderNames[0] = DomainName;
	}
	FString ItemName = FolderNames.Pop();
	ItemName.Append(ItemSuffix);
	return UE::Editor::ContentBrowser::MakeItemPathKey(FolderNames, ItemName);
}

void UVerseContentBrowserFactory::PostRegister(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		AssetRenamedHandle = AssetRegistry->OnAssetRenamed().AddUObject(this, &UVerseContentBrowserFactory::OnAssetRenamed);
	}

	IContentBrowserSingleton::Get().RegisterContentSourceFactory(
		FVerseContentSource::ContentSourceName,
		IContentBrowserSingleton::FContentSourceFactory::CreateUObject(this, &UVerseContentBrowserFactory::CreateContentSource));
	bContentSourceRegistered = true;
}

void UVerseContentBrowserFactory::PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	Shutdown();
}

void UVerseContentBrowserFactory::Shutdown()
{
	if (bContentSourceRegistered && FModuleManager::Get().IsModuleLoaded("ContentBrowser"))
	{
		IContentBrowserSingleton::Get().UnregisterContentSourceFactory(FVerseContentSource::ContentSourceName);
	}
	bContentSourceRegistered = false;
	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		AssetRegistry->OnAssetRenamed().Remove(AssetRenamedHandle);
	}
	AssetRenamedHandle.Reset();
}

TSharedRef<UE::Editor::ContentBrowser::IContentSource> UVerseContentBrowserFactory::CreateContentSource()
{
	return MakeShared<FVerseContentSource>();
}

void UVerseContentBrowserFactory::OnAssetRenamed(const FAssetData& AssetData, const FString& OldObjectPath)
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!Storage)
	{
		return;
	}
	const FSoftObjectPath OldAssetPath(OldObjectPath);
	const UE::Core::FVersePath OldVersePath = FPackageName::GetVersePath(
		FTopLevelAssetPath(OldAssetPath.GetLongPackageFName(), OldAssetPath.GetAssetFName()));
	const UE::Core::FVersePath NewVersePath = AssetData.GetVersePath();
	if (OldVersePath.IsValid() && NewVersePath.IsValid())
	{
		// The asset reflection of Verse also writes the value of an asset after its class, as the variable M_Layer_asset after the class
		// M_Layer, and the view shows that variable as an item
		const TPair<FString, FString> ClassKeys(MakeItemPathKey(*Storage, OldVersePath, TEXTVIEW("")), MakeItemPathKey(*Storage, NewVersePath, TEXTVIEW("")));
		const TPair<FString, FString> VariableKeys(MakeItemPathKey(*Storage, OldVersePath, TEXTVIEW("_asset")), MakeItemPathKey(*Storage, NewVersePath, TEXTVIEW("_asset")));
		// A move to the old key of the other item goes last, so a favorite moves once, as for Foo renamed to Foo_asset
		const bool bClassMovesToVariable = ClassKeys.Value.Equals(VariableKeys.Key, ESearchCase::CaseSensitive);
		for (const TPair<FString, FString>* Keys : { bClassMovesToVariable ? &VariableKeys : &ClassKeys, bClassMovesToVariable ? &ClassKeys : &VariableKeys })
		{
			UE::Editor::ContentBrowser::RenameFavorites(*Storage, FVerseContentSource::ContentSourceName, Keys->Key, Keys->Value);
		}
	}
}
