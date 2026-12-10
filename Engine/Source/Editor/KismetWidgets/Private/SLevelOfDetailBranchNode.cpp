// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SLevelOfDetailBranchNode.h"

#include "CoreTypes.h"
#include "FastUpdate/SlateInvalidationRoot.h"
#include "Layout/Children.h"
#include "Widgets/SNullWidget.h"

struct FGeometry;

/////////////////////////////////////////////////////
// SLevelOfDetailBranchNode

SLATE_IMPLEMENT_WIDGET(SLevelOfDetailBranchNode)
void SLevelOfDetailBranchNode::PrivateRegisterAttributes(FSlateAttributeInitializer& AttributeInitializer)
{
	// Swapping the slot content is a ChildOrder mutation, which cannot run during attribute iteration.
	// Invalidate Prepass and apply the swap in CustomPrepass so it happens during the same frame.
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION(AttributeInitializer, ShowLowDetailAttribute, EInvalidateWidgetReason::Prepass)
		.OnValueChanged(FSlateAttributeDescriptor::FAttributeValueChangedDelegate::CreateLambda([](SWidget& Widget)
		{
			SLevelOfDetailBranchNode& Node = static_cast<SLevelOfDetailBranchNode&>(Widget);

			const bool bIsProcessingAttributeUpdate = Node.GetProxyHandle().IsValid(Node) &&
				Node.GetProxyHandle().GetInvalidationRootHandle().GetInvalidationRoot() &&
				Node.GetProxyHandle().GetInvalidationRootHandle().GetInvalidationRoot()->IsProcessingAttributeUpdate();

			// If we are not currently updating attributes, the ChildOrder swap can happen immediately.
			// Otherwise it is deferred to CustomPrepass, which the Prepass invalidation above schedules this frame.
			if (!bIsProcessingAttributeUpdate)
			{
				Node.RefreshLODSlotContent();
			}
		}));
}

SLevelOfDetailBranchNode::SLevelOfDetailBranchNode()
	: LastCachedValue(INDEX_NONE)
	, ChildSlotLowDetail(SNullWidget::NullWidget)
	, ChildSlotHighDetail(SNullWidget::NullWidget)
	, ShowLowDetailAttribute(*this, false)
{
}

void SLevelOfDetailBranchNode::Construct(const FArguments& InArgs)
{
	SetCanTick(false);
	bHasCustomPrepass = true;

	OnGetActiveDetailSlotContent = InArgs._OnGetActiveDetailSlotContent;
	SetShowLowDetail(InArgs._UseLowDetailSlot);
	ChildSlotLowDetail = InArgs._LowDetail.Widget;
	ChildSlotHighDetail = InArgs._HighDetail.Widget;

	RefreshLODSlotContent();
}

void SLevelOfDetailBranchNode::SetShowLowDetail(TAttribute<bool> InShowLowDetail)
{
	ShowLowDetailAttribute.Assign(*this, MoveTemp(InShowLowDetail));
}

bool SLevelOfDetailBranchNode::CustomPrepass(float LayoutScaleMultiplier)
{
	RefreshLODSlotContent();
	return true;
}

void SLevelOfDetailBranchNode::RefreshLODSlotContent()
{
	const int32 CurrentValue = ShowLowDetailAttribute.Get() ? 1 : 0;
	if (CurrentValue != LastCachedValue)
	{
		LastCachedValue = CurrentValue;

		if (OnGetActiveDetailSlotContent.IsBound())
		{
			ChildSlot
				[
					OnGetActiveDetailSlotContent.Execute((CurrentValue != 0) ? false : true)
				];
		}
		else
		{
			ChildSlot
				[
					(CurrentValue != 0) ? ChildSlotLowDetail : ChildSlotHighDetail
				];
		}
	}
}