// Copyright Epic Games, Inc. All Rights Reserved.

#include "HoldoutCompositeSettings.h"
#include "HoldoutCompositeSubsystem.h"

#include "Components/PrimitiveComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(HoldoutCompositeSettings)

bool UE::HoldoutComposite::Private::GRegisterPrimitivesOnTick = true;
static FAutoConsoleVariableRef CVarRefreshPrimitivesOnTick(
	TEXT("HoldoutComposite.RefreshPrimitivesOnTick"),
	UE::HoldoutComposite::Private::GRegisterPrimitivesOnTick,
	TEXT("Refresh primitive registration on every tick. Enabled by default for use cases such as dynamic text 3D.\n")
	TEXT("Read-only and to be set in a config file (requires restart)."),
	ECVF_ReadOnly);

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
	else if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(ThisClass, DisabledPrimitiveClasses))
	{
		CacheDisabledClasses();
	}
}
#endif

void UHoldoutCompositePluginSettings::PostInitProperties()
{
	Super::PostInitProperties();

	CacheDisabledClasses();
}

bool UHoldoutCompositePluginSettings::IsAllowedPrimitiveClass(const UPrimitiveComponent* InPrimitiveComponent) const
{
	for (const UClass* ObjectClass : CachedDisabledPrimitiveClasses)
	{
		if (InPrimitiveComponent->IsA(ObjectClass))
		{
			return false;
		}
	}

	return true;
}

void UHoldoutCompositePluginSettings::CacheDisabledClasses()
{
	CachedDisabledPrimitiveClasses.Reset(0);

	for (const FSoftClassPath& ObjectClass : DisabledPrimitiveClasses)
	{
		if (const UClass* DisabledClass = ObjectClass.TryLoadClass<UObject>())
		{
			CachedDisabledPrimitiveClasses.Add(DisabledClass);
		}
	}
}
