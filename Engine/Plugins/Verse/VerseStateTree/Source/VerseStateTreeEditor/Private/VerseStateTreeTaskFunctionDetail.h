// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPropertyTypeCustomization.h"

class IPropertyHandle;
template<typename T>
class SComboBox;
class SWidget;
class UFunction;

namespace UE::VerseStateTree
{
namespace Internal
{
	FString GetFunctionName(TNotNull<const UFunction*> Func);
	FString GetFullFunctionName(TNotNull<const UFunction*> Func);
}

struct FTaskFunction;

class FTaskFunctionTypeCustomization : public IPropertyTypeCustomization
{
public:
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> StructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;

	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

private:
	FText GetSelectedText() const;
	void HandleOptionSelectionChanged(const UFunction* InSelectedOption, ESelectInfo::Type InSelectInfo);
	TSharedRef<SWidget> GenerateOptionWidget(const UFunction* InOption);
	void BuildFunctionList();
	FTaskFunction* GetStruct();

	FText SelectedText;
	TSharedPtr<SComboBox<const UFunction*>> Picker;
	TSharedPtr<IPropertyHandle> StructPropertyHandle;
	TArray<const UFunction*> Functions;
};

}
