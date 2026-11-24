// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Templates/SharedPointer.h"

#include "VerseContentBrowserFactory.generated.h"

namespace UE::Editor::ContentBrowser { class IContentSource; }

/**
 * Registers the Verse content source, which shows the Verse path rows in the Content Browser. The Verse path registry makes
 * one Verse path row for each Verse definition. The Verse content source shows:
 * - Each domain and module, as a folder
 * - Each class and interface, as an asset. A Verse struct is a class in the registry
 * - Each constant or variable with a Verse asset, as an asset
 * - No other definitions, such as functions
 */
UCLASS()
class UVerseContentBrowserFactory final : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	// UEditorDataStorageFactory
	virtual void PostRegister(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	// ~UEditorDataStorageFactory

	/** Unregisters the Verse content source if PostRegister registered it */
	void Shutdown();

private:
	TSharedRef<UE::Editor::ContentBrowser::IContentSource> CreateContentSource();

private:
	bool bContentSourceRegistered = false;
};
