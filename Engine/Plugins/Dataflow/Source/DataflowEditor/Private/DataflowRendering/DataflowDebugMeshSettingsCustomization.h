// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"
#include "Layout/Visibility.h"

class IPropertyHandle;
class SWidget;

namespace UE::Dataflow
{
	/**
	 * Compacts the per-element debug mesh settings, which the construction view shows for anything
	 * that converts to a dynamic mesh and therefore shows most of the time.
	 *
	 * The two toggles that matter move onto the struct's own row, so vertex and face debugging can
	 * be switched at a glance, and the numbers behind the normals only appear once they are on.
	 */
	class FDataflowDebugMeshRenderElementSettingsCustomization : public IPropertyTypeCustomization
	{
	public:
		static TSharedRef<IPropertyTypeCustomization> MakeInstance();

		//~ Begin IPropertyTypeCustomization interface
		virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
		virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
		//~ End IPropertyTypeCustomization interface

	private:
		/** Builds a "[toggle] Label [colour]" cluster from the two handles driving one debug element. */
		TSharedRef<SWidget> MakeToggleAndColor(const TSharedPtr<IPropertyHandle>& ToggleHandle, const TSharedPtr<IPropertyHandle>& ColorHandle, const FText& Label) const;

		/** Visible only once its toggle is on, so the numbers do not sit there greyed out. */
		EVisibility GetDependentRowVisibility(TSharedPtr<IPropertyHandle> ToggleHandle) const;
	};
}
