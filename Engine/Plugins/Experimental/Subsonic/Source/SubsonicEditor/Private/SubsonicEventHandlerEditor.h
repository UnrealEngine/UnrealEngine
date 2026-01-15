// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "SubsonicEventHandlerEditor.h"

#include "EditorUndoClient.h"
#include "Framework/Docking/TabManager.h"
#include "IDetailsView.h"
#include "Misc/NotifyHook.h"
#include "Templates/SharedPointer.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "Toolkits/IToolkitHost.h"


// Forward Declarations
class USubsonicEventHandler;


namespace UE::Subsonic::Editor
{
	class FEventHandlerEditor : public FAssetEditorToolkit, public FNotifyHook, public FEditorUndoClient
	{
	public:
		static const FName EditorName;

		FEventHandlerEditor() = default;
		virtual ~FEventHandlerEditor();

		virtual void RegisterTabSpawners(const TSharedRef<FTabManager>& TabManager) override;
		virtual void UnregisterTabSpawners(const TSharedRef<FTabManager>& TabManager) override;

		void Init(const EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, USubsonicEventHandler& EventHandler);

		USubsonicEventHandler* GetEventHandler() const;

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
		TSharedPtr<IDetailsView> DetailsView;
		TSharedPtr<FTabManager::FStack> DetailsStack;
	};
} // namespace UE::Subsonic::Editor
