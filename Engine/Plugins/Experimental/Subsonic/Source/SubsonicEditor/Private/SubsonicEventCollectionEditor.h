// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "SubsonicEventCollectionEditor.h"

#include "EditorUndoClient.h"
#include "Framework/Docking/TabManager.h"
#include "IDetailsView.h"
#include "Misc/NotifyHook.h"
#include "SubsonicEventCollectionViews.h"
#include "Templates/SharedPointer.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "Toolkits/IToolkitHost.h"
#include "UObject/StrongObjectPtrTemplates.h"

namespace UE::Subsonic
{
	// Forward Declarations
	class USubsonicEventCollection;

	namespace Editor
	{
		class FEventCollectionEditor : public FAssetEditorToolkit, public FNotifyHook, public FEditorUndoClient
		{
		public:
			static const FName EditorName;

			FEventCollectionEditor() = default;
			virtual ~FEventCollectionEditor();

			virtual void RegisterTabSpawners(const TSharedRef<FTabManager>& TabManager) override;
			virtual void UnregisterTabSpawners(const TSharedRef<FTabManager>& TabManager) override;

			void Init(const EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, USubsonicEventCollection& EventCollection);

			USubsonicEventCollection* GetEventCollection() const;

			/** IToolkit interface */
			virtual FName GetToolkitFName() const override;
			virtual FText GetBaseToolkitName() const override;
			virtual FString GetWorldCentricTabPrefix() const override;
			virtual FLinearColor GetWorldCentricTabColorScale() const override;
			virtual const FSlateBrush* GetDefaultTabIcon() const override;
			virtual FLinearColor GetDefaultTabColor() const override;

			/** IAssetEditorInstance interface */
			virtual FName GetEditorName() const override;

			/** FEditorUndoClient Interface */
			virtual void PostUndo(bool bSuccess) override;
			virtual void PostRedo(bool bSuccess) override { PostUndo(bSuccess); }

		private:
			TSharedPtr<IDetailsView> EventsDetailsView;
			TSharedPtr<FTabManager::FStack> EventsStack;
			TStrongObjectPtr<USubsonicEventsView> EventsView;

			TSharedPtr<IDetailsView> ParametersDetailsView;
			TSharedPtr<FTabManager::FStack> ParametersStack;
			TStrongObjectPtr<USubsonicParametersView> ParametersView;
		};
	} // namespace Editor
} // namespace UE::Subsonic