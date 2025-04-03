// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Async/Future.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "UObject/Object.h"

#include "MetaHumanAssetManager.generated.h"

class UMetaHumanAssetReport;
class FZipArchiveWriter;

/**
 * Options to apply during the import of a MetaHuman Asset Archive
 */
USTRUCT(BlueprintType)
struct METAHUMANSDKEDITOR_API FMetaHumanImportOptions
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="ImportOptions")
	bool bVerbose = false;

	/**
	 * Ignores version information and always replaces files in the project with files in the imported archive
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="ImportOptions")
	bool bForceUpdate = false;
};


/**
 * Describes the types of MetaHuman Assets that can be managed and packaged
 */
UENUM()
enum class EMetaHumanAssetType : uint8
{
	MetaHuman,
	Groom,
	Clothing
};

/**
 * Description of a sub-asset
 */
USTRUCT(BlueprintType)
struct FMetaHumanAssetDetailsEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="AssetDetails")
	FText Name;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="AssetDetails")
	int32 Size = 0;
};

/**
 * Description of a MetaHuman asset including verification status
 */
USTRUCT(BlueprintType)
struct METAHUMANSDKEDITOR_API FMetaHumanAssetDescription
{
	GENERATED_BODY()

	FMetaHumanAssetDescription() = default;
	FMetaHumanAssetDescription(const FAssetData& InAssetData, EMetaHumanAssetType InAssetType, const FName& DisplayName = FName());

	/**
	 * The display name for the Asset. Normally the name of the Root Asset.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="AssetDescription")
	FName Name;

	/**
	 * The FAssetData describing the Root Asset
	 */
	UPROPERTY(SkipSerialization, EditAnywhere, BlueprintReadOnly, Category="AssetDescription")
	FAssetData AssetData;

	/**
	 * A list of all the packages included in the asset
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="AssetDescription")
	TArray<FName> DependentPackages;

	/**
	 * The asset type, i.e. Groom, Clothing, etc.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="AssetDescription")
	EMetaHumanAssetType AssetType = EMetaHumanAssetType::MetaHuman;

	/**
	 * The Bounding box that contains the Asset (Lod 0)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="AssetDescription")
	FBox Bounds;

	/**
	 * The number of triangles in the Asset (Lod 0)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="AssetDescription")
	int32 TriangleCount = 0;

	/**
	 * The number of vertices in the Asset (Lod 0)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="AssetDescription")
	int32 VertexCount = 0;

	/**
	 * The number of unique meshes in the Asset (Lod 0)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="AssetDescription")
	int32 UniqueMeshes = 0;

	/**
	 * The number of textures included in the Asset
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="AssetDescription")
	int32 TextureCount = 0;

	/**
	 * Whether the Asset has square textures
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="AssetDescription")
	bool bHasSquareTextures = false;

	/**
	 * The total size of all assets
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="AssetDescription")
	int32 TotalSize = 0;

	/**
	 * If present, the verification report for this Asset
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Verification")
	TObjectPtr<UMetaHumanAssetReport> VerificationReport;
};

/**
 * A single item in a MetaHuman Archive
 */
USTRUCT(BlueprintType)
struct METAHUMANSDKEDITOR_API FMetaHumanArchiveEntry
{
	GENERATED_BODY()

	/**
	 * The path to this file relative to the root of the archive
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="ArchiveContents")
	FString Path;

	/**
	 * The version of the file in format Major.Minor. If no version is available the version should be 0.0
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="ArchiveContents")
	FString Version;
};

/**
 * Description of the contents of a MetaHuman Archive
 */
USTRUCT(BlueprintType)
struct METAHUMANSDKEDITOR_API FMetaHumanArchiveContents
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="ArchiveContents")
	TArray<FMetaHumanArchiveEntry> Files;
};

/**
 * Manages MetaHuman characters and compatible assets in the project
 */
UCLASS(BlueprintType)
class METAHUMANSDKEDITOR_API UMetaHumanAssetManager : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Finds all assets in the project that ore of the correct type and in the correct location to be packaged
	 *
	 * @param AssetType The type of asset to find
	 * @return The found assets
	 */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman | AssetManager ")
	static TArray<FMetaHumanAssetDescription> FindAssetsForPackaging(EMetaHumanAssetType AssetType);

	/**
	 * Performs some simple tests to see if an asset is of the correct type and in the correct location to be
	 * a Root Asset of the given type of MetaHuman Asset.
	 *
	 * @param RootPackage The Root Package of the asset to be tested
	 * @param AssetType The type of asset to be tested against
	 * @return Whether the asset is a packagable asset of the given type
	 */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman | AssetManager ")
	static bool IsAssetOfType(const FName& RootPackage, EMetaHumanAssetType AssetType);

	/**
	 * Packages up the described MetaHuman Asset (including dependencies) into a zip file
	 *
	 * @param Asset The MetaHuman Asset to be packaged
	 * @param ArchivePath The file to package up to
	 * @return A list of the files contained in the archive
	 */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman | AssetManager ")
	static FMetaHumanArchiveContents CreateArchive(const FMetaHumanAssetDescription& Asset, const FString& ArchivePath);

	/**
	 * Opens a MetaHuman archive file and reads a description of the contents
	 *
	 * @param ArchiveFilePath The file to open
	 * @return A description of the contens of the archive
	 */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman | AssetManager ")
	static FMetaHumanAssetDescription InspectArchive(const FString& ArchiveFilePath);

	/**
	 * Describes all the packages (files) that make up a MetaHuman Asset
	 *
	 * @param Asset The MetaHuman Asset to describe
	 * @return Details of the dependent packages that make up the MetaHuman Asset
	 */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman | AssetManager ")
	static TArray<FMetaHumanAssetDetailsEntry> GetAssetDetails(const FMetaHumanAssetDescription& Asset);

	/**
	 * Updates the stored package dependencies for a MetaHuman Asset
	 *
	 * @param Asset The MetaHuman Asset to update
	 */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman | AssetManager ")
	static FMetaHumanAssetDescription& UpdateAssetDependencies(UPARAM(ref) FMetaHumanAssetDescription& Asset);


	/**
	 * Updates the stored asset details for a MetaHuman Asset
	 *
	 * @param Asset The MetaHuman Asset to update
	 */
	UFUNCTION(BlueprintCallable, Category = " MetaHuman | AssetManager ")
	static FMetaHumanAssetDescription& UpdateAssetDetails(UPARAM(ref) FMetaHumanAssetDescription& Asset);

	/**
	 * Asynchronously imports a MetaHuman Asset in to a project
	 *
	 * @param ArchivePath The file to import
	 * @param ImportOptions Options such as whether to ignore version information
	 * @param Report A report to fill out with the information about the import operation
	 * @return a Future which will complete with the import status when the import is completed
	 */
	static TFuture<bool> ImportArchive(const FString& ArchivePath, const FMetaHumanImportOptions& ImportOptions, UMetaHumanAssetReport* Report);
};
