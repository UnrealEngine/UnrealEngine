// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "SEditorViewport.h"
#include "Templates/SharedPointer.h"


namespace UE::Subsonic::Editor
{
	class FSubsonicPreviewScene;

	// Hosts the Event Collection Editor preview scene. The scene is created elsewhere and shared, so a
	// reference is taken rather than sole ownership: it has to stay alive for as long as the viewport
	// client the base class holds, whichever of the two is released first.
	class SSubsonicEventCollectionViewport final : public SEditorViewport
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicEventCollectionViewport) { }
			SLATE_EVENT(FSimpleDelegate, OnToggleAudition)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<FSubsonicPreviewScene>& InPreviewScene);

	protected:
		//~ Begin SEditorViewport interface
		virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;
		virtual void BindCommands() override;
		//~ End SEditorViewport interface

	private:
		void HandleToggleAudition() const;

		FSimpleDelegate OnToggleAudition;

		// Set before the base class construct, which is what builds the client that needs it.
		TSharedPtr<FSubsonicPreviewScene> PreviewScene;
	};
} // namespace UE::Subsonic::Editor
