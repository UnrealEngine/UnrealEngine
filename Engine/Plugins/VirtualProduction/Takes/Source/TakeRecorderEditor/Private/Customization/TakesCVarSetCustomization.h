// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "IDetailCustomNodeBuilder.h"
#include "IPropertyTypeCustomization.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class IPropertyHandleSet;

namespace UE::TakeRecorder
{

/**
 * Details customization for FTakesCVarSet.
 *
 * The struct row stands in for the set it contains, so no separate row is shown for the set itself. Entries are
 * added and removed through the usual container buttons; each entry is edited through an STakesCVarNameInputBox,
 * which completes registered console variable names and rejects duplicates as they are committed.
 */
class FTakesCVarSetCustomization : public IPropertyTypeCustomization
{
public:
	/** Static helper to make an instance of FTakesCVarSetCustomization. */
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	//~ Begin IPropertyTypeCustomization interface
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& InChildBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils) override;
	//~ End IPropertyTypeCustomization interface

private:
	/** Handle to the set held by the customized struct. */
	TSharedPtr<IPropertyHandle> CVarsHandle;
};

} // namespace UE::TakeRecorder
