// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanLocalLiveLinkSourceCustomization.h"

#define LOCTEXT_NAMESPACE "MetaHumanLocalLiveLinkSource"



TSharedRef<IDetailCustomization> FMetaHumanLocalLiveLinkSourceCustomization::MakeInstance()
{
	return MakeShared<FMetaHumanLocalLiveLinkSourceCustomization>();
}

void FMetaHumanLocalLiveLinkSourceCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
}

#undef LOCTEXT_NAMESPACE
