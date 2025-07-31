// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

class FAssetEditorToolkit;

namespace UE::UAF::Editor
{
	class SViewportSceneDescription : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SViewportSceneDescription)
		{}
		SLATE_END_ARGS()
		
		void Construct(const FArguments& InArgs, TSharedPtr<FAssetEditorToolkit> InAssetEditorToolkit);
	};
}