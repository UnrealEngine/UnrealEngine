// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"
#include "IPropertyTypeCustomization.h"
#include "NiagaraCommon.h"
#include "EdGraph/EdGraphSchema.h"
#include "Layout/Visibility.h"
#include "NiagaraDebuggerCommon.h"

class IDetailCategoryBuilder;
class IDetailLayoutBuilder;
class FDetailWidgetRow;
class IPropertyHandle;
class IPropertyHandleArray;
enum class ECheckBoxState : uint8;
class FNiagaraDebugger;
class UNiagaraEditorConfig;

#if WITH_NIAGARA_DEBUGGER

class FNiagaraDebugHUDVariableCustomization : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance()
	{
		return MakeShared<FNiagaraDebugHUDVariableCustomization>();
	}

	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

	virtual void CustomizeChildren( TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils ) override
	{
	}

	ECheckBoxState IsEnabled() const;
	void SetEnabled(ECheckBoxState NewState);

	FText GetText() const;
	void SetText(const FText& NewText, ETextCommit::Type CommitInfo);
	bool IsTextEditable() const;

	TSharedPtr<IPropertyHandle> EnabledPropertyHandle;
	TSharedPtr<IPropertyHandle> NamePropertyHandle;
};

//////////////////////////////////////////////////////////////////////////

class FNiagaraDebugHUDSettingsDetailsCustomization : public IDetailCustomization
{
public:
	FNiagaraDebugHUDSettingsDetailsCustomization(UNiagaraEditorConfig* InSettings);

	static TSharedRef<IDetailCustomization> MakeInstance(UNiagaraEditorConfig* Settings)
	{
		return MakeShared<FNiagaraDebugHUDSettingsDetailsCustomization>(Settings);
	}

	// Begin IDetailCustomization interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	// End IDetailCustomization interface

private:
	void MakeCustomAssetSearch(IDetailLayoutBuilder& DetailBuilder, IDetailCategoryBuilder& DetailCategory, TSharedRef<IPropertyHandle> PropertyHandle, UClass* ObjRefClass, TFunction<bool& ()> GetEditBool, TFunction<bool ()> GetVisibleBool, bool bShowInlineCheckbox = true);

private:
	TWeakObjectPtr<UNiagaraEditorConfig> WeakSettings = nullptr;
};

//////////////////////////////////////////////////////////////////////////
#endif
