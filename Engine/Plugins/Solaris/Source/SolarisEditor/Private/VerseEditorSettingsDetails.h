// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IDetailCustomization.h"
#include "Widgets/Input/SComboBox.h"

/**
 * Replaces the raw "Verse Editor" FName in Editor Preferences > Content Editors > Verse with a dropdown of the
 * registered IVerseEditorAccessor implementations (after FSourceCodeAccessSettingsDetails).
 */
class FVerseEditorSettingsDetails : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

private:
	struct FEditorOption
	{
		FName Id;
		FText Label;
		FText Tooltip;
		bool bEnabled = true;
	};
	using FEditorOptionPtr = TSharedPtr<FEditorOption>;

	/** Plugins can load or unload while Preferences is open, so the list is rebuilt each time the combo opens. */
	void RebuildOptions();
	TSharedRef<SWidget> OnGenerateWidget(FEditorOptionPtr Option);
	void OnSelectionChanged(FEditorOptionPtr Option, ESelectInfo::Type SelectInfo);
	void OnComboBoxOpening();
	FText GetSelectedText() const;

	TArray<FEditorOptionPtr> Options;
	TSharedPtr<SComboBox<FEditorOptionPtr>> ComboBox;
};
