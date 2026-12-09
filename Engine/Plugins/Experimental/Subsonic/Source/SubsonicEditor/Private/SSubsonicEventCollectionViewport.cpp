// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubsonicEventCollectionViewport.h"

#include "EditorViewportCommands.h"
#include "Framework/Application/SlateApplication.h"
#include "SubsonicEventCollectionEditorCommands.h"
#include "SubsonicEventCollectionViewportClient.h"
#include "SubsonicPreviewScene.h"


namespace UE::Subsonic::Editor
{
	void SSubsonicEventCollectionViewport::Construct(const FArguments& InArgs, const TSharedRef<FSubsonicPreviewScene>& InPreviewScene)
	{
		// Set before the base construct: it calls MakeEditorViewportClient and BindCommands, which
		// need the scene and the transport delegate respectively.
		PreviewScene = InPreviewScene;
		OnToggleAudition = InArgs._OnToggleAudition;

		SEditorViewport::Construct(
			SEditorViewport::FArguments()
			.IsEnabled(FSlateApplication::Get().GetNormalExecutionAttribute()));
	}

	TSharedRef<FEditorViewportClient> SSubsonicEventCollectionViewport::MakeEditorViewportClient()
	{
		check(PreviewScene.IsValid());

		return MakeShared<FSubsonicEventCollectionViewportClient>(PreviewScene.ToSharedRef(), SharedThis(this));
	}

	void SSubsonicEventCollectionViewport::BindCommands()
	{
		SEditorViewport::BindCommands();

		// Space cycles the transform gizmo everywhere else, but this viewport only ever translates,
		// which leaves the chord free for the transport the emitter is being positioned against.
		CommandList->UnmapAction(FEditorViewportCommands::Get().CycleTransformGizmos);

		CommandList->MapAction(
			FEventCollectionEditorCommands::Get().ToggleAudition,
			FExecuteAction::CreateSP(this, &SSubsonicEventCollectionViewport::HandleToggleAudition));
	}

	void SSubsonicEventCollectionViewport::HandleToggleAudition() const
	{
		OnToggleAudition.ExecuteIfBound();
	}
} // namespace UE::Subsonic::Editor
