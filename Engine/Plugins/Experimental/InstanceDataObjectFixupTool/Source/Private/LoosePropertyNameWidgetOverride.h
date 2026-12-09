// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Set.h"
#include "DetailsNameWidgetOverrideCustomization.h"
#include "IDetailCustomization.h"
#include "IDetailCustomNodeBuilder.h"
#include "PropertyPath.h"
#include "Widgets/SWidget.h"

class IDetailCategoryBuilder;
class FLoosePropertyFixupPanel;

class FLoosePropertyNameWidgetOverride : public FDetailsNameWidgetOverrideCustomization
{
public:
	FLoosePropertyNameWidgetOverride(const TSharedRef<FLoosePropertyFixupPanel>& DiffPanel);
	virtual ~FLoosePropertyNameWidgetOverride() override = default;
	virtual TSharedRef<SWidget> CustomizeName(TSharedRef<SWidget> InnerNameContent, FPropertyPath& Path) override;
private:

	int32 GetNameWidgetIndex(FPropertyPath Path) const;
	TSharedRef<SWidget> GeneratePropertyRedirectMenu(FPropertyPath Path) const;

	TSet<FPropertyPath> GetRedirectOptions(const UStruct* Struct, void* Value) const;
	void GetRedirectOptions(const UStruct* Struct, void* Value, const FPropertyPath& Path, TSet<FPropertyPath>& OutPaths) const;
	void GetRedirectOptions(const FProperty* Property, void* Value, const FPropertyPath& Path, TSet<FPropertyPath>& OutPaths) const;

	TWeakPtr<FLoosePropertyFixupPanel> DiffPanel;

	enum ENameWidgetIndex : uint8
	{
		DisplayRegularName = 0,
		DisplayRedirectMenu = 1
	};
};
