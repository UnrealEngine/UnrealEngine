// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetProcessors/NiagaraSystemAssetProcessor.h"

#include "AssetProcessors/AssetProcessorUtils.h"
#include "AssetRegistry/AssetData.h"
#include "Dom/JsonObject.h"
#include "NiagaraSystem.h"

namespace UE::SemanticSearch::Private
{

UClass& FNiagaraSystemProcessor::GetSupportedClass() const
{
	return *UNiagaraSystem::StaticClass();
}

bool FNiagaraSystemProcessor::SupportDerivedClasses() const
{
	return false;
}

TSharedPtr<FJsonObject> FNiagaraSystemProcessor::GetMetadata(const TSharedRef<const FAssetData>& InAsset) const
{
	TSharedPtr<FJsonObject> Metadata = MakeShared<FJsonObject>();

	// Perf/structural tags emitted by UNiagaraSystem::GetAssetRegistryTags. Quality-level emitter
	// counts (<QualityLevel>Emitters) are project-variable in name and not enumerated here.
	SetMetadata(Metadata, InAsset, FName(TEXT("LibraryVisibility")),               TEXTVIEW("LibraryVisibility"));
	SetMetadata(Metadata, InAsset, FName(TEXT("HasGPUEmitter")),                   TEXTVIEW("HasGPUEmitter"));
	SetMetadata(Metadata, InAsset, FName(TEXT("NumEmitters")),                     TEXTVIEW("NumEmitters"));
	SetMetadata(Metadata, InAsset, FName(TEXT("ActiveEmitters")),                  TEXTVIEW("ActiveEmitters"));
	SetMetadata(Metadata, InAsset, FName(TEXT("ActiveRenderers")),                 TEXTVIEW("ActiveRenderers"));
	SetMetadata(Metadata, InAsset, FName(TEXT("ActiveStatelessEmitters")),         TEXTVIEW("ActiveStatelessEmitters"));
	SetMetadata(Metadata, InAsset, FName(TEXT("ActiveDIs")),                       TEXTVIEW("ActiveDIs"));
	SetMetadata(Metadata, InAsset, FName(TEXT("EffectType")),                      TEXTVIEW("EffectType"));
	SetMetadata(Metadata, InAsset, FName(TEXT("WarmupTime")),                      TEXTVIEW("WarmupTime"));
	SetMetadata(Metadata, InAsset, FName(TEXT("FixedBoundsSize")),                 TEXTVIEW("FixedBoundsSize"));
	SetMetadata(Metadata, InAsset, FName(TEXT("GPUSimsMissingFixedBounds")),       TEXTVIEW("GPUSimsMissingFixedBounds"));
	SetMetadata(Metadata, InAsset, FName(TEXT("HasOverrideScalabilityForSystem")), TEXTVIEW("HasOverrideScalabilityForSystem"));
	SetMetadata(Metadata, InAsset, FName(TEXT("HasDIsWithPostSimulateTick")),      TEXTVIEW("HasDIsWithPostSimulateTick"));
	SetMetadata(Metadata, InAsset, FName(TEXT("NeedsSortedSignificanceCull")),     TEXTVIEW("NeedsSortedSignificanceCull"));

	// Searchable free text. Emitted only when present (SetMetadata skips absent tags).
	SetMetadata(Metadata, InAsset, FName(TEXT("TemplateAssetDescription")), TEXTVIEW("Description"));
	SetMetadata(Metadata, InAsset, FName(TEXT("Category")),                 TEXTVIEW("Category"));
	
	//TODO: Experiment with media content including image/anim of results and potentially a view into system details via the FNiagaraExt_SystemSummary or direct graph json.

	return Metadata;
}

void FNiagaraSystemProcessor::GenerateCaptionRequest(
	const TSharedRef<const FAssetData>& InAsset,
	bool bUseSlowPath,
	DerivedData::FRequestOwner& RequestOwner,
	FOnRequestComplete OnRequestComplete) const
{
	CompleteMetadataCaptionRequest(InAsset, GetMetadata(InAsset), MoveTemp(OnRequestComplete));
}

}
