// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Brushes/SlateImageBrush.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Interfaces/IPluginManager.h"

class FChaosDeformableEditorStyle final : public FSlateStyleSet
{
public:
	FChaosDeformableEditorStyle() : FSlateStyleSet("ChaosDeformableEditorStyle")
	{
		const FVector2f Icon16x16(16.f, 16.f);
		const FVector2f Icon64x64(64.f, 64.f);

		SetContentRoot(IPluginManager::Get().FindPlugin("ChaosDeformable")->GetBaseDir() / TEXT("Resources"));
		Set("ClassIcon.DeformableAsset", new FSlateVectorImageBrush(RootToContentDir(TEXT("DeformableAsset_16x.svg")), Icon16x16));
		Set("ClassThumbnail.DeformableAsset", new FSlateVectorImageBrush(RootToContentDir(TEXT("DeformableAsset_64x.svg")), Icon64x64));
		FSlateStyleRegistry::RegisterSlateStyle(*this);
	}

	~FChaosDeformableEditorStyle()
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*this);
	}

public:

	static FChaosDeformableEditorStyle& Get()
	{
		if (!Singleton.IsSet())
		{
			Singleton.Emplace();
		}
		return Singleton.GetValue();
	}

	static void Destroy()
	{
		Singleton.Reset();
	}

private:
	static TOptional<FChaosDeformableEditorStyle> Singleton;
};