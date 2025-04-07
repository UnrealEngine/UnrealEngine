// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorViewport.h"

#include "MetaHumanCharacterEditorViewportClient.h"
#include "MetaHumanCharacterEditorLog.h"
#include "SMetaHumanCharacterEditorViewportToolBar.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorActor.h"

#include "EditorViewportCommands.h"
#include "Widgets/Layout/SBox.h"
#include "SViewportToolBar.h"
#include "SEditorViewportToolBarButton.h"
#include "UI/Viewport/SMetaHumanCharacterEditorViewportAnimationBar.h"

void SMetaHumanCharacterEditorViewport::AddOverlayWidget(TSharedRef<SWidget> InWidget, int32 InZOrder /*= INDEX_NONE*/)
{
	ViewportOverlay->AddSlot(InZOrder)
	[
		InWidget
	];
}

void SMetaHumanCharacterEditorViewport::RemoveOverlayWidget(TSharedRef<SWidget> InWidget)
{
	ViewportOverlay->RemoveSlot(InWidget);
}

TSharedPtr<SWidget> SMetaHumanCharacterEditorViewport::MakeViewportToolbar()
{
	return SNew(SMetaHumanCharacterEditorViewportToolBar)
		.ToolbarsViewportClient(GetMetaHumanCharacterEditorViewportClient())
		.CharacterEnvironment_Lambda([this]()
		{
			return GetMetaHumanCharacterEditorViewportClient()->WeakCharacter->ViewportSettings.CharacterEnvironment;
		})
		.LightRotation_Lambda([this]
		{
			return GetMetaHumanCharacterEditorViewportClient()->WeakCharacter->ViewportSettings.LightRotation;
		})
		.TonemapperEnabled_Lambda([this]
		{
			return GetMetaHumanCharacterEditorViewportClient()->WeakCharacter->ViewportSettings.bTonemapperEnabled;
		})
		.CharacterLOD_Lambda([this]()
		{
			return this->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter->ViewportSettings.LevelOfDetail;
		})
		.CameraFrame_Lambda([this]()
		{
			return this->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter->ViewportSettings.CameraFrame;
		})
		.RenderingQuality_Lambda([this]()
		{
			return this->GetMetaHumanCharacterEditorViewportClient()->WeakCharacter->ViewportSettings.RenderingQuality;
		});
}

TSharedRef<FMetaHumanCharacterViewportClient> SMetaHumanCharacterEditorViewport::GetMetaHumanCharacterEditorViewportClient() const
{
	return StaticCastSharedPtr<FMetaHumanCharacterViewportClient>(Client).ToSharedRef();
}

