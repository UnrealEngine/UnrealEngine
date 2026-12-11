// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "DetailsViewCategoryHiderCustomization.h"

#include "DetailLayoutBuilder.h"

TSharedRef<IDetailCustomization> FDetailsViewCategoryHiderCustomization::MakeInstance(TArray<FName>&& InCategoriesToHide)
{
	return MakeShared<FDetailsViewCategoryHiderCustomization>(FPrivateToken{}, MoveTemp(InCategoriesToHide));
}

TSharedRef<IDetailCustomization> FDetailsViewCategoryHiderCustomization::MakeInstance(const TArrayView<FName>& InCategoriesToHide)
{
	return MakeShared<FDetailsViewCategoryHiderCustomization>(FPrivateToken{}, InCategoriesToHide);
}

FDetailsViewCategoryHiderCustomization::FDetailsViewCategoryHiderCustomization(FPrivateToken, TArray<FName>&& InCategoriesToHide)
	: CategoriesToHide(MoveTemp(InCategoriesToHide))
{
}

FDetailsViewCategoryHiderCustomization::FDetailsViewCategoryHiderCustomization(FPrivateToken, const TArrayView<FName>& InCategoriesToHide)
	: CategoriesToHide(InCategoriesToHide)
{
}

void FDetailsViewCategoryHiderCustomization::CustomizeDetails(class IDetailLayoutBuilder& DetailLayoutBuilder)
{
	for (const FName& CategoryName : CategoriesToHide)
	{
		DetailLayoutBuilder.HideCategory(CategoryName);
	}
}
