// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "AvaMaterialCacheSettings.generated.h"

#define UE_API AVALANCHEMATERIAL_API

class FShaderPipelineType;
class FShaderType;
class FVertexFactoryType;

namespace UE::Ava
{
	struct FResolvedShaderProfile
	{
		TArray<const FVertexFactoryType*> VertexFactoryTypes;
		TArray<const FShaderPipelineType*> PipelineTypes;
		TArray<const FShaderType*> ShaderTypes;
	};
} // UE::Ava

USTRUCT()
struct FAvaShaderCombination
{
	GENERATED_BODY()

	FAvaShaderCombination() = default;

	explicit FAvaShaderCombination(FName InVertexFactorType, TConstArrayView<FName> InPipelineTypes, TConstArrayView<FName> InShaderTypes)
		: VertexFactoryType(InVertexFactorType)
		, PipelineTypes(InPipelineTypes)
		, ShaderTypes(InShaderTypes)
	{
	}

	UPROPERTY(EditAnywhere, Category="Material Cache")
	FName VertexFactoryType;

	UPROPERTY(EditAnywhere, Category="Material Cache")
	TArray<FName> PipelineTypes;

	UPROPERTY(EditAnywhere, Category="Material Cache")
	TArray<FName> ShaderTypes;
};

USTRUCT()
struct FAvaShaderProfile
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Material Cache")
	FName ProfileName;

	UPROPERTY(EditAnywhere, Category="Material Cache")
	bool bEnabled = true;

	UPROPERTY(EditAnywhere, Category="Material Cache", meta=(EditCondition="bEnabled"))
	TArray<FAvaShaderCombination> ShaderCombinations;
};

UCLASS(MinimalAPI, config=Engine, meta=(DisplayName="Material Cache Settings"))
class UAvaMaterialCacheSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UE_API static const FLazyName DefaultRealtimeProfile;
	UE_API static const FLazyName DefaultOfflineProfile;

	UAvaMaterialCacheSettings();

	/** Finds the resolved shader profile for a given profile name */
	const UE::Ava::FResolvedShaderProfile* FindResolvedShaderProfile(FName InProfileName) const;

protected:
	//~ Begin UObject
	virtual void PostInitProperties() override;
	virtual void PostReloadConfig(FProperty* InPropertyThatWasLoaded) override;
	//~ End UObject

private:
	/** Add the built-in shader profiles */
	void RegisterDefaultShaderProfile();

	/** Resolves all the registered shader profiles to its type pointers */
	void ResolveShaderProfiles();

	/** Resolves a single shader profile to its type pointers */
	void ResolveShaderProfile(const FAvaShaderProfile& InShaderProfile, TMap<FName, FHashedName>& InOutHashedNames);

	/** Profile to use in realtime (e.g. when playing levels) */
	UPROPERTY(Config, EditAnywhere, Category="Material Cache")
	FName RealtimeProfile;

	/** Profile to use offline (e.g. when preloading levels) */
	UPROPERTY(Config, EditAnywhere, Category="Material Cache")
	FName OfflineProfile;

	/** Shader profiles that can be saved to disk */
	UPROPERTY(Config, EditAnywhere, Category="Material Cache")
	TArray<FAvaShaderProfile> ShaderProfiles;

	/** The saved shader profiles turned into resolved pointers */
	TMap<FName, UE::Ava::FResolvedShaderProfile> ResolvedShaderProfiles;
};

#undef UE_API
