// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/Application/SlateApplication.h"
#include "LevelViewportLayout.h"
#include "SLevelViewport.h"
#include "CinematicViewport/SCinematicLevelViewport.h"
#include "Editor/UnrealEdEngine.h"
#include "UnrealEdGlobals.h"
#include "ILevelEditor.h"

class FCinematicViewportLayoutEntity : public ILevelViewportLayoutEntity
{
public:
	FCinematicViewportLayoutEntity(const FAssetEditorViewportConstructionArgs& Args, TSharedPtr<ILevelEditor> InLevelEditor)
		: Widget(
			SNew(SCinematicLevelViewport)
			.ParentLayout(Args.ParentLayout)
			.ParentLevelEditor(InLevelEditor)
			.LayoutName(Args.ConfigKey)
			)
	{}

	virtual TSharedRef<SWidget> AsWidget() const override { return Widget; }
	virtual TSharedPtr<SLevelViewport> AsLevelViewport() const override { return Widget->GetLevelViewport(); }

	FName GetType() const override
	{
		static FName CinematicName("Cinematic");
		return CinematicName;
	}

	FLevelEditorViewportClient& GetLevelViewportClient() const override { return Widget->GetLevelViewport()->GetLevelViewportClient(); }
	bool IsPlayInEditorViewportActive() const override { return Widget->GetLevelViewport()->IsPlayInEditorViewportActive(); }
	void RegisterGameViewportIfPIE() override{ return Widget->GetLevelViewport()->RegisterGameViewportIfPIE(); }
	void SetKeyboardFocus() override{ FSlateApplication::Get().SetKeyboardFocus(Widget->GetLevelViewport()); }
	void OnLayoutDestroyed() override
	{
		if (IsPlayInEditorViewportActive() || GetLevelViewportClient().IsSimulateInEditorViewport() )
		{
			GUnrealEd->EndPlayMap();
		}
	}
	void SaveConfig(const FString& ConfigString) override{ return Widget->GetLevelViewport()->SaveConfig(ConfigString); }
	void TakeHighResScreenShot() const override {}

protected:

	/** This entity's widget */
	TSharedRef<SCinematicLevelViewport> Widget;
};
