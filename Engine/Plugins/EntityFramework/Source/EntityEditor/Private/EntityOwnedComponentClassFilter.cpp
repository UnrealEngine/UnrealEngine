// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityOwnedComponentClassFilter.h"

#include "ClassAccess/ClassAccessValidator.h"
#include "Component.h"
#include "Entity.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Components/AssetComponentHelpers.h"
#include "SceneGraphEditorUtil.h"

#define LOCTEXT_NAMESPACE "EntityOwnedComponentClassFilter"

FEntityOwnedComponentClassFilter::FEntityOwnedComponentClassFilter(const verse::entity* InEntity, FTedsRowHandle InEditingScopeRow) : Entity(InEntity)
{
	using namespace UE::EntityEditor;

	if (Entity)
	{
		AccessValidator = MakeShared<FClassAccessValidator>(FClassAccessValidator::ForEditingScope(InEditingScopeRow, Entity.Get())
			.WithAssetReferenceValidator(FAssetReferenceValidator::ForEntity(Entity.Get())));
	}
}

FEntityOwnedComponentClassFilter::FEntityOwnedComponentClassFilter(const verse::component* InComponentToReplace, FTedsRowHandle InEditingScopeRow)
	: FEntityOwnedComponentClassFilter(InComponentToReplace != nullptr ? static_cast<verse::entity*>(InComponentToReplace->Entity.Get()) : nullptr, InEditingScopeRow)
{
	ComponentToReplace = InComponentToReplace;
}

FEntityOwnedComponentClassFilter::~FEntityOwnedComponentClassFilter() = default;

bool FEntityOwnedComponentClassFilter::IsUnloadedClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const TSharedRef<const IUnloadedBlueprintData> InUnloadedClassData, TSharedRef<FClassViewerFilterFuncs> InFilterFuncs)
{
	return false;
}

bool FEntityOwnedComponentClassFilter::IsClassAllowed(const UClass* InClass, FText* OutOptionalFailureReason)
{
	FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");
	return IsClassAllowedWithReason(FClassViewerInitializationOptions(), InClass, ClassViewerModule.CreateFilterFuncs(), OutOptionalFailureReason);
}

bool FEntityOwnedComponentClassFilter::IsClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass, TSharedRef<FClassViewerFilterFuncs> InFilterFuncs)
{
	return IsClassAllowedWithReason(InInitOptions, InClass, MoveTemp(InFilterFuncs), nullptr);
}

bool FEntityOwnedComponentClassFilter::IsClassAllowedWithReason(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass, TSharedRef<FClassViewerFilterFuncs> InFilterFuncs, FText* OutOptionalFailureReason)
{
	using namespace UE::EntityEditor;

	if (OutOptionalFailureReason != nullptr)
	{
		*OutOptionalFailureReason = FText::GetEmpty();
	}

	if (!Entity || !InClass)
	{
		return true;
	}

	auto FormatFailureReason = [InClass, OutOptionalFailureReason](FTextFormat Fmt, const UClass* ComponentClass = verse::component::StaticClass())
	{
		if (OutOptionalFailureReason != nullptr)
		{
			*OutOptionalFailureReason = FText::FormatNamed(
				Fmt,
				TEXT("ComponentName"), UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(ComponentClass),
				TEXT("ClassName"), UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(InClass));
		}
	};

	const TSubclassOf<verse::component> ComponentClass(const_cast<UClass*>(InClass));
	if (*ComponentClass == nullptr)
	{
		// UClass was not a derived type of component
		FormatFailureReason(LOCTEXT("NotAComponent", "{ClassName} does not derive from {ComponentName}."));
		return false;
	}

	FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");
	const TSharedPtr<IClassViewerFilter>& GlobalClassFilter = ClassViewerModule.GetGlobalClassViewerFilter();
	if (GlobalClassFilter.IsValid() && !GlobalClassFilter->IsClassAllowed(InInitOptions, InClass, InFilterFuncs))
	{
		FormatFailureReason(LOCTEXT("ComponentNotAllowed", "{ComponentName} {ClassName} is not allowed."));
		return false;
	}

	if (FAssetComponentHelpers::IsAssetComponentChildClass(ComponentClass))
	{
		UClass* ComponentBaseClass = FAssetComponentHelpers::GetAssetComponentBaseClass(ComponentClass);
		const verse::component* ComponentByType = Entity->GetComponentByType(ComponentBaseClass);
		// When replacing an asset component, we allow a component of the same type to exist as long as it uses a different asset.
		if (ComponentByType != nullptr && (ComponentByType != ComponentToReplace || ComponentByType->GetClass() == InClass))
		{
			FormatFailureReason(LOCTEXT("ComponentExists", "Entity already has a {ComponentName} of type {ClassName}."), ComponentBaseClass);
			return false;
		}
	}
	else
	{
		// TODO: This will need to account for multiple components of the same type once we add that support.
		if (Entity->GetComponentByType(ComponentClass) != nullptr)
		{
			FormatFailureReason(LOCTEXT("ComponentExists", "Entity already has a {ComponentName} of type {ClassName}."));
			return false;
		}
	}

	// Last, so a component the entity already has is reported as that before an access failure.
	if (AccessValidator.IsValid())
	{
		const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> Access = AccessValidator->GetClassAccess(InClass, EClassAccessVerb::Construct);
		if (Access.HasError() || !Access.GetValue().IsAllowed())
		{
			if (OutOptionalFailureReason != nullptr)
			{
				*OutOptionalFailureReason = AccessValidator->DescribeDenial(Access);
			}
			return false;
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
