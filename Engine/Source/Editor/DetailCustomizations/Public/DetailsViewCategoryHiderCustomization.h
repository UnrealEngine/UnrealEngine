// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "IDetailCustomization.h"

/** Used to hide categories in a Details View*/
class FDetailsViewCategoryHiderCustomization : public IDetailCustomization
{
private:
	struct FPrivateToken { explicit FPrivateToken() = default; };

public:
	static DETAILCUSTOMIZATIONS_API TSharedRef<IDetailCustomization> MakeInstance(TArray<FName>&& InCategoriesToHide);
	static DETAILCUSTOMIZATIONS_API TSharedRef<IDetailCustomization> MakeInstance(const TArrayView<FName>& InCategoriesToHide);

	explicit FDetailsViewCategoryHiderCustomization(FPrivateToken, TArray<FName>&& InCategoriesToHide);
	explicit FDetailsViewCategoryHiderCustomization(FPrivateToken, const TArrayView<FName>& InCategoriesToHide);

private:
	virtual void CustomizeDetails(class IDetailLayoutBuilder& DetailLayoutBuilder) override;

private:
	TArray<FName> CategoriesToHide;
};
