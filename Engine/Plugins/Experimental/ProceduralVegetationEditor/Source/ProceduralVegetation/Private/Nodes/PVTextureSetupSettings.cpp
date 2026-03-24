// Copyright Epic Games, Inc. All Rights Reserved.
 
#include "Nodes/PVTextureSetupSettings.h"
#include "DataTypes/PVGrowthData.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/Texture2D.h"
#include "Engine/Texture.h"
#include "Implementations/PVTextureSetup.h"

class UTexture2D;

UPVTextureSetupSettings::UPVTextureSetupSettings()
{
	TextureSetupParams.BakeTextureFolder.Path = "/Game/ProceduralVegetation";
}

#if WITH_EDITOR
void UPVTextureSetupSettings::PostEditChangeChainProperty(struct FPropertyChangedChainEvent& PropertyChangedEvent)
{
	Super::PostEditChangeChainProperty(PropertyChangedEvent);
	
	if (!ensure(PropertyChangedEvent.PropertyChain.GetActiveNode()))
	{
		return;
	}
	
	auto Node = (PropertyChangedEvent.PropertyChain.GetActiveNode()->GetPrevNode());
	
	if (Node && Node->GetValue()->GetName() == GET_MEMBER_NAME_CHECKED(FPVTextureChannelParams, TextureFilePath))
	{
		int GenerationIndex = PropertyChangedEvent.GetArrayIndex(GET_MEMBER_NAME_CHECKED(FPVTextureSetupParams, Generations).ToString());
		int ChannelIndex = PropertyChangedEvent.GetArrayIndex(GET_MEMBER_NAME_CHECKED(FPVTextureGenerationParams, Channels).ToString());

		TextureSetupParams.LoadGenerationChannelTexture(GenerationIndex, ChannelIndex);
	}

	if (PropertyChangedEvent.ChangeType == EPropertyChangeType::ValueSet)
	{
		FPVTextureSetupImplementation::CreateTrimSheetTexture(TextureSetupParams, TextureSetupInfo);
		bTexturesBaked = false;
		BakingErrors.Empty();
	}
}

void UPVTextureSetupSettings::PostLoad()
{
	Super::PostLoad();

	int GenerationIndex = 0;
	for (auto Generation : TextureSetupParams.Generations)
	{
		int ChannelIndex = 0;
		for (auto Channel : Generation.Channels)
		{
			TextureSetupParams.LoadGenerationChannelTexture(GenerationIndex, ChannelIndex);
			ChannelIndex++;
		}
		GenerationIndex++;
	}

	FPVTextureSetupImplementation::CreateTrimSheetTexture(TextureSetupParams, TextureSetupInfo);
}

void UPVTextureSetupSettings::PostEditUndo()
{
	Super::PostEditUndo();
	FPVTextureSetupImplementation::CreateTrimSheetTexture(TextureSetupParams, TextureSetupInfo);
}

#endif

TArray<FPCGPinProperties> UPVTextureSetupSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}
 
FPCGElementPtr UPVTextureSetupSettings::CreateElement() const
{
	return MakeShared<FPVTextureSetupElement>();
}
 
FPCGDataTypeIdentifier UPVTextureSetupSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoTextureSetup::AsId() };
}

void UPVTextureSetupSettings::BakeTextures()
{
#if WITH_EDITOR
	BakingErrors.Empty();
	for (auto& Channel : TextureSetupInfo.Channels)
	{
		FString Error;
		if (UTexture* ConvertedTexture = Cast<UTexture>(FPVTextureSetupImplementation::ConvertRenderTargetToTexture2D(Cast<UTextureRenderTarget2D>(Channel.Value),
				TextureSetupParams.BakeTextureFolder.Path, Error)))
		{
			Channel.Value = ConvertedTexture;
		}

		if (!Error.IsEmpty())
		{
			Error = Error.Replace(TEXT("Export Path"), TEXT("Bake Path"));
			BakingErrors += Error + "\n";
		}
	}
	
	if (BakingErrors.IsEmpty())
	{
		FPVTextureSetupImplementation::SetupMaterial(TextureSetupParams.Material, TextureSetupInfo);
		bTexturesBaked = true;
	}
#else
	UE_LOG(LogTemp, Display, TEXT("Baking Textures is not supported"));
#endif
}

bool FPVTextureSetupElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVImporterElement::Execute);
 
	check(InContext);
 
	const UPVTextureSetupSettings* Settings = InContext->GetInputSettings<UPVTextureSetupSettings>();
	check(Settings);
	
	UPVTextureSetupData* OutTextureSetupData = FPCGContext::NewObject_AnyThread<UPVTextureSetupData>(InContext);
	
	OutTextureSetupData->TextureSetupInfo = Settings->TextureSetupInfo;
	InContext->OutputData.TaggedData.Emplace(OutTextureSetupData);

	int GenerationIndex = 0;
	for (auto Generation : Settings->TextureSetupParams.Generations)
	{
		if (!Generation.IsWidthRatioSame())
		{
			PCGLog::LogWarningOnGraph(FText::FromString(FString::Printf(TEXT("Generations %i dose not have the same width to height ratio for all channels. "
																	"\nMake sure all channels in a generation have same width height ratio"), GenerationIndex)), InContext);
		}
		GenerationIndex++;
	}
	
	if (Settings->TextureSetupInfo.IsOverflowing())
	{
		PCGLog::LogWarningOnGraph(FText::FromString(TEXT("Generations are not fitting in the texture, consider scaling down the XScale values in generation settings.")), InContext);
	}

	if (!Settings->BakingErrors.IsEmpty())
	{
		PCGLog::LogWarningOnGraph(FText::FromString(FString::Printf(TEXT("Texture Baking errors, %s"), *Settings->BakingErrors)), InContext);
	}
	
	return true;
}
