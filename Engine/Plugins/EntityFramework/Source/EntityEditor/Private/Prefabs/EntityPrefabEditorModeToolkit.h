// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	/** Yes closes in-place editing (saving, when bHasUnsavedChanges), No closes and discards (only offered when bHasUnsavedChanges), Cancel keeps it. */
	static EAppReturnType::Type PromptExitInPlaceEditing(bool bHasUnsavedChanges);

private:
	TSharedPtr<SWidget> ViewportOverlayWidget;
};
