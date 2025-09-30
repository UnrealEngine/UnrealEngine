// Copyright Epic Games, Inc. All Rights Reserved.

#include "VariablesOutlinerEntryItem.h"

#include "ISceneOutliner.h"
#include "SceneOutlinerStandaloneTypes.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "EditorUtils.h"
#include "ScopedTransaction.h"
#include "UncookedOnlyUtils.h"
#include "Entries/AnimNextRigVMAssetEntry.h"
#include "UObject/Package.h"
#include "Widgets/Views/SListView.h"
#include "Common/Outliner/OutlinerDragDropOps.h"
#include "Entries/AnimNextVariableEntry.h"

#define LOCTEXT_NAMESPACE "VariablesOutlinerTreeItem"

namespace UE::UAF::Editor
{

const FSceneOutlinerTreeItemType FVariablesOutlinerEntryItem::Type(&FOutlinerEntryItem::Type);

FVariablesOutlinerEntryItem::FVariablesOutlinerEntryItem(const FVariablesOutlinerEntryItem::FItemData& InItemData)
: FOutlinerEntryItem(FVariablesOutlinerEntryItem::Type, { InItemData.Entry ? InItemData.Entry ->GetTypedOuter<UAnimNextRigVMAsset>() : nullptr, InItemData.SortValue })
	, WeakEntry(InItemData.Entry)
	, PropertyPath(InItemData.Property)
	, bStructOwner(InItemData.Property != nullptr)
{
}

bool FVariablesOutlinerEntryItem::IsValid() const
{
	return WeakEntry.Get() != nullptr || PropertyPath.Get() != nullptr;
}

FSceneOutlinerTreeItemID FVariablesOutlinerEntryItem::GetID() const
{
	if (UAnimNextVariableEntry* Entry = WeakEntry.Get())
	{
		return HashCombine(GetTypeHash(Entry), GetTypeHash(WeakSharedVariablesEntry.Get()));
	}
	else
	{
		return HashCombine(GetTypeHash(PropertyPath), GetTypeHash(WeakSharedVariablesEntry.Get()));
	}
}

FString FVariablesOutlinerEntryItem::GetDisplayString() const
{
	if(UAnimNextRigVMAssetEntry* Entry = WeakEntry.Get())
	{
		return Entry->GetDisplayName().ToString();
	}
	else if (const FProperty* Property = PropertyPath.Get())
	{
		return Property->GetName();
	}

	return FString();
}

FString FVariablesOutlinerEntryItem::GetPackageName() const
{
	if(UAnimNextRigVMAssetEntry* Entry = WeakEntry.Get())
	{
		return Entry->GetPackage()->GetName();
	}
	else if (const FProperty* Property = PropertyPath.Get())
	{
		return Property->GetOwner<UScriptStruct>()->GetPackage()->GetName();
	}
	
	return ISceneOutlinerTreeItem::GetPackageName();
}

void FVariablesOutlinerEntryItem::Rename(const FText& InNewName) const
{
	if(UAnimNextRigVMAssetEntry* Entry = WeakEntry.Get())
	{
		FScopedTransaction Transaction(LOCTEXT("RenameVariable", "Rename variable"));
		const FName NewName = FName(*InNewName.ToString());
		UncookedOnly::FUtils::RenameVariable(CastChecked<UAnimNextVariableEntry>(Entry), NewName);
	}
}

bool FVariablesOutlinerEntryItem::ValidateName(const FText& InNewName, FText& OutErrorMessage) const
{
	UAnimNextVariableEntry* Entry = WeakEntry.Get();
	if(Entry == nullptr)
	{
		OutErrorMessage = LOCTEXT("InvalidVariableError", "Variable is invalid");
		return false;
	}

	UAnimNextRigVMAssetEditorData* EditorData = Entry->GetTypedOuter<UAnimNextRigVMAssetEditorData>();
	if(EditorData == nullptr)
	{
		OutErrorMessage = LOCTEXT("InvalidEditorDataError", "Variable has invalid editor data");
		return false;
	}

	const FString NewString = InNewName.ToString();
	if (!Editor::FUtils::IsValidParameterNameString(NewString, OutErrorMessage))
	{
		return false;
	}

	FName Name(*NewString);
	// Cannot have two entries with matching names
	UAnimNextRigVMAssetEntry* ExistingEntry = EditorData->FindEntry(Name);
	if(ExistingEntry && ExistingEntry != Entry)
	{
		OutErrorMessage = LOCTEXT("NameExistsError", "Variable name already exists in this asset");
		return false;
	}

	return true;
}

void FVariablesOutlinerEntryItem::SetAccessSpecifier(const EAnimNextExportAccessSpecifier& InSpecifier) const
{
	IAnimNextRigVMExportInterface* Export = Cast<IAnimNextRigVMExportInterface>(WeakEntry.Get());
	if(Export == nullptr)
	{
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("SetAccessSpecifierTransaction", "Set Access Specifier"));
	Export->SetExportAccessSpecifier(InSpecifier);
}

EAnimNextExportAccessSpecifier FVariablesOutlinerEntryItem::GetAccessSpecifier() const
{
	IAnimNextRigVMExportInterface* Export = Cast<IAnimNextRigVMExportInterface>(WeakEntry.Get());
	if(Export == nullptr)
	{
		return EAnimNextExportAccessSpecifier::Private;
	}

	FScopedTransaction Transaction(LOCTEXT("SetAccessSpecifierTransaction", "Set Access Specifier"));
	return Export->GetExportAccessSpecifier();
}

bool FVariablesOutlinerEntryItem::CanSetAccessSpecifier() const
{
	if (UAnimNextVariableEntry* Entry = WeakEntry.Get())
	{
		if (UAnimNextRigVMAsset* OuterAsset = Entry->GetTypedOuter<UAnimNextRigVMAsset>())
		{
			// Disable toggling public/private for pure UAnimNextSharedVariables objects				
			return ExactCast<UAnimNextSharedVariables>(OuterAsset) == nullptr;	
		}
	}

	return false;
}

FStringView FVariablesOutlinerEntryItem::GetCategoryPath() const
{
	if (UAnimNextVariableEntry* Entry = WeakEntry.Get())
	{
		return Entry->GetVariableCategory();
	}
	
	return FStringView();
}

bool FVariablesOutlinerEntryItem::IsReadOnly() const
{
	return !PropertyPath.IsPathToFieldEmpty() || WeakEntry.Get() == nullptr;
}
}

#undef LOCTEXT_NAMESPACE // "VariablesOutlinerTreeItem"