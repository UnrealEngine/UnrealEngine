// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyInterfaceFieldDragDropHandler.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "PropertyInterfaceBlueprint.h"
#include "PropertyInterfaceDetails.h"
#include "PropertyInterfaceEditor.h"
#include "PropertyInterfaceFieldDragDropOp.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "PropertyInterfaceFieldDragDropHandler"

namespace UE::PropertyInterface::Private
{

FPropertyInterfaceFieldDragDropHandler::FPropertyInterfaceFieldDragDropHandler(TWeakPtr<FPropertyInterfaceDetails> InPropertyInterfaceDetails, const FName& InFieldName)
	: PropertyInterfaceDetails(InPropertyInterfaceDetails)
	, FieldName(InFieldName)
{
}

TSharedPtr<FDragDropOperation> FPropertyInterfaceFieldDragDropHandler::CreateDragDropOperation() const
{
	TSharedPtr<FPropertyInterfaceFieldDragDropOp> DragOp = MakeShared<FPropertyInterfaceFieldDragDropOp>(PropertyInterfaceDetails, FieldName);
	DragOp->Init();
	return DragOp;
}

TOptional<EItemDropZone> FPropertyInterfaceFieldDragDropHandler::CanAcceptDrop(const FDragDropEvent& DragDropSource, EItemDropZone DropZone) const
{
	const TSharedPtr<FPropertyInterfaceFieldDragDropOp> DragOp = DragDropSource.GetOperationAs<FPropertyInterfaceFieldDragDropOp>();
	if (!DragOp.IsValid())
	{
		return TOptional<EItemDropZone>();
	}

	// Property Interface object must match between drag source and drop target
	const TSharedPtr<FPropertyInterfaceDetails> OtherPropertyInterfaceDetailsSP = DragOp->GetPropertyInterfaceDetails().Pin();
	const TSharedPtr<FPropertyInterfaceDetails> ThisPropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin();
	if (!OtherPropertyInterfaceDetailsSP.IsValid() || !ThisPropertyInterfaceDetailsSP.IsValid() || OtherPropertyInterfaceDetailsSP->GetPropertyInterface() != ThisPropertyInterfaceDetailsSP->GetPropertyInterface())
	{
		DragOp->SetValidTarget(false);
		return TOptional<EItemDropZone>();
	}

	// Property Interface fields must be moved above or below, so don't allow dropping directly onto a row
	const int32 VarIndexToMove = FBlueprintEditorUtils::FindNewVariableIndex(OtherPropertyInterfaceDetailsSP->GetPropertyInterface(), DragOp->GetFieldName());
	const int32 VarIndexTarget = FBlueprintEditorUtils::FindNewVariableIndex(ThisPropertyInterfaceDetailsSP->GetPropertyInterface(), FieldName);

	if (VarIndexTarget == VarIndexToMove || VarIndexTarget == INDEX_NONE || VarIndexToMove == INDEX_NONE)
	{
		DragOp->SetValidTarget(false);
		return TOptional<EItemDropZone>();
	}

	DragOp->SetValidTarget(true);
	return (DropZone == EItemDropZone::BelowItem) ? EItemDropZone::BelowItem : EItemDropZone::AboveItem;
}

bool FPropertyInterfaceFieldDragDropHandler::AcceptDrop(const FDragDropEvent& DragDropSource, EItemDropZone DropZone) const
{
	const TSharedPtr<FPropertyInterfaceFieldDragDropOp> DragOp = DragDropSource.GetOperationAs<FPropertyInterfaceFieldDragDropOp>();
	if (!DragOp.IsValid())
	{
		return false;
	}

	// Property Interface objects must match between drag source and drop target
	const TSharedPtr<FPropertyInterfaceDetails> OtherPropertyInterfaceDetailsSP = DragOp->GetPropertyInterfaceDetails().Pin();
	const TSharedPtr<FPropertyInterfaceDetails> ThisPropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin();
	if (!OtherPropertyInterfaceDetailsSP.IsValid() || !ThisPropertyInterfaceDetailsSP.IsValid() || OtherPropertyInterfaceDetailsSP->GetPropertyInterface() != ThisPropertyInterfaceDetailsSP->GetPropertyInterface())
	{
		return false;
	}
	const FScopedTransaction Transaction(LOCTEXT("ReorderProperties", "Properties reordered"));
	ThisPropertyInterfaceDetailsSP->GetPropertyInterface()->Modify();
	if ((DropZone == EItemDropZone::AboveItem && FBlueprintEditorUtils::MoveVariableBeforeVariable(ThisPropertyInterfaceDetailsSP->GetPropertyInterface(), ThisPropertyInterfaceDetailsSP->GetPropertyInterface()->GetClass(), DragOp->GetFieldName(), FieldName, false))
		|| FBlueprintEditorUtils::MoveVariableAfterVariable(ThisPropertyInterfaceDetailsSP->GetPropertyInterface(), ThisPropertyInterfaceDetailsSP->GetPropertyInterface()->GetClass(), DragOp->GetFieldName(), FieldName, false))
	{
		TSharedPtr<FPropertyInterfaceEditor> Editor = ThisPropertyInterfaceDetailsSP->GetEditor().Pin();
		Editor->Compile();
		return true;
	}
	return false;
}

}

#undef LOCTEXT_NAMESPACE
