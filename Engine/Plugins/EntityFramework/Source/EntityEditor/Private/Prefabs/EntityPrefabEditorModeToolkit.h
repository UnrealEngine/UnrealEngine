// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Toolkits/BaseToolkit.h"

class FEntityPrefabEditorModeToolkit : public FModeToolkit
{
public:
	FEntityPrefabEditorModeToolkit() = default;
	virtual ~FEntityPrefabEditorModeToolkit() override;

	virtual void  Init(const TSharedPtr<IToolkitHost>& InitToolkitHost, TWeakObjectPtr<UEdMode> InOwningMode) override;
	virtual FName GetToolkitFName() const override;
	virtual FText GetBaseToolkitName() const override;
	virtual void  RequestModeUITabs() override;

	static EAppReturnType::Type PromptCloseEditors();

private:
	TSharedPtr<SWidget> ViewportOverlayWidget;
};
