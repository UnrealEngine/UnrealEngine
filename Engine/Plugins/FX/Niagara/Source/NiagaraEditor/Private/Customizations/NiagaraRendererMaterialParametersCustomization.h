// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Customizations/NiagaraParameterBindingInterfaceCustomization.h"
#include "IPropertyTypeCustomization.h"
#include "NiagaraTypes.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"

class IPropertyHandle;
class IPropertyHandleArray;
class IPropertyUtilities;
class SWidget;
class UNiagaraRendererProperties;
enum class EMaterialParameterType : uint8;
struct FNiagaraRendererMaterialParameter;
struct FNiagaraRendererMaterialParameters;
struct FPropertyChangedEvent;

/** Customization for the renderer material parameter list, adds a menu to add parameters found on the renderer materials. */
class FNiagaraRendererMaterialParametersCustomization : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	virtual ~FNiagaraRendererMaterialParametersCustomization() override;

	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> StructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;

private:
	FNiagaraRendererMaterialParameters* GetMaterialParameters() const;
	TSharedRef<SWidget> OnGetAddMenuContent() const;
	void AddParameter(FName MaterialParameterName, EMaterialParameterType MaterialParameterType) const;
	void AddEmptyParameter() const;
	void EmptyParameters() const;
	void RequestRefresh() const;

	/** Rebuilds the rows when the renderer materials, or the parameters on them, change. */
	void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent);

	TSharedPtr<IPropertyHandle> StructPropertyHandle;
	TSharedPtr<IPropertyHandle> ParametersPropertyHandle;
	TSharedPtr<IPropertyHandleArray> ParametersArrayHandle;
	TSharedPtr<IPropertyUtilities> PropertyUtilities;
	TWeakObjectPtr<UNiagaraRendererProperties> RendererWeakPtr;
	FDelegateHandle ObjectPropertyChangedHandle;
	FDelegateHandle NumParametersChangedHandle;
	uint32 MaterialParametersHash = 0;
};

/** Customization for a single renderer material parameter, a name line selecting the material parameter above the binding or constant. */
class FNiagaraRendererMaterialParameterBindingCustomization : public FNiagaraParameterBindingInterfaceCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> StructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;

protected:
	virtual void BuildHeaderRow(FDetailWidgetRow& HeaderRow, const TSharedRef<SWidget>& ValueContent) override;
	virtual void OnBindingValueChanged() override;

private:
	TSharedRef<SWidget> CreateNameLineContent();
	void OnInsertParameter() const;
	void OnDeleteParameter() const;
	void OnDuplicateParameter() const;
	FNiagaraRendererMaterialParameter* GetMaterialParameter() const;
	UNiagaraRendererProperties* GetRenderer() const;
	const TArray<FNiagaraRendererMaterialParameter>* GetExistingParameters() const;
	bool IsParameterNameInUse(FName MaterialParameterName) const;

	FText GetMaterialParameterNameText() const;
	bool OnVerifyNameChanged(const FText& NewText, FText& OutErrorMessage) const;
	void OnNameCommitted(const FText& NewText, ETextCommit::Type CommitType) const;
	TSharedRef<SWidget> OnGetNameMenuContent() const;

	FText GetParameterTypeText() const;
	FText GetParameterTypeTooltipText() const;
	TSharedRef<SWidget> OnGetParameterTypeMenuContent() const;

	void SetMaterialParameter(FName MaterialParameterName, EMaterialParameterType MaterialParameterType) const;
	void RequestRefresh() const;

	TSharedPtr<IPropertyUtilities> PropertyUtilities;

	/** Material parameter type the entry targets, found from the renderer materials when the row is built. */
	EMaterialParameterType TargetParameterType{};

	/** When the name matches a renderer material parameter its type is dictated by the material. */
	bool bIsKnownMaterialParameter = false;

	/** The constant editor is built for this type, so the row is rebuilt when an edit changes it. */
	FNiagaraTypeDefinition BuiltConstantType;
};
