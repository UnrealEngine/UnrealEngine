// Copyright Epic Games, Inc. All Rights Reserved.

#include "DMMaterialValueMediaStreamPropertyRowGenerator.h"

#include "Components/DMMaterialComponent.h"
#include "DMEDefs.h"
#include "DMMaterialValueMediaStream.h"
#include "IDynamicMaterialEditorModule.h"
#include "IMediaStreamPlayer.h"
#include "MediaStream.h"
#include "UI/Utils/IDMWidgetLibrary.h"
#include "UObject/Object.h"

const TSharedRef<FDMMaterialValueMediaStreamPropertyRowGenerator>& FDMMaterialValueMediaStreamPropertyRowGenerator::Get()
{
	static TSharedRef<FDMMaterialValueMediaStreamPropertyRowGenerator> Generator = MakeShared<FDMMaterialValueMediaStreamPropertyRowGenerator>();
	return Generator;
}

void FDMMaterialValueMediaStreamPropertyRowGenerator::AddComponentProperties(FDMComponentPropertyRowGeneratorParams& InParams)
{
	if (!IsValid(InParams.Object))
	{
		return;
	}

	if (InParams.ProcessedObjects.Contains(InParams.Object))
	{
		return;
	}

	UDMMaterialValueMediaStream* MediaStreamValue = Cast<UDMMaterialValueMediaStream>(InParams.Object);

	if (!MediaStreamValue)
	{
		return;
	}

	InParams.ProcessedObjects.Add(InParams.Object);

	UMediaStream* MediaStream = MediaStreamValue->GetMediaStream();

	if (!MediaStream)
	{
		return;
	}

	FDMComponentPropertyRowGeneratorParams MediaStreamParams = InParams;
	MediaStreamParams.Object = MediaStream;

	AddSourceProperty(MediaStreamParams);
	AddPlayerProperty(MediaStreamParams);
}

void FDMMaterialValueMediaStreamPropertyRowGenerator::AddSourceProperty(FDMComponentPropertyRowGeneratorParams& InParams)
{
	FDMPropertyHandle& NewHandle = InParams.PropertyRows->Add_GetRef(
		IDMWidgetLibrary::Get().GetPropertyHandle(InParams.CreatePropertyHandleParams(TEXT("Source")))
	);
}

void FDMMaterialValueMediaStreamPropertyRowGenerator::AddPlayerProperty(FDMComponentPropertyRowGeneratorParams& InParams)
{
	UMediaStream* MediaStream = Cast<UMediaStream>(InParams.Object);

	IMediaStreamPlayer* Player = MediaStream->GetPlayer().GetInterface();

	if (!Player || Player->IsReadOnly())
	{
		return;
	}

	const FName VideoPlayerCategory = TEXT("Video Player");

	FDMPropertyHandle& ControlHandle = InParams.PropertyRows->Add_GetRef(
		IDMWidgetLibrary::Get().GetPropertyHandle(InParams.CreatePropertyHandleParams(TEXT("Control")))
	);
	ControlHandle.CategoryOverrideName = VideoPlayerCategory;

	FDMPropertyHandle& TextureHandle = InParams.PropertyRows->Add_GetRef(
		IDMWidgetLibrary::Get().GetPropertyHandle(InParams.CreatePropertyHandleParams(TEXT("MediaTexture")))
	);
	TextureHandle.CategoryOverrideName = VideoPlayerCategory;

	FDMPropertyHandle& TextureConfigHandle = InParams.PropertyRows->Add_GetRef(
		IDMWidgetLibrary::Get().GetPropertyHandle(InParams.CreatePropertyHandleParams(TEXT("TextureConfig")))
	);
	TextureConfigHandle.CategoryOverrideName = VideoPlayerCategory;

	FDMPropertyHandle& PlayerConfigHandle = InParams.PropertyRows->Add_GetRef(
		IDMWidgetLibrary::Get().GetPropertyHandle(InParams.CreatePropertyHandleParams(TEXT("PlayerConfig")))
	);
	PlayerConfigHandle.CategoryOverrideName = VideoPlayerCategory;
}
