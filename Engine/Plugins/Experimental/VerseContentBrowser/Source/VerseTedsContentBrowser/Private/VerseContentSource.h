// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ContentSources/IContentSource.h"

/** Content source that shows the Verse program in the Content Browser, with Verse modules as folders */
class FVerseContentSource : public UE::Editor::ContentBrowser::IContentSource
{
public:
	/** The name of the content source, and of its factory in IContentBrowserSingleton */
	static const FName ContentSourceName;

	// IContentSource
	virtual FName GetName() override;
	virtual FText GetDisplayName() override;
	virtual FSlateIcon GetIcon() override;
	virtual void GetAssetViewInitParams(UE::Editor::ContentBrowser::FTableViewerInitParams& OutInitParams) override;
	virtual bool OnItemDoubleClicked(UE::Editor::DataStorage::RowHandle Row) override;
	// ~IContentSource
};
