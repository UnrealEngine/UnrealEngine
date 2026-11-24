// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseContentBrowserFactory.h"

#include "VerseContentSource.h"

#include "ContentSources/IContentSource.h"
#include "IContentBrowserSingleton.h"
#include "Modules/ModuleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseContentBrowserFactory)

void UVerseContentBrowserFactory::PostRegister(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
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
}

TSharedRef<UE::Editor::ContentBrowser::IContentSource> UVerseContentBrowserFactory::CreateContentSource()
{
	return MakeShared<FVerseContentSource>();
}
