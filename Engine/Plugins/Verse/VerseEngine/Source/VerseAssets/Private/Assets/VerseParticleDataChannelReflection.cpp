// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets/VerseParticleDataChannelReflection.h"

#include "Colors/VerseColor.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInterface.h"
#include "SpatialMath/Vector3.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Parser/ReservedSymbols.h"
#include "ISolarisModule.h"
#include "ULangUEUtils.h"
#include "VerseAssetsConfig.h"

#include "NiagaraConstants.h"
#include "NiagaraDataChannel.h"
#include "NiagaraDataChannelAsset.h"
#include "NiagaraModule.h"
#include "NiagaraDataInterfaceArrayInt.h"
#include "NiagaraDataInterfaceArrayFloat.h"

#include "VerseParticleReflectionUtils.h"

#define LOCTEXT_NAMESPACE "VerseParticleDataChannelReflection"

#if WITH_VERSE_COMPILER
namespace verse::ParticleReflection
{
namespace ParticleDataChannelReflectionPrivate
{
bool GEnableReflection = false;
FAutoConsoleVariableRef CVarForceEnableReflection(
	TEXT("Valkyrie.ParticleReflection.DataChannelEnable"),
	GEnableReflection,
	TEXT("Can we reflect data channels?"),
	ECVF_ReadOnly
);
}

FParticleDataChannelReflection::FParticleDataChannelReflection(const FString& AssetTypeName)
	: Verse::AssetReflection::FInstancedAssetImpl(AssetTypeName)
{
	bCanReflectWithoutSceneGraph = FVerseParticleReflectionUtils::ForceEnableReflection();
}

FParticleDataChannelReflection::~FParticleDataChannelReflection()
{
}

bool FParticleDataChannelReflection::CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const
{
	if (ParticleDataChannelReflectionPrivate::GEnableReflection == false)
	{
		return false;
	}

	if (FVerseParticleReflectionUtils::Get() == nullptr)
	{
		return false;
	}

	if (Input.bProjectRequiresInternalAPI)
	{
		return true;
	}

	if (const FVerseAssetConfig* FoundConfig = Input.AssetsConfig.GetAssetConfig(GetAssetTypeName()))
	{
		return FoundConfig->IsAssetAvailableAtUploadedFNVersion(Input.VerseUploadedAtFNVersion);
	}

	return false;
}

void FParticleDataChannelReflection::ReflectInstancedAsset(FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input, const FDefinition& AssetDefinition) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(verse::FParticleDataChannelReflection::ReflectInstancedAsset);

	// Load / find the data channel
	UNiagaraDataChannelAsset* DataChannelAsset = Input.Asset.LoadObjectChecked<UNiagaraDataChannelAsset>(TEXT("NiagaraDataChannelAsset"));
	if (DataChannelAsset == nullptr)
	{
		ensureMsgf(false, TEXT("DataChannelAsset %s was not able to load."), *Input.Asset.Data.GetObjectPathString());
		return;
	}

	UNiagaraDataChannel* DataChannel = DataChannelAsset->Get();
	if (DataChannel == nullptr)
	{
		ensureMsgf(false, TEXT("DataChannel %s is invalid?"), *Input.Asset.Data.GetObjectPathString());
		return;
	}

	const uLang::CUTF8String AssetName = FULangConversionUtils::FNameToULangStr(Input.Asset.Data.AssetName);

	////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	// Code generation
	uLang::CUTF8StringBuilder ClassStringBuilder;

	const uLang::CUTF8String ClassAccessSpecifier = Input.GetAccessSpecifier();

	const FVerseParticleReflectionUtils* ParticleReflectionUtils = FVerseParticleReflectionUtils::Get();
	check(ParticleReflectionUtils);

	{
		// Build Asset
		ClassStringBuilder.AppendFormat(
			"%s%s:particle_data_channel := MakeAsset(particle_data_channel, \"%s\")\n",
			*Input.Indent,
			AssetDefinition.GetNameAndAccessAsString(Input).AsCString(),
			TCHAR_TO_UTF8(*Input.Asset.GetObjectPathString())
		);
		ClassStringBuilder.Append("\n");

		{
			// Convert all the variables to Verse variables
			//-TODO: Error handling for conversion
			TArray<FVerseParticleReflectionUtils::FConvertedVariable> PayloadVariables;
			for (const FNiagaraDataChannelVariable& Variable : DataChannel->GetVariables())
			{
				TOptional<FVerseParticleReflectionUtils::FConvertedVariable> ConvertedVariable = ParticleReflectionUtils->TryConvertVariable(Variable);
				if (ConvertedVariable.IsSet())
				{
					PayloadVariables.Add(ConvertedVariable.GetValue());
				}
			}

			// Make sure we add all relevant dependencies
			ParticleReflectionUtils->AddDependenciesForVariables(PayloadVariables, Output);

			// Build the payload struct (internal)
			ClassStringBuilder.AppendFormat(
				"%s%s_payload<epic_internal> := struct:\n",
				*Input.Indent,
				*AssetName
			);
			uLang::CUTF8StringBuilder PayloadInitializer;
			for (const FVerseParticleReflectionUtils::FConvertedVariable& Variable : PayloadVariables)
			{
				ClassStringBuilder.AppendFormat(
					"%s%s:%s\n",
					*Input.Indent[1],
					*Variable.GetVerseName(),
					*Variable.GetVerseType()
				);
				if (PayloadInitializer.IsFilled())
				{
					PayloadInitializer.Append(", ");
				}
				PayloadInitializer.AppendFormat("%s:=%s", *Variable.GetVerseName(), *Variable.GetVerseName());
			}
			ClassStringBuilder.Append("\n");

			// Build the function to call into native code
			ClassStringBuilder.AppendFormat(
				"%s%s<public>(%s):void =\n",
				*Input.Indent,
				*AssetName,
				*ParticleReflectionUtils->WriteFunctionArgumentsForVariables(PayloadVariables)
			);
			ClassStringBuilder.AppendFormat(
				"%sWriteToDataChannelFromVerseInternal(%s_asset, %s_payload{%s})\n",
				*Input.Indent[1],
				*AssetName,
				*AssetName,
				*PayloadInitializer
			);
			ClassStringBuilder.Append("\n");
		}
	}

	Output.Manifest.Append(ClassStringBuilder);
}

void FParticleDataChannelReflection::QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(verse::FParticleDataChannelReflection::QueryInstancedAsset);

	// Should never get here due to CanAccessInstancedAsset
	if (ParticleDataChannelReflectionPrivate::GEnableReflection == false)
	{
		return;
	}

	// Early out if reflection is not allowed
	if (FVerseParticleReflectionUtils::Get() == nullptr)
	{
		Output.AddMakeAssetFragment(Input);
		return;
	}

	Output.AddFragment(
		{
			{
				.Name = Input.Asset.GetAssetName(ESuffix::Asset),
				.AccessLevel = Input.Asset.GetAccessLevel()
			}
		},
		[this](FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input)
		{
			const FDefinition& AssetDefinition = Input.Definitions[0];
			ReflectInstancedAsset(Output, Input, AssetDefinition);
		}
	);
}

Verse::AssetReflection::ERedirectorType FParticleDataChannelReflection::GetRedirectorType() const
{
	return ERedirectorType::ClassAlias;
}
} //namespace verse::ParticleReflection
#endif //WITH_VERSE_COMPILER

#undef LOCTEXT_NAMESPACE
