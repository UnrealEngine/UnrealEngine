// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetProcessors/NiagaraEmitterAssetProcessor.h"

#include "AssetProcessors/AssetProcessorUtils.h"
#include "AssetRegistry/AssetData.h"
#include "Dom/JsonObject.h"
#include "NiagaraEmitter.h"

namespace UE::SemanticSearch::Private
{

UClass& FNiagaraEmitterProcessor::GetSupportedClass() const
{
	return *UNiagaraEmitter::StaticClass();
}

bool FNiagaraEmitterProcessor::SupportDerivedClasses() const
{
	return false;
}

TSharedPtr<FJsonObject> FNiagaraEmitterProcessor::GetMetadata(const TSharedRef<const FAssetData>& InAsset) const
{
	TSharedPtr<FJsonObject> Metadata = MakeShared<FJsonObject>();

	SetMetadata(Metadata, InAsset, FName(TEXT("LibraryVisibility")), TEXTVIEW("LibraryVisibility"));
	SetMetadata(Metadata, InAsset, FName(TEXT("bIsInheritable")),    TEXTVIEW("Inheritable"));

	// Searchable free text. Emitted only when present (SetMetadata skips absent tags).
	SetMetadata(Metadata, InAsset, FName(TEXT("TemplateAssetDescription")), TEXTVIEW("Description"));
	SetMetadata(Metadata, InAsset, FName(TEXT("Category")),                 TEXTVIEW("Category"));

	return Metadata;
}

void FNiagaraEmitterProcessor::GenerateCaptionRequest(
	const TSharedRef<const FAssetData>& InAsset,
	bool bUseSlowPath,
	DerivedData::FRequestOwner& RequestOwner,
	FOnRequestComplete OnRequestComplete) const
{
	CompleteMetadataCaptionRequest(InAsset, GetMetadata(InAsset), MoveTemp(OnRequestComplete));

	//TODO: Experiment with media content including image/anim of results and potentially a view into emitter details via the FNiagaraExt_EmitterSummary or direct graph json.
}

}
