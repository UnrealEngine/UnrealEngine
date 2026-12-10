// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "DataStorage/Handles.h"
#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FPropertyNode;
class IPropertyHandle;
class IPropertyUtilities;
class UObject;

namespace UE::Editor::PropertyEditor
{
	/**
	 * A minimal single-property FPropertyNode tree with one UObject, one property. Keep a copy alive for
	 * as long as the row/handle must remain valid.
	 */
	struct FTedsPropertyNode
	{
		TSharedPtr<FPropertyNode> RootNode;
		TSharedPtr<FPropertyNode> LeafNode;
		TSharedPtr<IPropertyHandle> Handle;
		TSharedPtr<IPropertyUtilities> Utilities;
		TSharedPtr<FSimpleDelegate> OnRequestRefresh;

		/** The property's TEDS row, from LeafNode */
		PROPERTYEDITOR_API UE::Editor::DataStorage::RowHandle GetRowHandle() const;

		bool IsValid() const { return Handle.IsValid(); }
	};

	/**
	 * Builds a minimal node for Object down PropertyPath and the IPropertyHandle for it. Each step after the
	 * first names a member of the struct above it.
	 */
	PROPERTYEDITOR_API FTedsPropertyNode BuildTedsPropertyNode(UObject* Object, TConstArrayView<FName> PropertyPath,
		const FSimpleDelegate& OnRequestRefresh = FSimpleDelegate());
}
