// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Mutex.h"
#include "Async/SharedMutex.h"
#include "Engine/DataAsset.h"
#include "ImageCore.h"
#include "Math/IntPoint.h"
#include "Serialization/BulkData.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "Templates/SharedPointer.h"
#include "UObject/PrimaryAssetId.h"

#include <atomic>

#include "TextureSynthesisConfig.generated.h"

#define UE_API TEXTURESYNTHESIS_API

class UTextureSynthesisConfig;

namespace UE::TextureSynthesis
{
class IResourceSource;
class ITextureSynthesisModel;

namespace ConfigPrivate
{
class FConfigAssetSource;
struct FConfigContentAccess;
}

/**
 * The model source for Config, in the load order of the process: the settings override (a loose Resources folder:
 * -TextureSynthesisModel= or TextureSynthesis.ModelSource), else Config, else, when Config is null, the default TS config
 * asset of the texture synthesis settings (UTextureSynthesisSettings). An asset that is empty or does not load is an error; there is
 * no fallback to the loose folder. Loads the default asset on first use, so call it on the game thread first.
 */
UE_API TSharedPtr<const IResourceSource> GetModelSource(const UTextureSynthesisConfig* Config, FString& OutError);
}

/** What an output of a model is used as: says how a host makes a texture of it (compression and sampler). */
UENUM(BlueprintType)
enum class ETextureSynthesisOutputUsage : uint8
{
	/** A color, such as an albedo: compressed and sampled as a color. */
	Color,
	/** A tangent-space normal map: compressed and sampled as a normal map. */
	Normal,
	/** A single-channel or packed mask, such as a cavity map: compressed and sampled as a mask. */
	Mask,
};

/** One output of a model kind (UTextureSynthesisConfig::GetOutputs), named as the entry of its outputs enum. */
USTRUCT(BlueprintType)
struct FTextureSynthesisOutputInfo
{
	GENERATED_BODY()

	/** The name of the outputs enum entry, for example "Albedo"; a host stores and requests the output by it. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Output")
	FName Name;

	/** The size of the image; zero when it depends on the head, as for a stylized model whose head layout is Auto. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Output")
	FIntPoint Size = FIntPoint::ZeroValue;

	/** What the image is used as; a host makes its texture with the matching compression and sampler. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Output")
	ETextureSynthesisOutputUsage Usage = ETextureSynthesisOutputUsage::Color;

	/**
	 * The pixel format of the image. Not reflected, as ERawImageFormat is no UENUM; every image of a request carries its
	 * own format and gamma, which a host reads from the image.
	 */
	ERawImageFormat::Type Format = ERawImageFormat::BGRA8;

	/** The gamma of the image's color values: sRGB for colors, Linear for normals and masks. Not reflected, as EGammaSpace is no UENUM. */
	EGammaSpace GammaSpace = EGammaSpace::sRGB;
};

/** How a model file is stored in the payload of a TS config asset. */
UENUM()
enum class ETextureSynthesisEntryCompression : uint8
{
	/** The file's bytes as they are: compression would not pay for this file. */
	None,
	/**
	 * The file's bytes as one Oodle stream (FOodleDataCompression), so that the entry decompresses alone. An import writes
	 * Kraken at Optimal2; assets saved before that hold Kraken Normal streams of FCompression, which decode the same way.
	 */
	Oodle,
	/**
	 * The file's bytes cut into chunks of ChunkSize bytes (the last one shorter), each one an Oodle stream of its own, back
	 * to back in ChunkStoredSizes order, so that a read decompresses them in parallel. An import writes it for large files.
	 */
	OodleChunks,
};

/** One model file of a TS config asset. */
USTRUCT()
struct FTextureSynthesisConfigEntry
{
	GENERATED_BODY()

	/** Path relative to the imported Resources folder, with '/' separators, for example "Config/texture_synthesis.json". */
	UPROPERTY(VisibleAnywhere, Category = "Model Files")
	FString Path;

	/** Size of the file. */
	UPROPERTY(VisibleAnywhere, Category = "Model Files")
	int64 RawSize = 0;

	/** Size of the entry in the payload: RawSize when it is stored raw. */
	UPROPERTY(VisibleAnywhere, Category = "Model Files")
	int64 StoredSize = 0;

	UPROPERTY(VisibleAnywhere, Category = "Model Files")
	ETextureSynthesisEntryCompression Compression = ETextureSynthesisEntryCompression::None;

	/**
	 * FCrc::MemCrc32 of the stored bytes. A read checks it before it decompresses, because the engine's decompressor
	 * stops the process on a damaged block header instead of failing. OodleChunks entries are checked by ChunkCrc32s
	 * instead, each chunk on the thread that decompresses it.
	 */
	UPROPERTY(VisibleAnywhere, Category = "Model Files")
	uint32 Crc32 = 0;

	/** Byte offset of the stored bytes in the payload. */
	UPROPERTY()
	int64 Offset = 0;

	/** OodleChunks: the file's bytes in each chunk but the last. 0 otherwise. */
	UPROPERTY(VisibleAnywhere, Category = "Model Files")
	int32 ChunkSize = 0;

	/** OodleChunks: the stored size of each chunk, in file order; they add up to StoredSize. Empty otherwise. */
	UPROPERTY()
	TArray<int32> ChunkStoredSizes;

	/** OodleChunks: FCrc::MemCrc32 of each chunk's stored bytes, checked before the chunk decompresses. Empty otherwise. */
	UPROPERTY()
	TArray<uint32> ChunkCrc32s;
};

/**
 * The TS config data asset: one texture synthesis model with every model file embedded, as the MetaHuman identity
 * template ships its face model (UMetaHumanResourceArchiveData). It has the same shape, a file table plus one
 * FByteBulkData payload, with each entry compressed on its own so that a reader still decompresses only the file it asks
 * for. TS keeps its own class instead of reusing MetaHumanCoreTechLib's, so that the plugin depends on no MetaHuman module.
 *
 * Abstract: each model kind is a subclass (UStylizedTextureSynthesisConfig) that names the model's inputs struct, options
 * struct and outputs, checks the files of an import and creates the model object. This class keeps what every kind
 * shares: the file table, the payload, the compression, import, export and clear, and GetResourceSource.
 *
 * Fill it in the editor with Import Model Directory... from a Resources folder (the plugin's Resources/ is the source of
 * the default asset), or from a script with ImportModelDirectory. An import checks the model first (ValidateModel) and
 * replaces nothing when the check fails; else it replaces the files and the model version in one step and passes the
 * model info of the check to the kind (SetModelInfo). The process reads the files through GetResourceSource; the model of
 * CreateModel loads from that source.
 *
 * Import and Clear are not undoable: an undo record would hold the whole payload (about 81 MB), so they do not call
 * Modify(). The details panel buttons ask for a confirmation before they replace or remove a model; the C++ and Blueprint
 * functions (ImportModel, ImportModelDirectory, Clear) do not ask. Reverting the package restores the saved model.
 *
 * A primary asset of type PrimaryAssetType (TextureSynthesisConfig), whatever its kind. A cook includes it only for a
 * project with an AssetManager rule for that type (CookRule=AlwaysCook). Its import, export and clear functions are
 * editor only.
 */
UCLASS(Abstract, MinimalAPI, BlueprintType)
class UTextureSynthesisConfig : public UDataAsset
{
	GENERATED_BODY()

public:
	/** The inputs struct of the model kind, derived from FTextureSynthesisInputsBase: what a host stores per character. */
	virtual const UScriptStruct* GetInputsStruct() const PURE_VIRTUAL(UTextureSynthesisConfig::GetInputsStruct, return nullptr;);

	/** The options struct of the model kind: what an appearance chooses for the model, passed to ITextureSynthesisModel::Load. */
	virtual const UScriptStruct* GetOptionsStruct() const PURE_VIRTUAL(UTextureSynthesisConfig::GetOptionsStruct, return nullptr;);

	/** The outputs enum of the model kind: one entry per output, whose name a host stores and requests. */
	virtual const UEnum* GetOutputsEnum() const PURE_VIRTUAL(UTextureSynthesisConfig::GetOutputsEnum, return nullptr;);

	/**
	 * Every output of the model, one per name of GetOutputNames, for the model options Options (a value of
	 * GetOptionsStruct; empty for the defaults). The sizes come from the imported model; zero when the size depends on
	 * the head or when the asset holds no model. Options of another struct give no outputs. Game thread: the sizes are
	 * written by an import.
	 */
	virtual TArray<FTextureSynthesisOutputInfo> GetOutputs(FConstStructView Options) const PURE_VIRTUAL(UTextureSynthesisConfig::GetOutputs, return {};);

	/** GetOutputs for the default options. */
	UE_API TArray<FTextureSynthesisOutputInfo> GetOutputs() const;

	/** GetOutputNames of GetOutputsEnum: what a host offers, stores and requests. */
	UE_API TArray<FName> GetOutputNames() const;

	/**
	 * The entry names of OutputsEnum that are outputs, in enum order: every entry but the _MAX that UHT adds, entries
	 * named MAX or Count, and entries with UMETA(Hidden) (metadata, so editor builds only). Empty for a null enum. Every
	 * reader of an outputs enum lists its outputs with it.
	 */
	static UE_API TArray<FName> GetOutputNames(const UEnum* OutputsEnum);

	/** Whether Options can load the model: empty (the defaults) or a value of GetOptionsStruct. Else false with the reason. */
	UE_API bool CheckOptions(FConstStructView Options, FString& OutError) const;

	/**
	 * The model version (ITextureSynthesisModel::ReadContentVersion) that a UE::TextureSynthesis::FTextureSynthesisSession
	 * reports once it loaded this asset's model with Options, read from the source that load reads (GetModelSource, so the
	 * developer override wins) without loading the model. Lets a host without a session, such as an assembly, tell a stored
	 * texture of another model. Empty, with the reason, when the source, the options or the version cannot be read. Game thread.
	 */
	UE_API FString GetInstalledModelVersion(FConstStructView Options, FString& OutError) const;

	/**
	 * A new, unloaded model object of this kind. Load it with the source of GetResourceSource (or
	 * UE::TextureSynthesis::GetModelSource, which applies the developer override) and a value of GetOptionsStruct.
	 */
	virtual TSharedPtr<UE::TextureSynthesis::ITextureSynthesisModel> CreateModel() const PURE_VIRTUAL(UTextureSynthesisConfig::CreateModel, return nullptr;);

	/**
	 * A resource source over the current files, for the model's Load. Every source of one import is the same object,
	 * so the process-shared model is keyed by the asset and its content. An import or Clear makes the earlier source stale
	 * (IResourceSource::IsCurrent false): its reads then fail with a message, and the shared models of it are dropped. The
	 * source keeps the asset alive until it is released. Any thread. Null with a reason when the asset holds no files.
	 */
	UE_API TSharedPtr<const UE::TextureSynthesis::IResourceSource> GetResourceSource(FString& OutError) const;

	const TArray<FTextureSynthesisConfigEntry>& GetEntries() const
	{
		return Entries;
	}

	/** The version of the imported model; empty without one. Game thread: an import or Clear writes it. */
	const FString& GetModelVersion() const
	{
		return ModelVersion;
	}

	UE_API virtual void Serialize(FArchive& Ar) override;

	/**
	 * Makes the payload resident before the save detaches it from its file (ResetLoadersForSave), after the ranged reads
	 * in flight have ended, so that the readers use the bytes in memory while the save rewrites the file and the payload.
	 */
	UE_API virtual void PreSave(FObjectPreSaveContext SaveContext) override;

	/** Counts the payload while it is in memory (after an import, or once a reader loaded it), so that memreport shows it. */
	UE_API virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;

	/**
	 * Clears RF_Transactional: Import and Clear are not undoable, and a recorded Modify would copy the whole payload into
	 * the transaction, whose undo would then replace the live content. The asset has no editable property.
	 */
	UE_API virtual void PostInitProperties() override;
	UE_API virtual void PostLoad() override;

	/** The primary asset type of every TS config asset: TextureSynthesisConfig. */
	static UE_API const FPrimaryAssetType PrimaryAssetType;

	/** PrimaryAssetType, named after the asset. */
	UE_API virtual FPrimaryAssetId GetPrimaryAssetId() const override;

#if WITH_EDITOR
	/** Asks for a Resources folder and imports it (ImportModelDirectory); asks for a confirmation before it replaces a model. Not undoable. */
	UFUNCTION(CallInEditor, Category = "Model", meta = (DisplayName = "Import Model Directory..."))
	void PickAndImportModelDirectory();

	/** Asks for a folder and writes every model file into it (ExportModelDirectory). */
	UFUNCTION(CallInEditor, Category = "Model", meta = (DisplayName = "Export Model Directory..."))
	void PickAndExportModelDirectory();

	/** Asks for a confirmation, then removes every model file (Clear). Not undoable. */
	UFUNCTION(CallInEditor, Category = "Model", meta = (DisplayName = "Clear"))
	void ConfirmAndClear();

	/** Removes every model file and the model info, without asking. Sources made earlier become stale. Not undoable. */
	UE_API void Clear();

	/**
	 * Replaces the model with every file under Directory, a Resources folder on disk. Checks the model first, as it will
	 * be read from the asset (ValidateModel of the model kind), and leaves the asset unchanged when the check or a read
	 * fails. Logs the result. For scripts and tests.
	 */
	UFUNCTION(BlueprintCallable, Category = "Model")
	UE_API bool ImportModelDirectory(const FString& Directory);

	/** Writes every model file under Directory, recreating the subfolders and overwriting files. For scripts and tests. */
	UFUNCTION(BlueprintCallable, Category = "Model")
	UE_API bool ExportModelDirectory(const FString& Directory) const;

	/** ImportModelDirectory with the reason of a failure. */
	UE_API bool ImportModel(const FString& Directory, FString& OutError);

	/** ExportModelDirectory with the reason of a failure. */
	UE_API bool ExportModel(const FString& Directory, FString& OutError) const;
#endif

protected:
	/**
	 * Checks the model files of Source as the model of this kind reads them, and describes them: OutModelVersion is the
	 * version GetModelVersion reports and OutModelInfo what the kind shows of the model (a struct of its own, or empty).
	 * An import runs it on the new files, read through the asset's decompression and CRC checks, before it replaces
	 * anything, and refuses them when it fails; else it sets the version with the files, under the payload lock, and
	 * passes OutModelInfo to SetModelInfo. It runs without the payload lock: a reader may resolve the default model, which
	 * reads this asset when it is the default.
	 */
	virtual bool ValidateModel(const UE::TextureSynthesis::IResourceSource& Source, FString& OutModelVersion, FInstancedStruct& OutModelInfo, FString& OutError) const
		PURE_VIRTUAL(UTextureSynthesisConfig::ValidateModel, return false;);

	/**
	 * Sets what the kind shows of the model: InModelInfo is the OutModelInfo of the ValidateModel of an import, in the
	 * same game-thread step that replaced the files, or empty after Clear.
	 */
	virtual void SetModelInfo(FConstStructView InModelInfo) PURE_VIRTUAL(UTextureSynthesisConfig::SetModelInfo, );

private:
	friend class UE::TextureSynthesis::ConfigPrivate::FConfigAssetSource;
	friend struct UE::TextureSynthesis::ConfigPrivate::FConfigContentAccess;

	/**
	 * Copies the stored bytes of Entry into OutStored, when Generation is still the content's before and after the read.
	 * Takes PayloadLock only to check the table and to copy or issue the read; a read from disk waits without it.
	 */
	bool ReadStoredBytes(const FTextureSynthesisConfigEntry& Entry, uint32 Generation, TArray<uint8>& OutStored, FString& OutError) const;

	/** The version of the imported model, for example the linear model's ts_version "1.3-F" of a stylized model. */
	UPROPERTY(VisibleAnywhere, Category = "Model")
	FString ModelVersion;

	UPROPERTY(VisibleAnywhere, Category = "Model")
	int32 NumEntries = 0;

	/** Bytes of the model files. */
	UPROPERTY(VisibleAnywhere, Category = "Model")
	int64 RawSize = 0;

	/** Bytes of the payload. */
	UPROPERTY(VisibleAnywhere, Category = "Model")
	int64 StoredSize = 0;

	UPROPERTY(VisibleAnywhere, Category = "Model Files")
	TArray<FTextureSynthesisConfigEntry> Entries;

	/** Every entry's stored bytes back to back. Not inlined in the export: a read loads only its entry's range. */
	FByteBulkData Payload;

	/**
	 * FByteBulkData does not support concurrent access, so every access to Payload and every write of the table takes this:
	 * reads (the copy, or the issue of a ranged read from disk), Serialize, Import and Clear. It is never held across a disk
	 * read, so the game thread does not wait for a worker's read. Never re-entered: nothing under it takes another lock.
	 */
	mutable UE::FMutex PayloadLock;

	/**
	 * Held shared across each ranged read from disk, and exclusively by PreSave while it makes the payload resident, so
	 * that no read streams from the package file that the save replaces. Taken before PayloadLock.
	 */
	mutable UE::FSharedMutex DiskReadsLock;

	/**
	 * Changes with every import, Clear and load into a live object, written under PayloadLock; a source reads only the
	 * content of its generation. Atomic, so that IsCurrent reads it without a lock.
	 */
	std::atomic<uint32> ContentGeneration{0};

	/** The source of the current content while something holds it, under PayloadLock. */
	mutable TWeakPtr<const UE::TextureSynthesis::ConfigPrivate::FConfigAssetSource> CurrentSource;
};

#undef UE_API
