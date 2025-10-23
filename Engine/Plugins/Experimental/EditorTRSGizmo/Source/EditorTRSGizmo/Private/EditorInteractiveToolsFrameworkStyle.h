// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateColor.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateTypes.h"

namespace UE::Editor::InteractiveToolsFramework::Private
{
	class FEditorInteractiveToolsFrameworkStyle
		: public FSlateStyleSet
	{
	public:
		static FEditorInteractiveToolsFrameworkStyle& Get();

		virtual const FName& GetStyleSetName() const override;

	private:
		FEditorInteractiveToolsFrameworkStyle();
		virtual ~FEditorInteractiveToolsFrameworkStyle() override;

	private:
		static FName StyleName;
	};
}
