// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"

class IDetailCustomNodeBuilder;
class IPropertyHandle;
class IPropertyUtilities;
class SWidget;

namespace UE::Subsonic::Editor
{
	// The add and remove-all buttons of the store StoreHandle edits, as its header row shows them; null when the handle
	// holds no parameters. Remove-all leaves the audio handle entries (see SubsonicDataStoreHandle.h). Both are disabled
	// while StoreHandle edits the stores of several objects at once.
	TSharedPtr<SWidget> MakeParameterStoreButtons(const TSharedRef<IPropertyHandle>& StoreHandle);

	// The rows of the parameters in the store StoreHandle edits, as its children show them, for a panel that lists them
	// without the store's own row; null when the handle holds no parameters. Audio handle entries get no row.
	TSharedPtr<IDetailCustomNodeBuilder> MakeParameterStoreRows(const TSharedRef<IPropertyHandle>& StoreHandle, const TSharedPtr<IPropertyUtilities>& PropertyUtilities);

	// Details customization for FSubsonicParameterStore.
	// Presents a flat list of every parameter in the store, where each row exposes an
	// eye-icon toggle that flips the parameter's ESubsonicMemberAccess between Public
	// (bindable and mutable from runtime callers) and Private (bindable only as default
	// values on actions, not accessible for runtime mutation).
	class FSubsonicParameterStoreCustomization : public IPropertyTypeCustomization
	{
	public:
		static TSharedRef<IPropertyTypeCustomization> MakeInstance();

		virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils) override;
		virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils) override;
	};
} // namespace UE::Subsonic::Editor
