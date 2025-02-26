// Copyright Epic Games, Inc. All Rights Reserved.
#include "InterchangeTestPlanPipelineSettingsLayout.h"
#include "InterchangeTestPlanPipelineSettings.h"
#include "InterchangeImportTestStepBase.h"
#include "InterchangeImportTestStepImport.h"
#include "InterchangePipelineBase.h"

#include "DetailWidgetRow.h"
#include "DetailLayoutBuilder.h"
#include "Dialogs/Dialogs.h"
#include "Editor.h"
#include "HAL/IConsoleManager.h"
#include "IDetailChildrenBuilder.h"
#include "IPropertyUtilities.h"
#include "Misc/ConfigCacheIni.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"

#define LOCTEXT_NAMESPACE "InterchangeTestPipelineSettings"

static bool GInterchangeTestPlanCanEditCustomPipelines = false;
static FAutoConsoleVariableRef CCvarInterchangeDefaultShowEssentialsView(
	TEXT("Interchange.TestPlan.CanEditCustomPipelines"),
	GInterchangeTestPlanCanEditCustomPipelines,
	TEXT("Can the Pipelines in the Test Plan asset be edited."),
	ECVF_Default);



/////////// FInterchangeTestPlanPipelineSettingsLayout ///////////

TSharedRef<IPropertyTypeCustomization> FInterchangeTestPlanPipelineSettingsLayout::MakeInstance()
{
	return MakeShared<FInterchangeTestPlanPipelineSettingsLayout>();
}

FInterchangeTestPlanPipelineSettingsLayout::FInterchangeTestPlanPipelineSettingsLayout()
{
}

FInterchangeTestPlanPipelineSettingsLayout::~FInterchangeTestPlanPipelineSettingsLayout()
{
	FEditorDelegates::PostUndoRedo.RemoveAll(this);
}

void FInterchangeTestPlanPipelineSettingsLayout::CustomizeHeader(TSharedRef<IPropertyHandle> StructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	FEditorDelegates::PostUndoRedo.AddSP(this, &FInterchangeTestPlanPipelineSettingsLayout::RefreshLayout);

	StructProperty = StructPropertyHandle;
	PropertyUtilities = StructCustomizationUtils.GetPropertyUtilities();

	HeaderRow
	.NameContent()
	[
		StructPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
					.Text_Lambda([this]() 
						{
							return LOCTEXT("PipelineSettingsLayout_EditDefaults", "Edit Pipeline Settings");
						})
					.IsEnabled_Lambda([this]() 
						{
							if (FInterchangeTestPlanPipelineSettings* PipelineData = GetStruct())
							{
								return PipelineData->CanEditPipelineSettings();
							}

							return false;
						})
					.OnClicked(this, &FInterchangeTestPlanPipelineSettingsLayout::EditPipelineSettings)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
					.Text_Lambda([this]()
						{
							return LOCTEXT("PipelineSettingsLayout_Clear", "Clear");
						})
					.OnClicked(this, &FInterchangeTestPlanPipelineSettingsLayout::ClearModifiedPipelineSettings)
			]
	];
}

void FInterchangeTestPlanPipelineSettingsLayout::CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	if (!StructPropertyHandle->IsValidHandle())
	{
		return;
	}

	uint32 NumChildren = 0;
	StructPropertyHandle->GetNumChildren(NumChildren);

	for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ChildIndex++)
	{
		TSharedRef<IPropertyHandle> ChildHandle = StructPropertyHandle->GetChildHandle(ChildIndex).ToSharedRef();
		if (ChildHandle->GetProperty()->GetFName() == GET_MEMBER_NAME_CHECKED(FInterchangeTestPlanPipelineSettings, CustomPipelines))
		{
			// Only show the property in the editor when the CVar is enabled.
			if (GInterchangeTestPlanCanEditCustomPipelines)
			{
				StructBuilder.AddProperty(ChildHandle);
			}
		}
		else 
		{
			StructBuilder.AddProperty(ChildHandle);
		}
	}
}

void FInterchangeTestPlanPipelineSettingsLayout::RefreshLayout()
{
	if (PropertyUtilities.IsValid())
	{
		PropertyUtilities->ForceRefresh();
	}
}

FReply FInterchangeTestPlanPipelineSettingsLayout::EditPipelineSettings()
{
	if (FInterchangeTestPlanPipelineSettings* PipelineSettings = GetStruct())
	{
		if (UInterchangeImportTestStepBase* TestStep = PipelineSettings->ParentTestStep.Get())
		{
			TestStep->EditPipelineSettings();
		}
	}
	return FReply::Handled();
}

FReply FInterchangeTestPlanPipelineSettingsLayout::ClearModifiedPipelineSettings()
{
	if (FInterchangeTestPlanPipelineSettings* PipelineSettings = GetStruct())
	{
		if (UInterchangeImportTestStepBase* TestStep = PipelineSettings->ParentTestStep.Get())
		{
			TestStep->ClearPipelineSettings();
		}
	}
	return FReply::Handled();
}

FInterchangeTestPlanPipelineSettings* FInterchangeTestPlanPipelineSettingsLayout::GetStruct() const
{
	// Get address of the FInterchangeTestPlanPipelineSettings struct being viewed.
	// We only ever expect the property handle to be linked to a single instance.

	void* StructPtr = nullptr;
	StructProperty->GetValueData(StructPtr);
	return static_cast<FInterchangeTestPlanPipelineSettings*>(StructPtr);
}


/////////// FInterchangeTestPlanImportIntoLevelLayout ///////////
TSharedRef<IPropertyTypeCustomization> FInterchangeTestPlanImportIntoLevelLayout::MakeInstance()
{
	return MakeShared<FInterchangeTestPlanImportIntoLevelLayout>();
}

FInterchangeTestPlanImportIntoLevelLayout::FInterchangeTestPlanImportIntoLevelLayout()
{
}

FInterchangeTestPlanImportIntoLevelLayout::~FInterchangeTestPlanImportIntoLevelLayout()
{
	FEditorDelegates::PostUndoRedo.RemoveAll(this);
}

void FInterchangeTestPlanImportIntoLevelLayout::CustomizeHeader(TSharedRef<IPropertyHandle> StructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	FEditorDelegates::PostUndoRedo.AddSP(this, &FInterchangeTestPlanImportIntoLevelLayout::RefreshLayout);

	StructProperty = StructPropertyHandle;
	PropertyUtilities = StructCustomizationUtils.GetPropertyUtilities();

	HeaderRow
		.NameContent()
		[
			StructPropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		[
			SNew(SCheckBox)
			.IsChecked_Lambda([this]()
				{
					if (FInterchangeImportIntoLevelBoolean* MessageBoxBoolean = GetStruct())
					{
						return MessageBoxBoolean->GetValue() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					}
					return ECheckBoxState::Unchecked;
				})
			.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					if (FInterchangeImportIntoLevelBoolean* MessageBoxBoolean = GetStruct())
					{
						const bool bShouldShowMessageBox = MessageBoxBoolean->ShouldValueChangeShowMessageBox.IsBound() && MessageBoxBoolean->ShouldValueChangeShowMessageBox.Execute();
						if (bShouldShowMessageBox)
						{
							FSuppressableWarningDialog::FSetupInfo DialogSetupInfo = FSuppressableWarningDialog::FSetupInfo(
								MessageBoxBoolean->MessageBoxText,
								MessageBoxBoolean->MessageBoxTitle,
								MessageBoxBoolean->MessageBoxShowDialogINISetting);

							DialogSetupInfo.ConfirmText = LOCTEXT("TestPlanMessageBoxBoolean_Confirm", "Yes");
							DialogSetupInfo.CancelText = LOCTEXT("TestPlanMessageBoxBoolean_Cancel", "No");
							DialogSetupInfo.bDefaultToSuppressInTheFuture = false;
							DialogSetupInfo.CheckBoxText = LOCTEXT("TestPlanMessageBoxBoolean_CheckBoxText", "Don't show this dialog again");
							FSuppressableWarningDialog SuppressableWarningDialog(DialogSetupInfo);
							FSuppressableWarningDialog::EResult DialogResult = SuppressableWarningDialog.ShowModal();

							if (DialogResult != FSuppressableWarningDialog::EResult::Cancel)
							{
								MessageBoxBoolean->SetValue(NewState == ECheckBoxState::Checked);
							}
						}
						else 
						{
							MessageBoxBoolean->SetValue(NewState == ECheckBoxState::Checked);
						}
					}
				})
		];
}

void FInterchangeTestPlanImportIntoLevelLayout::CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	if (!StructPropertyHandle->IsValidHandle())
	{
		return;
	}

	uint32 NumChildren = 0;
	StructPropertyHandle->GetNumChildren(NumChildren);

	for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ChildIndex++)
	{
		StructBuilder.AddProperty(StructPropertyHandle->GetChildHandle(ChildIndex).ToSharedRef());
	}
}

void FInterchangeTestPlanImportIntoLevelLayout::RefreshLayout()
{
	if (PropertyUtilities.IsValid())
	{
		PropertyUtilities->ForceRefresh();
	}
}

FInterchangeImportIntoLevelBoolean* FInterchangeTestPlanImportIntoLevelLayout::GetStruct() const
{
	// Get address of the FInterchangeTestPlanImportIntoLevelLayout struct being viewed.
	// We only ever expect the property handle to be linked to a single instance.

	void* StructPtr = nullptr;
	StructProperty->GetValueData(StructPtr);
	return static_cast<FInterchangeImportIntoLevelBoolean*>(StructPtr);
}

#undef LOCTEXT_NAMESPACE 