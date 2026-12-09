// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Templates/SharedPointer.h"

// DetailCustomizations
#include "Customizations/ColorStructCustomization.h"

class FDetailWidgetRow;
class FReply;
class IDetailsView;
class IPropertyHandle;
struct FGeometry;
struct FPointerEvent;

/**
 * FLinearColor editor for a data-driven material-edit tool's details panel.
 *
 * Subclasses the engine's FColorStructCustomization to keep all of its standard behavior — the R/G/B/A child
 * rows and reset-to-default — and overrides ONLY the header's color block. The stock block opens the picker
 * via CreateColorPicker(), which holds a single GEditor transaction open for the whole picker-window lifetime
 * (writing NotTransactable in between), collapsing a session to one undo step. This override opens the picker
 * with NO window-lifetime transaction and commits per gesture (mid-drag previews, each mouse-release writes a
 * finished value), so every release produces its own undo transaction — matching the material-edit tool's
 * interactive Preview / finished Commit pipeline.
 *
 * Host-agnostic: a host editor enables it on its tool's details view by calling Register() — the
 * customization names the struct type it targets, so callers do not.
 */
class FCharacterMaterialEditColorCustomization : public FColorStructCustomization
{
public:
	/**
	 * Registers this customization for FLinearColor on InDetailsView, scoped to that view, so its FLinearColor
	 * rows commit per mouse-release. A no-op when InDetailsView is null.
	 */
	static CHARACTEREDITTOOLSEDITOR_API void Register(const TSharedPtr<IDetailsView>& InDetailsView);

protected:
	//~Begin FColorStructCustomization interface
	virtual void MakeHeaderRow(TSharedRef<IPropertyHandle>& InStructPropertyHandle, FDetailWidgetRow& Row) override;
	//~End FColorStructCustomization interface

private:
	/** Factory for the instanced property-type layout; registered by Register(). */
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	/** Opens the color picker (no window-lifetime transaction) when the swatch is left-clicked. */
	FReply OnColorBlockMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);
};
