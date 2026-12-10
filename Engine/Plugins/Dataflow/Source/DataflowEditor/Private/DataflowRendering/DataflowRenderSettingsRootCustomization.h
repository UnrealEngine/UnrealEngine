// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "IDetailRootObjectCustomization.h"
#include "Input/Reply.h"
#include "Templates/SharedPointer.h"
#include "Styling/SlateColor.h"

class FBoolProperty;
class IDetailsView;
class ITableRow;
class SWidget;
class UClass;
class UDataflowRenderableTypeSettings;
struct FSlateBrush;

namespace UE::Dataflow
{
	/**
	 * Heads every render settings object in the construction view details panel with its own row,
	 * so that a node producing several renderables no longer reads as one unlabelled run of
	 * categories.
	 *
	 * The same details view hosts the active tool's property sets, which are passed through
	 * untouched.
	 */
	class FDataflowRenderSettingsRootCustomization : public IDetailRootObjectCustomization
	{
	public:
		/**
		 * @param InDetailsView        View being customized, used to resolve the objects on show.
		 * @param InOnSettingsChanged  Raised after a header edits a setting, so that the caller can
		 *                             re-render the construction scene.
		 */
		FDataflowRenderSettingsRootCustomization(const TSharedRef<IDetailsView>& InDetailsView, FSimpleDelegate InOnSettingsChanged);

		//~ Begin IDetailRootObjectCustomization interface
		virtual TSharedPtr<SWidget> CustomizeObjectHeader(const FDetailsObjectSet& InRootObjectSet, const TSharedPtr<ITableRow>& InTableRow) override;
		virtual bool ShouldDisplayHeader(const FDetailsObjectSet& InRootObjectSet) const override;
		virtual bool AreObjectsVisible(const FDetailsObjectSet& InRootObjectSet) const override;
		virtual EExpansionArrowUsage GetExpansionArrowUsage() const override;
		//~ End IDetailRootObjectCustomization interface

	private:
		/**
		 * The bool a class opted in to show on its header, or null where it opted out or named
		 * something that is not a bool.
		 */
		static FBoolProperty* FindVisibilityProperty(const UClass* SettingsClass);

		/** Settings objects are one per class, so the class alone identifies the object a header speaks for. */
		UDataflowRenderableTypeSettings* FindSettingsObject(const UClass* SettingsClass) const;

		/**
		 * Resolved on every paint rather than captured once: the settings object is shared per
		 * class, so the type it presents - and therefore its accent - can change under a header
		 * that the details view had no reason to rebuild.
		 */
		FSlateColor GetAccentColor(const UClass* SettingsClass) const;

		const FSlateBrush* GetVisibilityBrush(const UClass* SettingsClass) const;
		FReply OnToggleVisibilityClicked(const UClass* SettingsClass);

		TWeakPtr<IDetailsView> DetailsView;
		FSimpleDelegate OnSettingsChanged;
	};
}
