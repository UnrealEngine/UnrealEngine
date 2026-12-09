// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetProcessors/NiagaraScriptAssetProcessor.h"

#include "AssetProcessors/AssetProcessorUtils.h"
#include "AssetRegistry/AssetData.h"
#include "Dom/JsonObject.h"
#include "NiagaraScript.h"

namespace UE::SemanticSearch::Private
{

UClass& FNiagaraScriptProcessor::GetSupportedClass() const
{
	return *UNiagaraScript::StaticClass();
}

bool FNiagaraScriptProcessor::SupportDerivedClasses() const
{
	// All script usages (module, dynamic-input, function) are the one UNiagaraScript class
	// distinguished by a Usage tag, not subclasses, so the exact-class match already covers them.
	return false;
}

TSharedPtr<FJsonObject> FNiagaraScriptProcessor::GetMetadata(const TSharedRef<const FAssetData>& InAsset) const
{
	TSharedPtr<FJsonObject> Metadata = MakeShared<FJsonObject>();

	SetMetadata(Metadata, InAsset, FName(TEXT("Usage")),              TEXTVIEW("Usage"));
	SetMetadata(Metadata, InAsset, FName(TEXT("ModuleUsageBitmask")), TEXTVIEW("ModuleUsageBitmask"));
	SetMetadata(Metadata, InAsset, FName(TEXT("LibraryVisibility")),  TEXTVIEW("LibraryVisibility"));
	SetMetadata(Metadata, InAsset, FName(TEXT("bDeprecated")),        TEXTVIEW("Deprecated"));
	SetMetadata(Metadata, InAsset, FName(TEXT("bSuggested")),         TEXTVIEW("Suggested"));

	// Searchable free text. Emitted only when present (SetMetadata skips absent tags).
	SetMetadata(Metadata, InAsset, FName(TEXT("Description")), TEXTVIEW("Description"));
	SetMetadata(Metadata, InAsset, FName(TEXT("Keywords")),    TEXTVIEW("Keywords"));
	SetMetadata(Metadata, InAsset, FName(TEXT("Category")),    TEXTVIEW("Category"));

	return Metadata;
}

void FNiagaraScriptProcessor::GenerateCaptionRequest(
	const TSharedRef<const FAssetData>& InAsset,
	bool bUseSlowPath,
	DerivedData::FRequestOwner& RequestOwner,
	FOnRequestComplete OnRequestComplete) const
{
	CompleteMetadataCaptionRequest(InAsset, GetMetadata(InAsset), MoveTemp(OnRequestComplete));
	
	//TODO: Experiment with media content including parsed graph json.
}

}
