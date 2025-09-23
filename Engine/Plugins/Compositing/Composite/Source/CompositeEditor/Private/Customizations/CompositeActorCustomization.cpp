// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeActorCustomization.h"

#include "CompositeActor.h"
#include "DetailLayoutBuilder.h"

#define LOCTEXT_NAMESPACE "FCompositeActorCustomization"

TSharedRef<IDetailCustomization> FCompositeActorCustomization::MakeInstance()
{
	return MakeShared<FCompositeActorCustomization>();
}

void FCompositeActorCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	DetailLayout.HideProperty(GET_MEMBER_NAME_CHECKED(ACompositeActor, bIsActive));
}

#undef LOCTEXT_NAMESPACE
