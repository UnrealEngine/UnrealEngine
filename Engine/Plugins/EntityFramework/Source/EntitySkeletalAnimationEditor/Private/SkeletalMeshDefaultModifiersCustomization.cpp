// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshDefaultModifiersCustomization.h"

#include "SkeletalMeshDefaultModifierStackUserData.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "HAL/IConsoleManager.h"
#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"

#define LOCTEXT_NAMESPACE "SkeletalMeshDefaultModifiersCustomization"

// Single feature switch shared with the digest emission; registered in VerseAssets (VerseSkeletalMeshReflection.cpp), looked up by name here. Null lookup reads as disabled.
static bool IsDefaultModifiersFeatureEnabled()
{
	const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Valkyrie.EnableSkeletalMeshDefaultModifiers"));
	return CVar != nullptr && CVar->GetBool();
}

void FSkeletalMeshDefaultModifiersCustomization::OnCustomizeMeshDetails(IDetailLayoutBuilder& DetailLayout, TWeakObjectPtr<USkeletalMesh> SkeletalMeshWeak)
{
	if (!IsDefaultModifiersFeatureEnabled())
	{
		return;
	}

	USkeletalMesh* Mesh = SkeletalMeshWeak.Get();
	if (Mesh == nullptr)
	{
		return;
	}

	IDetailCategoryBuilder& AnimationCategory = DetailLayout.EditCategory("Animation");

	// Reuse the mesh's user data, or create a transient one that adds itself to the mesh on the first modifier and removes itself on the last (AddToOrRemoveFromMesh).
	USkeletalMeshDefaultModifierStackUserData* UserData = Cast<USkeletalMeshDefaultModifierStackUserData>(
		Mesh->GetAssetUserDataOfClass(USkeletalMeshDefaultModifierStackUserData::StaticClass()));
	if (UserData == nullptr)
	{
		UserData = NewObject<USkeletalMeshDefaultModifierStackUserData>(Mesh, NAME_None, RF_Transactional | RF_Transient);
	}
	UserData->EnsureLiveStack();

	TArray<UObject*> ExternalObjects;
	ExternalObjects.Add(UserData);
	IDetailPropertyRow* Row = AnimationCategory.AddExternalObjectProperty(
		ExternalObjects, GET_MEMBER_NAME_CHECKED(USkeletalMeshDefaultModifierStackUserData, DefaultModifiers));
	if (Row == nullptr)
	{
		return;
	}
	Row->DisplayName(LOCTEXT("DefaultModifiersLabel", "Default Modifiers"));

	// Also drive attach/detach from the surfaced property's change delegates, widget edits on an externally-surfaced object don't reliably reach PostEditChangeChainProperty.
	TWeakObjectPtr<USkeletalMeshDefaultModifierStackUserData> UserDataWeak(UserData);
	if (TSharedPtr<IPropertyHandle> StackHandle = Row->GetPropertyHandle())
	{
		const FSimpleDelegate OnStackChanged = FSimpleDelegate::CreateLambda([UserDataWeak]()
		{
			if (USkeletalMeshDefaultModifierStackUserData* UD = UserDataWeak.Get())
			{
				UD->AddToOrRemoveFromMesh();
			}
		});
		StackHandle->SetOnPropertyValueChanged(OnStackChanged);
		StackHandle->SetOnChildPropertyValueChanged(OnStackChanged);
	}
}

#undef LOCTEXT_NAMESPACE
