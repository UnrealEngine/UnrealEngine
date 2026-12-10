// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/VerseMaterialWithPropertyBundle.h"

#include "Assets/VerseMaterialInstanceDynamic.h"
#include "Assets/VerseMaterialReflection.h"
#include "UObject/UnrealType.h"
#include "VerseString.h"
#include "VerseVM/VVMNames.h"

#include "Assets.material_with_property_bundle.gen.ipp"

void verse::material_with_property_bundle::LinkSharedPropertyBundles()
{
	LinkPropertyBundles(this);
}

void verse::material_with_property_bundle::PostLoad()
{
	Super::PostLoad();

	LinkPropertyBundles(this);
}

void verse::material_with_property_bundle::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);

	LinkPropertyBundles(this);
}

void verse::material_with_property_bundle::OnPropertyChangedFromVerse(verse::string const& PropertyName)
{
	Super::OnPropertyChangedFromVerse(PropertyName);

	const FProperty* Property = GetClass()->FindPropertyByName(Verse::Names::VersePropToUEFName(FString(PropertyName)));
	if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
	{
		if (ObjectProperty->PropertyClass && ObjectProperty->PropertyClass->IsChildOf(replicated_property_bundle::StaticClass()))
		{
			RelinkPropertyBundle(this, *ObjectProperty);
		}
	}
}

void verse::material_with_property_bundle::BeginDestroy()
{
	UnlinkPropertyBundles(this);

	Super::BeginDestroy();
}

void verse::material_with_property_bundle::OnFirstReplicationLinkCreated()
{
	Super::OnFirstReplicationLinkCreated();

	OnOwnerReplicationStarted();
}

void verse::material_with_property_bundle::OnLastReplicationLinkRemoved()
{
	Super::OnLastReplicationLinkRemoved();

	OnOwnerReplicationStopped();
}

void verse::material_with_property_bundle::OnBundlePropertyChanged(TNotNull<const replicated_property_bundle*> Source, const FProperty& Property, const FString& MemberName, const FString& Prefix)
{
	// MID param is "(Field:Class).Member"; the prefix omits the dot.
	const verse::string ParameterName(Prefix + TEXT(".") + MemberName);
	ApplyBundleProperty(ParameterName, Property, Source);
}

void verse::material_with_property_bundle::ApplyBundleProperty(verse::string const& ParameterName, const FProperty& Property, TNotNull<const replicated_property_bundle*> Source)
{
	if (UVerseMaterialInstanceDynamic* DynamicMID = Cast<UVerseMaterialInstanceDynamic>(GetMaterialInterface()); DynamicMID && DynamicMID->IsInitialized())
	{
		verse::MaterialReflection::SetMaterialParametersFromProperty(DynamicMID, &Property, Source, FName(ParameterName));
	}
}
