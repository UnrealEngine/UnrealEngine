// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigHierarchyTreeElement.h"

class SModularRigHierarchyTreeView;
class UModularRig;
class UTexture2D;

/** An item in the tree */
class FModularRigHierarchyTreeElement : public TSharedFromThis<FModularRigHierarchyTreeElement>
{
public:
	FModularRigHierarchyTreeElement(const FString& InKey, TWeakPtr<SModularRigHierarchyTreeView> InTreeView, bool bInIsPrimary);

public:
	/** Element Data to display */
	FString Key;
	bool bIsPrimary;
	FName ModuleName;
	FString ConnectorName;
	FName ShortName;
	TArray<TSharedPtr<FModularRigHierarchyTreeElement>> Children;

	TSharedRef<ITableRow> MakeTreeRowWidget(const TSharedRef<STableViewBase>& InOwnerTable, TSharedRef<FModularRigHierarchyTreeElement> InRigTreeElement, TSharedPtr<SModularRigHierarchyTreeView> InTreeView, bool bPinned);

	void RequestRename();

	void RefreshDisplaySettings(const UModularRig* InModularRig);

	TPair<const FSlateBrush*, FSlateColor> GetBrushAndColor(const UModularRig* InModularRig);

	/** Delegate for when the context menu requests a rename */
	DECLARE_DELEGATE(FOnRenameRequested);
	FOnRenameRequested OnRenameRequested;

	static TMap<FSoftObjectPath, TSharedPtr<FSlateBrush>> IconPathToBrush;
	static TArray<TStrongObjectPtr<UTexture2D>> Icons;

	/** The brush to use when rendering an icon */
	const FSlateBrush* IconBrush = nullptr;

	/** The color to use when rendering an icon */
	FSlateColor IconColor;

	/** The color to use when rendering the label text */
	FSlateColor TextColor;
};
