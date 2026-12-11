// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/CharacterTattooBuilderUIFactory.h"

#include "TattooBuilder/CharacterTattooBuilderViewModel.h"
#include "TattooBuilder/Widgets/SCharacterTattooBuilderLayerStack.h"
#include "TattooBuilder/Widgets/SCharacterTattooBuilderPanel.h"
#include "TattooBuilder/Widgets/SCharacterTattooBuilderGallery.h"
#include "TattooBuilder/Widgets/SCharacterTattooBuilderUVCanvas.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderUIFactory"

namespace UE::CharacterEditToolsEditor::Tattoo::Private
{
	static TSharedRef<SWidget> MakeUnavailable()
	{
		return SNew(STextBlock).Margin(8.f).AutoWrapText(true).Text(LOCTEXT("NoModel", "The tattoo tool is not available for this character."));
	}
}

namespace UE::CharacterEditToolsEditor::Tattoo::UIFactory
{
	FUIContext Complete(const FUIContext& InContext)
	{
		FUIContext Result = InContext;
		if (!Result.ViewModel.IsValid())
		{
			if (UCharacterEditTattooBuilderTool* Tool = Result.Model.Get())
			{
				Result.ViewModel = MakeShared<FCharacterTattooBuilderViewModel>(Tool);
			}
		}
		return Result;
	}

	TSharedRef<SWidget> MakePanel(const FUIContext& InContext)
	{
		return SNew(SCharacterTattooBuilderPanel).Context(InContext);
	}

	TSharedRef<SWidget> MakeUVCanvas(const FUIContext& InContext)
	{
		const FUIContext Context = Complete(InContext);
		if (!Context.Model.IsValid())
		{
			return Private::MakeUnavailable();
		}
		return SNew(SCharacterTattooBuilderUVCanvasView).Model(Context.Model).ViewModel(Context.ViewModel);
	}

	TSharedRef<SWidget> MakeLayerStack(const FUIContext& InContext)
	{
		const FUIContext Context = Complete(InContext);
		if (!Context.Model.IsValid())
		{
			return Private::MakeUnavailable();
		}
		return SNew(SCharacterTattooBuilderLayerStack).Model(Context.Model).ViewModel(Context.ViewModel);
	}

	TSharedRef<SWidget> MakeGallery(const FUIContext& InContext)
	{
		const FUIContext Context = Complete(InContext);
		if (!Context.Model.IsValid())
		{
			return Private::MakeUnavailable();
		}
		return SNew(SCharacterTattooBuilderGallery).Model(Context.Model).ViewModel(Context.ViewModel);
	}
}

#undef LOCTEXT_NAMESPACE
