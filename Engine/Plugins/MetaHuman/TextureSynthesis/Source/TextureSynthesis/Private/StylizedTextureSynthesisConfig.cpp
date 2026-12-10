// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StylizedTextureSynthesisConfig.h"

#include "LinearModel.h"
#include "StructUtils/InstancedStruct.h"
#include "TextureModel.h"
#include "TextureSynthesisLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StylizedTextureSynthesisConfig)

const UScriptStruct* UStylizedTextureSynthesisConfig::GetInputsStruct() const
{
	return FStylizedTextureSynthesisInputs::StaticStruct();
}

const UScriptStruct* UStylizedTextureSynthesisConfig::GetOptionsStruct() const
{
	return FStylizedTextureSynthesisOptions::StaticStruct();
}

const UEnum* UStylizedTextureSynthesisConfig::GetOutputsEnum() const
{
	return StaticEnum<EStylizedTextureType>();
}

TArray<FTextureSynthesisOutputInfo> UStylizedTextureSynthesisConfig::GetOutputs(FConstStructView Options) const
{
	const FStylizedTextureSynthesisOptions* StylizedOptions = Options.GetPtr<const FStylizedTextureSynthesisOptions>();
	if (Options.IsValid() && !StylizedOptions)
	{
		// Load refuses such options too, so no output is made with them.
		UE_LOGF(LogTextureSynthesis, Warning, "TS config asset %ls: GetOutputs takes FStylizedTextureSynthesisOptions options, not %ls; no outputs", *GetPathName(),
			*Options.GetScriptStruct()->GetName());
		return {};
	}
	FTextureSynthesisOutputInfo Albedo;
	Albedo.Name = UE::TextureSynthesis::FTextureModel::GetAlbedoOutputName();
	Albedo.Size = GetTextureSize(StylizedOptions ? StylizedOptions->HeadLayout : EStylizedTextureSynthesisHeadLayout::Auto);
	Albedo.Usage = ETextureSynthesisOutputUsage::Color;
	Albedo.Format = ERawImageFormat::BGRA8;
	Albedo.GammaSpace = EGammaSpace::sRGB;
	return {Albedo};
}

TSharedPtr<UE::TextureSynthesis::ITextureSynthesisModel> UStylizedTextureSynthesisConfig::CreateModel() const
{
	return MakeShared<UE::TextureSynthesis::FTextureModel>();
}

FIntPoint UStylizedTextureSynthesisConfig::GetTextureSize(EStylizedTextureSynthesisHeadLayout Layout) const
{
	switch (Layout)
	{
	case EStylizedTextureSynthesisHeadLayout::FNv1:
		return FNv1TextureSize;
	case EStylizedTextureSynthesisHeadLayout::FNv2:
		return FNv2TextureSize;
	default:
		return FIntPoint::ZeroValue;
	}
}

bool UStylizedTextureSynthesisConfig::ValidateModel(const UE::TextureSynthesis::IResourceSource& Source, FString& OutModelVersion, FInstancedStruct& OutModelInfo,
	FString& OutError) const
{
	using namespace UE::TextureSynthesis;
	FModelSourceReport Report;
	if (!FTextureModel::ValidateModelSource(Source, Report, OutError))
	{
		return false;
	}
	if (!FLinearModel::IsSupportedModelVersion(Report.ModelVersion))
	{
		OutError = FString::Printf(TEXT("The model has the version %s; this build reads %s-*."), *Report.ModelVersion, *FLinearModel::GetRequiredModelVersion());
		return false;
	}
	OutModelVersion = Report.ModelVersion;
	FStylizedTextureSynthesisModelInfo Info;
	Info.NumCharacters = Report.NumCharacters;
	Info.Layouts = MoveTemp(Report.Layouts);
	Info.SynthesisSize = Report.SynthesisSize;
	Info.FNv1TextureSize = Report.FNv1TextureSize;
	Info.FNv2TextureSize = Report.FNv2TextureSize;
	OutModelInfo.InitializeAs<FStylizedTextureSynthesisModelInfo>(MoveTemp(Info));
	return true;
}

void UStylizedTextureSynthesisConfig::SetModelInfo(FConstStructView InModelInfo)
{
	const FStylizedTextureSynthesisModelInfo* Info = InModelInfo.GetPtr<const FStylizedTextureSynthesisModelInfo>();
	const FStylizedTextureSynthesisModelInfo Cleared;
	const FStylizedTextureSynthesisModelInfo& Applied = Info ? *Info : Cleared;
	NumCharacters = Applied.NumCharacters;
	Layouts = Applied.Layouts;
	SynthesisSize = Applied.SynthesisSize;
	FNv1TextureSize = Applied.FNv1TextureSize;
	FNv2TextureSize = Applied.FNv2TextureSize;
}
