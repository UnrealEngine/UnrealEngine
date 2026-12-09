// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "EditorSubsystem.h"
#include "Templates/ValueOrError.h"

#include "AssetReferencingPolicySubsystem.generated.h"

#define UE_API ASSETREFERENCERESTRICTIONS_API

enum class EAssetReferenceFilterRole : uint8;
struct FAssetReferenceFilterContext;
class IAssetReferenceFilter;
struct FAssetData;
struct FDomainDatabase;

enum class EAssetReferenceErrorType
{
	DoesNotExist,
	Illegal
};

struct FAssetReferenceError
{
	bool bTreatErrorAsWarning = false;
	EAssetReferenceErrorType Type;
	FAssetData ReferencedAsset;
	FText Message;
	FText Suffix;
};

/** Subsystem to register the domain-based asset referencing policy restrictions with the editor */
UCLASS(MinimalAPI)
class UAssetReferencingPolicySubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	//~UEditorSubsystem interface
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	//~End of UEditorSubsystem interface

	// Returns whether the given asset's outgoing references are restricted in any way and should be individually validated
	UE_API bool ShouldValidateAssetReferences(const FAssetData& Asset) const;

	// Check the outgoing references of the given asset according to the asset registry and return details of any errors 
	UE_API TValueOrError<void, TArray<FAssetReferenceError>> ValidateAssetReferences(const FAssetData& Asset) const;
	UE_API TValueOrError<void, TArray<FAssetReferenceError>> ValidateAssetReferences(const FAssetData& Asset, const EAssetReferenceFilterRole Role) const;

	UE_API TSharedPtr<FDomainDatabase> GetDomainDB() const;

	// Re-reads UAssetReferencingPolicySettings::EditorOnlyHardReferenceAllowListFile
	UE_API void ReloadEditorOnlyHardReferenceAllowList();

	// Returns the referenced packages exempt from the editor-only hard reference validation of the given referencer, or nullptr if none
	UE_API const TSet<FName>* FindAllowedEditorOnlyHardReferences(const FName ReferencerPackageName) const;

	// Object paths of the external actors deleted by the changes being validated.
	// While set, soft references to these actors are reported and no other actors are checked. Pass an empty set once validation is done.
	UE_API void SetDeletedExternalActorPaths(TSet<FSoftObjectPath>&& InActorPaths);

private:
	UE_API void UpdateDBIfNecessary() const;

	UE_API TSharedPtr<IAssetReferenceFilter> HandleMakeAssetReferenceFilter(const FAssetReferenceFilterContext& Context);

	TSharedPtr<FDomainDatabase> DomainDB;

	TMap<FName, TSet<FName>> EditorOnlyHardReferenceAllowList;

	TSet<FSoftObjectPath> DeletedExternalActorPaths;
};

#undef UE_API
