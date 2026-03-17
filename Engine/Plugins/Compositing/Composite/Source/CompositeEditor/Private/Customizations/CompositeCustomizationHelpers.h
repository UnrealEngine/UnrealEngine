// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Camera/CameraComponent.h"
#include "DetailLayoutBuilder.h"
#include "PropertyCustomizationHelpers.h" // SObjectPropertyEntryBox

namespace CompositeCustomizationHelpers
{

/** Customize a CameraActor soft object property to show an actor picker filtered to actors with a UCameraComponent. */
inline void CustomizeCameraActorProperty(IDetailLayoutBuilder& DetailLayout, TSharedPtr<IPropertyHandle> CameraActorHandle)
{
	if (CameraActorHandle.IsValid() && CameraActorHandle->IsValidHandle())
	{
		DetailLayout.EditDefaultProperty(CameraActorHandle)->CustomWidget()
			.NameContent()
			[
				CameraActorHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MinDesiredWidth(250.f)
			[
				SNew(SObjectPropertyEntryBox)
					.IsEnabled(true)
					.AllowedClass(AActor::StaticClass())
					.AllowClear(true)
					.DisplayBrowse(true)
					.DisplayUseSelected(true)
					.PropertyHandle(CameraActorHandle)
					.OnShouldFilterActor(FOnShouldFilterActor::CreateLambda([](const AActor* InActor)
						{
							// NOTE: For actors in SObjectPropertyEntryBox, filtered means allowed (inverse for assets).
							return InActor && InActor->GetComponentByClass<UCameraComponent>();
						})
					)
			];
	}
}

} // namespace CompositeCustomizationHelpers
