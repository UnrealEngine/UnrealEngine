// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyInterfaceFieldDragDropOp.h"
#include "PropertyInterfaceDetails.h"

#define LOCTEXT_NAMESPACE "PropertyInterfaceFieldDragDropOp"

namespace UE::PropertyInterface::Private
{

FPropertyInterfaceFieldDragDropOp::FPropertyInterfaceFieldDragDropOp(TWeakPtr<FPropertyInterfaceDetails> InPropertyInterfaceDetails, const FName& InFieldName)
	: PropertyInterfaceDetails(InPropertyInterfaceDetails)
	, FieldName(InFieldName)
{
	MouseCursor = EMouseCursor::GrabHandClosed;
}

void FPropertyInterfaceFieldDragDropOp::Init()
{
	SetValidTarget(false);
	SetupDefaults();
	Construct();
}

void FPropertyInterfaceFieldDragDropOp::SetValidTarget(bool IsValidTarget)
{
	FFormatNamedArguments Args;
	Args.Add(TEXT("VariableName"), FText::FromName(FieldName));

	if (IsValidTarget)
	{
		CurrentHoverText = FText::Format(LOCTEXT("MoveVariableHere", "Move '{VariableName}' Here"), Args);
		CurrentIconBrush = FAppStyle::Get().GetBrush("Graph.ConnectorFeedback.OK");
	}
	else
	{
		CurrentHoverText = FText::Format(LOCTEXT("CannotMoveVariableHere", "Cannot Move '{VariableName}' Here"), Args);
		CurrentIconBrush = FAppStyle::Get().GetBrush("Graph.ConnectorFeedback.Error");
	}
}

const TWeakPtr<FPropertyInterfaceDetails>& FPropertyInterfaceFieldDragDropOp::GetPropertyInterfaceDetails() const
{
	return PropertyInterfaceDetails;
}

const FName& FPropertyInterfaceFieldDragDropOp::GetFieldName() const
{
	return FieldName;
}

}

#undef LOCTEXT_NAMESPACE
