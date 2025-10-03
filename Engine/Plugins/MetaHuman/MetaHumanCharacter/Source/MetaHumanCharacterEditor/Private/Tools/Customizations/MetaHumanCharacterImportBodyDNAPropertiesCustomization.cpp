// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/Customizations/MetaHumanCharacterImportBodyDNAPropertiesCustomization.h"
#include "Tools/MetaHumanCharacterEditorBodyConformTool.h"
#include "MetaHumanCharacterEditorStyle.h"

#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "IPropertyUtilities.h"
#include "PropertyHandle.h"
#include "DetailWidgetRow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

TSharedRef<IDetailCustomization> FMetaHumanCharacterImportBodyDNAPropertiesCustomization::MakeInstance()
{
	return MakeShareable(new FMetaHumanCharacterImportBodyDNAPropertiesCustomization);
}

void FMetaHumanCharacterImportBodyDNAPropertiesCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	InDetailBuilder.GetObjectsBeingCustomized(Objects);

	UObject* SelectedObject = Objects.Num() > 0 ? Objects[0].Get() : nullptr;
	if (!SelectedObject || !IsValid(SelectedObject))
	{
		return;
	}

	UMetaHumanCharacterImportBodyDNAProperties* ImportBodyTemplateProperties = Cast<UMetaHumanCharacterImportBodyDNAProperties>(SelectedObject);

	if (!ImportBodyTemplateProperties)
	{
		return;
	}

	TSharedPtr<IPropertyHandle> ImportBodyFromDNAParamsHandle = InDetailBuilder.GetProperty("ImportOptions");
	if (!ImportBodyFromDNAParamsHandle || !ImportBodyFromDNAParamsHandle->IsValidHandle())
	{
		return;
	}
	
	TSharedPtr<IPropertyHandle> ImportWholeRigHandle = ImportBodyFromDNAParamsHandle->GetChildHandle("bImportWholeRig");
	if (!ImportWholeRigHandle || !ImportWholeRigHandle->IsValidHandle())
	{
		return;
	}

	ImportWholeRigHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateLambda([&InDetailBuilder]
	{
		InDetailBuilder.ForceRefreshDetails();
	}));

	int32 SortOrder = 10;
	IDetailCategoryBuilder& FileCategory = InDetailBuilder.EditCategory("File", LOCTEXT("CategoryFile", "File"), ECategoryPriority::Important);
	FileCategory.SetSortOrder(SortOrder);

	auto AddButtonRow = [ImportBodyTemplateProperties](IDetailCategoryBuilder& CategoryToUpdate, const FText& ButtonText, TAttribute<bool>&& IsEnabledAttr, TFunction<void()>&& OnClicked)
		{
			CategoryToUpdate.AddCustomRow(FText::GetEmpty())
			.WholeRowContent()
			[
				SNew(SBorder)
				//.Padding(-4.f)
				.BorderImage(FMetaHumanCharacterEditorStyle::Get().GetBrush("MetaHumanCharacterEditorTools.ActiveToolLabel"))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SBox)
						.HeightOverride(50.f)
						.HAlign(HAlign_Fill)
						.Padding(10.f)
						[
							SNew(SButton)
							.ButtonStyle(FAppStyle::Get(), "FlatButton.Success")
							.ForegroundColor(FLinearColor::White)
							.IsEnabled(MoveTemp(IsEnabledAttr))
							.OnClicked(FOnClicked::CreateWeakLambda(ImportBodyTemplateProperties, [Fun = MoveTemp(OnClicked)]()
								{
									Fun();
									return FReply::Handled();
								}))
							.HAlign(HAlign_Center)
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(ButtonText)
								.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
							]
						]
					]
				]
			];
		};


	// Conform category
	{
		IDetailCategoryBuilder& Category = InDetailBuilder.EditCategory("Conform", LOCTEXT("CategoryConform", "Conform"));
		Category.SetSortOrder(++SortOrder);

		AddButtonRow(
			Category,
			LOCTEXT("ButtonConform", "Conform"),
			TAttribute<bool>::Create(TAttribute<bool>::FGetter::CreateUObject(ImportBodyTemplateProperties, &UMetaHumanCharacterImportBodyDNAProperties::CanConform)),
			[ImportBodyTemplateProperties]()
			{
				ImportBodyTemplateProperties->Conform();
			});
	}

	// Import Mesh category
	{
		IDetailCategoryBuilder& Category = InDetailBuilder.EditCategory("Import Mesh", LOCTEXT("CategoryImportMesh", "Import Mesh"));
		Category.SetSortOrder(++SortOrder);

		AddButtonRow(
			Category,
			LOCTEXT("ButtonImportMesh", "Import Mesh"),
			TAttribute<bool>::Create(TAttribute<bool>::FGetter::CreateUObject(ImportBodyTemplateProperties, &UMetaHumanCharacterImportBodyDNAProperties::CanImportMesh)),
			[ImportBodyTemplateProperties]()
			{
				ImportBodyTemplateProperties->ImportMesh();
			}
		);
	}

	// Import Joints category
	{
		IDetailCategoryBuilder& Category = InDetailBuilder.EditCategory("Import Joints", LOCTEXT("CategoryImportJoints", "Import Joints"));
		Category.SetSortOrder(++SortOrder);

		AddButtonRow(
			Category,
			LOCTEXT("ButtonImportJoints", "Import Joints"),
			TAttribute<bool>::Create(TAttribute<bool>::FGetter::CreateUObject(ImportBodyTemplateProperties, &UMetaHumanCharacterImportBodyDNAProperties::CanImportJoints)),
			[ImportBodyTemplateProperties]()
			{
				ImportBodyTemplateProperties->ImportJoints();
			});
	}

}

#undef LOCTEXT_NAMESPACE
