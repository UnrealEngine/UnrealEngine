// Copyright Epic Games, Inc. All Rights Reserved.

#include "HoldoutCompositeSettings.h"
#include "HoldoutCompositeSubsystem.h"

#include "Components/PrimitiveComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(HoldoutCompositeSettings)


FHoldoutCompositeSettings::FHoldoutCompositeSettings()
	: bFollowSceneExposure(false)
	, bUpdateSSR(true)
	, bEnableUnlitViewmode(true)
	, bApplyTSRLensDistortion(true)
	, bApplyFXAA(false)
	, CompositePassLocation(EHoldoutCompositePassLocation::AfterTonemap)
	, CompositePassPriority(100 + 1 /* OPENCOLORIO_SCENE_VIEW_EXTENSION_PRIORITY + 1 */)
	, bOverridesViewUserFlags(false)
	, CompositeViewUserFlags(0)
	, bLinearComposite(true)
{ }

UHoldoutCompositePluginSettings::UHoldoutCompositePluginSettings()
	: DisabledPrimitiveClasses(
		{
			FSoftClassPath("/Script/Engine.CapsuleComponent"),
			FSoftClassPath("/Script/Engine.BillboardComponent"),
			FSoftClassPath("/Script/Engine.ArrowComponent"),
			FSoftClassPath("/Script/Engine.DrawFrustumComponent"),
			FSoftClassPath("/Script/Engine.LineBatchComponent")
		}
	)
	, DefaultCompositeSettings()
{ }

FName UHoldoutCompositePluginSettings::GetCategoryName() const
{
	return TEXT("Plugins");
}

#if WITH_EDITOR
FText UHoldoutCompositePluginSettings::GetSectionText() const
{
	return NSLOCTEXT("HoldoutCompositeSettings", "HoldoutCompositeSettingsSection", "Holdout Composite");
}

FName UHoldoutCompositePluginSettings::GetSectionName() const
{
	return TEXT("Holdout Composite");
}
void UHoldoutCompositePluginSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(ThisClass, DefaultCompositeSettings))
	{
		OnDefaultCompositeSettingsChanged.Broadcast();
	}
}
#endif

bool UHoldoutCompositePluginSettings::IsAllowedPrimitiveClass(const UPrimitiveComponent* InPrimitiveComponent) const
{
	for (const FSoftClassPath& ObjectClass : DisabledPrimitiveClasses)
	{
		UClass* TransactionClass = ObjectClass.TryLoadClass<UObject>();
		if (TransactionClass && InPrimitiveComponent->IsA(TransactionClass))
		{
			return false;
		}
	}

	return true;
}
