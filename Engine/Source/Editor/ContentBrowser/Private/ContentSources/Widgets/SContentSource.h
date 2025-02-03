// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ContentSources/IContentSource.h"
#include "Widgets/SCompoundWidget.h"

class IEditorDataStorageProvider;
class IEditorDataStorageUiProvider;

namespace UE::Editor::ContentBrowser
{
	// Displays the widgets for a single content source that is currently active
	class SContentSource : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SContentSource) {}
		
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
		void SetContentSource(const TSharedPtr<IContentSource>& ContentSource);

	private:
		TSharedRef<SWidget> CreateWidget();

	private:
		// The currently active content source
		TSharedPtr<IContentSource> ContentSource;
		IEditorDataStorageProvider* DataStorage = nullptr; 
		IEditorDataStorageUiProvider* DataStorageUi = nullptr;
	};

}