// Copyright Epic Games, Inc. All Rights Reserved.

#include "DMMaterialValueMediaStreamPropertyRowGenerator.h"

#include "Components/DMMaterialComponent.h"
#include "DMEDefs.h"
#include "DMMaterialValueMediaStream.h"
#include "IMediaStreamPlayer.h"
#include "MediaStream.h"
#include "UI/Utils/IDMWidgetLibrary.h"
#include "UObject/Object.h"

const TSharedRef<FDMMaterialValueMediaStreamPropertyRowGenerator>& FDMMaterialValueMediaStreamPropertyRowGenerator::Get()
{
	static TSharedRef<FDMMaterialValueMediaStreamPropertyRowGenerator> Generator = MakeShared<FDMMaterialValueMediaStreamPropertyRowGenerator>();
	return Generator;
}

void FDMMaterialValueMediaStreamPropertyRowGenerator::AddComponentProperties(const TSharedRef<SDMMaterialComponentEditor>& InComponentEditorWidget, UDMMaterialComponent* InComponent,
	TArray<FDMPropertyHandle>& InOutPropertyRows, TSet<UDMMaterialComponent*>& InOutProcessedObjects)
{
	if (!IsValid(InComponent))
	{
		return;
	}

	if (InOutProcessedObjects.Contains(InComponent))
	{
		return;
	}

	UDMMaterialValueMediaStream* MediaStreamValue = Cast<UDMMaterialValueMediaStream>(InComponent);

	if (!MediaStreamValue)
	{
		return;
	}

	InOutProcessedObjects.Add(InComponent);

	UMediaStream* MediaStream = MediaStreamValue->GetMediaStream();

	if (!MediaStream)
	{
		return;
	}

	AddSourceProperty(InComponentEditorWidget, InOutPropertyRows, MediaStream);
	AddPlayerProperty(InComponentEditorWidget, InOutPropertyRows, MediaStream);
}

void FDMMaterialValueMediaStreamPropertyRowGenerator::AddSourceProperty(const TSharedRef<SDMMaterialComponentEditor>& InComponentEditorWidget, 
	TArray<FDMPropertyHandle>& InOutPropertyRows, UMediaStream* InMediaStream)
{
	FDMPropertyHandle& NewHandle = InOutPropertyRows.Add_GetRef(
		IDMWidgetLibrary::Get().GetPropertyHandle(&*InComponentEditorWidget, InMediaStream, TEXT("Source"))
	);
}

void FDMMaterialValueMediaStreamPropertyRowGenerator::AddPlayerProperty(const TSharedRef<SDMMaterialComponentEditor>& InComponentEditorWidget,
	TArray<FDMPropertyHandle>& InOutPropertyRows, UMediaStream* InMediaStream)
{
	IMediaStreamPlayer* Player = InMediaStream->GetPlayer().GetInterface();

	if (!Player || Player->IsReadOnly())
	{
		return;
	}

	FDMPropertyHandle& ControlHandle = InOutPropertyRows.Add_GetRef(
		IDMWidgetLibrary::Get().GetPropertyHandle(&*InComponentEditorWidget, InMediaStream, TEXT("Control"))
	);
	ControlHandle.CategoryOverrideName = TEXT("Media Stream Player");

	FDMPropertyHandle& TextureHandle = InOutPropertyRows.Add_GetRef(
		IDMWidgetLibrary::Get().GetPropertyHandle(&*InComponentEditorWidget, InMediaStream, TEXT("MediaTexture"))
	);
	TextureHandle.CategoryOverrideName = TEXT("Media Stream Player");

	FDMPropertyHandle& TextureConfigHandle = InOutPropertyRows.Add_GetRef(
		IDMWidgetLibrary::Get().GetPropertyHandle(&*InComponentEditorWidget, InMediaStream, TEXT("TextureConfig"))
	);
	TextureConfigHandle.CategoryOverrideName = TEXT("Media Stream Player");

	FDMPropertyHandle& PlayerConfigHandle = InOutPropertyRows.Add_GetRef(
		IDMWidgetLibrary::Get().GetPropertyHandle(&*InComponentEditorWidget, InMediaStream, TEXT("PlayerConfig"))
	);
	PlayerConfigHandle.CategoryOverrideName = TEXT("Media Stream Player");
}
