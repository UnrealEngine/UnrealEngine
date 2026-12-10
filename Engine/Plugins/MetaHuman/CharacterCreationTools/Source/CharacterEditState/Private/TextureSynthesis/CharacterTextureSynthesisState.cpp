// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TextureSynthesis/CharacterTextureSynthesisState.h"

#include "Algo/Find.h"
#include "Algo/IndexOf.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Math/Color.h"
#include "Modules/ModuleManager.h"
#include "Templates/Invoke.h"

namespace UE::CharacterEditState::TextureSynthesisState::Private
{
	IImageWrapperModule& GetImageWrapperModule()
	{
		return FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	}
}

TTuple<FSoftObjectPath, FName, ECharacterTextureOrigin> FCharacterTextureEntry::GetKey() const
{
	return MakeTuple(Model, Output, Origin);
}

TOptional<FImage> FCharacterTextureEntry::DecodeImage() const
{
	using namespace UE::CharacterEditState::TextureSynthesisState::Private;

	FImage Image;
	if (PngData.IsEmpty() || !GetImageWrapperModule().DecompressImage(PngData.GetData(), PngData.Num(), Image))
	{
		return {};
	}

	// PNG holds no gamma and only integer formats, so bring the image back to what was stored.
	Image.GammaSpace = static_cast<EGammaSpace>(Info.GammaSpace);
	const ERawImageFormat::Type StoredFormat = static_cast<ERawImageFormat::Type>(Info.Format);
	if (StoredFormat < ERawImageFormat::MAX && StoredFormat != Image.Format)
	{
		Image.ChangeFormat(StoredFormat, Image.GammaSpace);
	}
	return MoveTemp(Image);
}

const FCharacterTextureEntry* FCharacterTextureSynthesisState::Find(const FSoftObjectPath& InModel, FName InOutput, ECharacterTextureOrigin InOrigin) const
{
	return Algo::FindBy(Textures, MakeTuple(InModel, InOutput, InOrigin), UE_PROJECTION_MEMBER(FCharacterTextureEntry, GetKey));
}

const FCharacterTextureEntry* FCharacterTextureSynthesisState::FindBest(const FSoftObjectPath& InModel, FName InOutput) const
{
	const FCharacterTextureEntry* HighResolution = Find(InModel, InOutput, ECharacterTextureOrigin::HighResolution);
	return HighResolution ? HighResolution : Find(InModel, InOutput, ECharacterTextureOrigin::Synthesized);
}

bool FCharacterTextureSynthesisState::Store(
	const FSoftObjectPath& InModel,
	FName InOutput,
	ECharacterTextureOrigin InOrigin,
	FImageView InImage,
	FStringView InSourceKey,
	FStringView InModelVersion,
	FConstStructView InSourceInputs)
{
	using namespace UE::CharacterEditState::TextureSynthesisState::Private;

	if (InModel.IsNull() || InOutput.IsNone() || InImage.GetNumPixels() <= 0 || InImage.NumSlices != 1)
	{
		return false;
	}

	TArray64<uint8> CompressedData;
	if (!GetImageWrapperModule().CompressImage(CompressedData, EImageFormat::PNG, InImage) || CompressedData.IsEmpty()
		|| CompressedData.Num() > MAX_int32)
	{
		return false;
	}

	FCharacterTextureEntry NewEntry
	{
		.Model = InModel,
		.Output = InOutput,
		.Origin = InOrigin,
		.Info =
		{
			.SizeX = InImage.SizeX,
			.SizeY = InImage.SizeY,
			.Format = static_cast<uint8>(InImage.Format),
			.GammaSpace = static_cast<uint8>(InImage.GammaSpace)
		},
		.PngData = TArray<uint8>(CompressedData.GetData(), static_cast<int32>(CompressedData.Num())),
		.SourceKey = FString(InSourceKey),
		.ModelVersion = FString(InModelVersion)
	};
	if (InSourceInputs.IsValid())
	{
		NewEntry.SourceInputs.InitializeAs(InSourceInputs.GetScriptStruct(), InSourceInputs.GetMemory());
	}

	const int32 ExistingIndex = Algo::IndexOfBy(Textures, MakeTuple(InModel, InOutput, InOrigin), UE_PROJECTION_MEMBER(FCharacterTextureEntry, GetKey));
	if (ExistingIndex == INDEX_NONE)
	{
		Textures.Add(MoveTemp(NewEntry));
	}
	else
	{
		Textures[ExistingIndex] = MoveTemp(NewEntry);
	}
	return true;
}

bool FCharacterTextureSynthesisState::Remove(const FSoftObjectPath& InModel, FName InOutput, ECharacterTextureOrigin InOrigin)
{
	const TTuple<FSoftObjectPath, FName, ECharacterTextureOrigin> Key = MakeTuple(InModel, InOutput, InOrigin);
	const int32 NumRemoved = Textures.RemoveAll([&Key](const FCharacterTextureEntry& Entry)
	{
		return Entry.GetKey() == Key;
	});
	return NumRemoved > 0;
}

int32 FCharacterTextureSynthesisState::RemoveNonSynthesized(const FSoftObjectPath& InModel, FStringView InCurrentSourceKey)
{
	return Textures.RemoveAll([&InModel, InCurrentSourceKey](const FCharacterTextureEntry& Entry)
	{
		return Entry.Model == InModel && Entry.Origin != ECharacterTextureOrigin::Synthesized && (InCurrentSourceKey.IsEmpty() || Entry.SourceKey != InCurrentSourceKey);
	});
}

int64 FCharacterTextureSynthesisState::GetPayloadSize() const
{
	int64 Size = 0;
	for (const FCharacterTextureEntry& Entry : Textures)
	{
		Size += Entry.PngData.Num();
	}
	return Size;
}

bool FCharacterTextureSynthesisState::IsEmpty() const
{
	return Textures.IsEmpty();
}
