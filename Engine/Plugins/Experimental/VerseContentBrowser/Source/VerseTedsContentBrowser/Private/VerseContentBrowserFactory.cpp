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
		const TPair<FString, FString> ClassKeys(FVerseContentSource::MakePathKey(*Storage, OldVersePath, TEXTVIEW("")), FVerseContentSource::MakePathKey(*Storage, NewVersePath, TEXTVIEW("")));
		const TPair<FString, FString> VariableKeys(FVerseContentSource::MakePathKey(*Storage, OldVersePath, TEXTVIEW("_asset")), FVerseContentSource::MakePathKey(*Storage, NewVersePath, TEXTVIEW("_asset")));
		// A move to the old key of the other item goes last, so a favorite moves once, as for Foo renamed to Foo_asset
		const bool bClassMovesToVariable = ClassKeys.Value.Equals(VariableKeys.Key, ESearchCase::CaseSensitive);
		for (const TPair<FString, FString>* Keys : { bClassMovesToVariable ? &VariableKeys : &ClassKeys, bClassMovesToVariable ? &ClassKeys : &VariableKeys })
		{
			UE::Editor::ContentBrowser::RenameFavorites(*Storage, FVerseContentSource::ContentSourceName, Keys->Key, Keys->Value);
		}
	}
}
