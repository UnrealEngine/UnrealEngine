// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneSubAssemblySectionCustomization.h"

#include "CineAssembly.h"
#include "CineAssemblySchema.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "LevelSequence.h"
#include "MovieSceneSubAssemblySection.h"
#include "PropertyCustomizationHelpers.h"

TSharedRef<IDetailCustomization> FSubAssemblySectionDetailCustomization::MakeInstance()
{
	return MakeShared<FSubAssemblySectionDetailCustomization>();
}

void FSubAssemblySectionDetailCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<>> CustomizedObjects;
	DetailBuilder.GetObjectsBeingCustomized(CustomizedObjects);
	if (CustomizedObjects.Num() != 1)
	{
		return;
	}

	UMovieSceneSubAssemblySection* SubAssemblySection = Cast<UMovieSceneSubAssemblySection>(CustomizedObjects[0]);
	if (!SubAssemblySection)
	{
		return;
	}

	IDetailCategoryBuilder& SequenceCategory = DetailBuilder.EditCategory("Sequence");

	// Add the SectionType property to the Sequence Category, but disable it when the Section's Assembly Template is not a valid Sequence.
	// This could mean that the Assembly Template is null, or possibly a Schema. 
	// In either of these cases, it does not make sense for the user to change the SectionType from Template to Reference, because Reference Sections must refer to a valid Sequence.
	TSharedRef<IPropertyHandle> SectionTypePropertyHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UMovieSceneSubAssemblySection, SectionType));
	IDetailPropertyRow& SectionTypePropertyRow = SequenceCategory.AddProperty(SectionTypePropertyHandle);
	SectionTypePropertyRow.IsEnabled(TAttribute<bool>::CreateLambda([SubAssemblySection]()
		{
			UMovieSceneSequence* Sequence = Cast<UMovieSceneSequence>(SubAssemblySection->GetAssemblyTemplate());
			return (SubAssemblySection->SectionType == ESubAssemblySectionType::Reference) || (Sequence != nullptr) ? true : false;
		}));


	// Add the SubSequence property to the Sequence Category, but hide it when the SectionType is Template, because the Assembly Template property will be displayed instead
	TSharedRef<IPropertyHandle> SubSequencePropertyHandle = DetailBuilder.GetProperty(FName(TEXT("SubSequence")), UMovieSceneSubSection::StaticClass());
	IDetailPropertyRow& SubSequencePropertyRow = SequenceCategory.AddProperty(SubSequencePropertyHandle);
	SubSequencePropertyRow.Visibility(TAttribute<EVisibility>::CreateLambda([SubAssemblySection]()
		{ 
			return (SubAssemblySection->SectionType != ESubAssemblySectionType::Template) ? EVisibility::Visible : EVisibility::Collapsed; 
		}));

	// Add the AssemblyTemplate property to the Sequence Category, but hide it when the SectionType is Reference, because the SubSequence property will be displayed instead
	TSharedRef<IPropertyHandle> AssemblyTemplatePropertyHandle = DetailBuilder.GetProperty(UMovieSceneSubAssemblySection::AssemblyTemplatePropertyName);
	IDetailPropertyRow& AssemblyTemplatePropertyRow = SequenceCategory.AddProperty(AssemblyTemplatePropertyHandle);
	AssemblyTemplatePropertyRow.Visibility(TAttribute<EVisibility>::CreateLambda([SubAssemblySection]()
		{
			return (SubAssemblySection->SectionType == ESubAssemblySectionType::Template) ? EVisibility::Visible : EVisibility::Collapsed;
		}));

	// Further customize the AssemblyTemplate property so that the asset picker widget only allows Level Sequences, Cine Assemblies, and Schemas
	AssemblyTemplatePropertyRow.CustomWidget()
		.NameContent()
		[
			AssemblyTemplatePropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		[
			SNew(SObjectPropertyEntryBox)
				.AllowedClass(UObject::StaticClass())
				.ThumbnailPool(DetailBuilder.GetThumbnailPool())
				.AllowCreate(true)
				.OnShouldFilterAsset_Raw(this, &FSubAssemblySectionDetailCustomization::OnShouldFilterAsset)
				.ObjectPath_Lambda([SubAssemblySection]()
					{			
						return (SubAssemblySection->GetAssemblyTemplate()) ? SubAssemblySection->GetAssemblyTemplate()->GetPathName() : TEXT("");
					})
				.OnObjectChanged_Lambda([SubAssemblySection](const FAssetData& InAssetData)
					{
						SubAssemblySection->Modify();
						SubAssemblySection->SetAssemblyTemplate(InAssetData.GetAsset());
					})
		];
}

bool FSubAssemblySectionDetailCustomization::OnShouldFilterAsset(const FAssetData& InAssetData)
{
	// If none of these classes match, filter out the asset
	return (InAssetData.GetClass() != ULevelSequence::StaticClass()) 
		&& (InAssetData.GetClass() != UCineAssembly::StaticClass()) 
		&& (InAssetData.GetClass() != UCineAssemblySchema::StaticClass());
}