// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeDepthMeshComponentCustomization.h"

#include "DetailLayoutBuilder.h"

#define LOCTEXT_NAMESPACE "FCompositeDepthMeshComponentCustomization"

TSharedRef<IDetailCustomization> FCompositeDepthMeshComponentCustomization::MakeInstance()
{
	return MakeShared<FCompositeDepthMeshComponentCustomization>();
}

void FCompositeDepthMeshComponentCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	// Promote "Composite" category
	IDetailCategoryBuilder& CompositeCategory = DetailBuilder.EditCategory("Composite", FText::GetEmpty(), ECategoryPriority::Important);
}

#undef LOCTEXT_NAMESPACE
