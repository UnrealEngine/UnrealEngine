// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "TedsPropertyRowHandle.h"
#include "Templates/SharedPointer.h"

#include "TedsSpreadsheetColumns.generated.h"

/**
 * Added to a cell's widget row when the cell is read-only
 */
USTRUCT(MinimalAPI)
struct FSpreadsheetCellReadOnlyTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Added to a spreadsheet cell's widget row. Keeps the property-node tree (and the TEDS row it owns)
 * alive for as long as the cell widget is.
 */
USTRUCT(MinimalAPI)
struct FTedsPropertyRootNodeColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TSharedPtr<FPropertyNode> RootNode;
};

/**
 * Added to a spreadsheet cell's widget row. Strong owner of the IPropertyHandle.
 * FPropertyHandleWidgetColumn, is the preferred weak lookup widgets should
 * read from and this column exists to keep what that weak pointer references alive.
 */
USTRUCT(MinimalAPI)
struct FTedsPropertyHandleOwnerColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TSharedPtr<IPropertyHandle> Handle;
};

/**
 * Added to a spreadsheet cell's widget row. Strong owner of the IPropertyUtilities implementation the
 * handle was built with.
 */
USTRUCT(MinimalAPI)
struct FTedsPropertyUtilitiesColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TSharedPtr<IPropertyUtilities> Utilities;
};

/**
 * Added to a spreadsheet cell's widget row. The refresh delegate the cell's widget asks to be
 * rebuilt through.
 */
USTRUCT(MinimalAPI)
struct FTedsPropertyRefreshDelegateColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TSharedPtr<FSimpleDelegate> OnRequestRefresh;
};
