// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "DNAImporter.generated.h"

class USkeletalMesh;

UCLASS(BlueprintType)
class UDNAImporter : public UObject
{
	GENERATED_BODY()

public:
	
	/** 
	* Importing DNA asset with prompt for choosing a DNA file from disk 
	*/
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "DNAImporter")
	UDNA* ImportDNAWithPrompt(TArray<USkeletalMesh*> SkeletalMeshes);

	/**
	* Importing DNA asset automatically from sent file and SkeletalMesh provided
	*/
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "DNAImporter")
	bool ImportDNAAutomated(const FString FileName, USkeletalMesh* SkeletalMesh);

	/**
	* Creating a DNA Asset from legacy DNA Asset User Data that should exist on Skeletal Mesh
	*/
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "DNAImporter")
	bool ConvertFromLegacyAssetUserData(USkeletalMesh* SkeletalMesh);

	/**
	* Reimporting DNA assets associated with SkeletalMeshes provided
	*/
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "DNAImporter")
	void ReimportDNAs(UDNA* ReimportDNA);

	/**
	* Export DNA asset to choosen folder
	*/
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "DNAImporter")
	void ExportDNA(UDNA* ExportDNA);


private:

	FString PromptForDNAImportFile();
	UDNA* ImportDNA(const FString Filename, USkeletalMesh* SkeletalMesh);

};