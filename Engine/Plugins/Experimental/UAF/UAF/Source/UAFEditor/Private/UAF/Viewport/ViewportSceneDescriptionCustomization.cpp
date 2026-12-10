// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/Viewport/ViewportSceneDescriptionCustomization.h"

#include "DetailLayoutBuilder.h"
#include "Engine/PreviewMeshCollection.h"
#include "Engine/SkeletalMesh.h"
#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"
#include "Settings/UAFEditorProjectSettings.h"
#include "UAF/Viewport/ViewportSceneDescription.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"

namespace UE::UAF::Editor
{

namespace Private
{

// The class default of a mesh property is None, so the stock reset would clear a mesh that came from the project defaults
template <typename ObjectType>
void OverrideResetToProjectDefault(IDetailLayoutBuilder& DetailBuilder, const FName PropertyName, TSoftObjectPtr<ObjectType> UUAFEditorProjectSettings::* ProjectDefault)
{
	const TSharedRef<IPropertyHandle> PropertyHandle = DetailBuilder.GetProperty(PropertyName, UUAFViewportSceneDescription::StaticClass());
	IDetailPropertyRow* PropertyRow = DetailBuilder.EditDefaultProperty(PropertyHandle);
	if (PropertyRow == nullptr)
	{
		return;
	}

	const UUAFEditorProjectSettings* ProjectSettings = GetDefault<UUAFEditorProjectSettings>();

	const FIsResetToDefaultVisible IsResetVisible = FIsResetToDefaultVisible::CreateLambda([ProjectSettings, ProjectDefault](TSharedPtr<IPropertyHandle> InPropertyHandle)
	{
		UObject* CurrentValue = nullptr;
		return InPropertyHandle->GetValue(CurrentValue) == FPropertyAccess::Success && FSoftObjectPath(CurrentValue) != (ProjectSettings->*ProjectDefault).ToSoftObjectPath();
	});

	const FResetToDefaultHandler OnReset = FResetToDefaultHandler::CreateLambda([ProjectSettings, ProjectDefault](TSharedPtr<IPropertyHandle> InPropertyHandle)
	{
		UObject* DefaultValue = (ProjectSettings->*ProjectDefault).LoadSynchronous();
		InPropertyHandle->SetValue(DefaultValue);
	});

	PropertyRow->OverrideResetToDefault(FResetToDefaultOverride::Create(IsResetVisible, OnReset));
}

}

TSharedRef<IDetailCustomization> FViewportSceneDescriptionCustomization::MakeInstance()
{
	return MakeShared<FViewportSceneDescriptionCustomization>();
}

void FViewportSceneDescriptionCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	Private::OverrideResetToProjectDefault(DetailBuilder, GET_MEMBER_NAME_CHECKED(UUAFViewportSceneDescription, SkeletalMesh), &UUAFEditorProjectSettings::DefaultPreviewMesh);
	Private::OverrideResetToProjectDefault(DetailBuilder, GET_MEMBER_NAME_CHECKED(UUAFViewportSceneDescription, AdditionalMeshes), &UUAFEditorProjectSettings::DefaultAdditionalPreviewMeshes);
}

}
