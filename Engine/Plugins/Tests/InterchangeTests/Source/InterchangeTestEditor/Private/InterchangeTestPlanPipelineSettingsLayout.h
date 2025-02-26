// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "IPropertyTypeCustomization.h"

class FDetailWidgetRow;
class IDetailChildrenBuilder;
class IPropertyUtilities;
struct FInterchangeTestPlanPipelineSettings;
struct FInterchangeImportIntoLevelBoolean;
class FReply;

class FInterchangeTestPlanPipelineSettingsLayout : public IPropertyTypeCustomization
{
public:
	/** Makes a new instance of this layout class for a specific detail view requesting it */
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	FInterchangeTestPlanPipelineSettingsLayout();
	virtual ~FInterchangeTestPlanPipelineSettingsLayout();

	// IPropertyTypeCustomization interface
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> StructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;

private:
	void RefreshLayout();

	FReply EditPipelineSettings();
	FReply ClearModifiedPipelineSettings();

private:
	FInterchangeTestPlanPipelineSettings* GetStruct() const;

private:
	TSharedPtr<IPropertyUtilities> PropertyUtilities;
	TSharedPtr<IPropertyHandle> StructProperty;

};

class FInterchangeTestPlanImportIntoLevelLayout : public IPropertyTypeCustomization
{
public:
	/** Makes a new instance of this layout class for a specific detail view requesting it */
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	FInterchangeTestPlanImportIntoLevelLayout();
	virtual ~FInterchangeTestPlanImportIntoLevelLayout();

	// IPropertyTypeCustomization interface
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> StructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;

private:
	void RefreshLayout();
private:
	FInterchangeImportIntoLevelBoolean* GetStruct() const;

private:
	TSharedPtr<IPropertyUtilities> PropertyUtilities;
	TSharedPtr<IPropertyHandle> StructProperty;

};