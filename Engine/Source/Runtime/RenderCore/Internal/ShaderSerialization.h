// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compression/CompressedBuffer.h"
#include "Memory/CompositeBuffer.h"
#include "Memory/SharedBuffer.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

#include <atomic>

class FMemoryReaderView;
class FMemoryWriter64;
class FShaderCodeResource;
struct FShaderSymbolFile;

#if WITH_EDITOR
namespace UE::DerivedData
{
	class FCacheRecord;
	class FRequestOwner;
	enum class EPriority : uint8;
	struct FCacheKey;
}
#endif

/* Context object used for storing state and serialization parameterization related to shader/shadermap serialization. */
struct FShaderSerializeContext
{
	/* Default constructor, if called it's expected the archive pointer will be set by derived implementations. */
	FShaderSerializeContext() = default;

	/* Constructor which accepts an FArchive reference, used for simple serialization cases */
	FShaderSerializeContext(FArchive& InArchive) : Ar(&InArchive) {}

	virtual ~FShaderSerializeContext() = default;

	/* If this is overridden to return true, SerializeCode will be called to serialize shader code separately from the rest of the serialized object. */
	virtual bool EnableCustomCodeSerialize() { return false; }

	/* Optional function which must be implemented if EnableCustomCodeSerialize returns true; use to serialize shader code separately from the main object */
	virtual void SerializeCode(FShaderCodeResource& Resource, int32 Index) {};

	/* Optional function that can be used to reserve space for the given number of code objects by derived classes. */
	virtual void ReserveCode(int32 Count) {};

	/* Archive pointer which should be used for serializing the object, possibly excluding shader code if the EnableCustomCodeSerialize returns true */
	FArchive* Ar = nullptr;

	/* Flag indicating whether this serialization is a cooked load; used to change serialization behaviour for cooked data vs cached data */
	bool bLoadingCooked = false;

	/* FName of the asset triggering serialization. Diagnostic on load; on the cook save path it also attributes the package to the shadermap it emits */
	FName SerializingAsset = NAME_None;

	/* Helper function to retrieve an FArchive reference; exists for convenience and validation purposes. */
	FArchive& GetMainArchive()
	{
		check(Ar);
		return *Ar;
	}
};


/* FShaderSerializeContext implementation used for saving to or loading from caches (either DDC or in-memory job cache) 
 * Note that this is just a base class of the below and should not be used directly.
 */
struct FShaderCacheSerializeContext : public FShaderSerializeContext
{
	RENDERCORE_API explicit FShaderCacheSerializeContext(FName InShaderFormat);

	RENDERCORE_API virtual ~FShaderCacheSerializeContext();

	// Custom move ctor / move-assign preserve the binding between the views and the owned arrays.
	RENDERCORE_API FShaderCacheSerializeContext(FShaderCacheSerializeContext&&) noexcept;
	RENDERCORE_API FShaderCacheSerializeContext& operator=(FShaderCacheSerializeContext&&) noexcept;
	FShaderCacheSerializeContext(const FShaderCacheSerializeContext&) = delete;
	FShaderCacheSerializeContext& operator=(const FShaderCacheSerializeContext&) = delete;

	/* Shader format associated with the cache entry. Used to derive symbol cache keys; the main DDC
	 * record key is derived elsewhere and isn't affected by this field. Non-const so the struct can be
	 * move-assigned; convention is set-at-construction and not subsequently mutated. */
	FName ShaderFormat;

	/* Buffer which stores the main object data for a cache entry - i.e. a shadermap or job structure */
	FSharedBuffer ShaderObjectData;

	/* View on array of buffers which store the bytecode objects for the object, one per shader/stage.
	 * Note that this may or may not point to the OwnedShaderCode array below, depending on usage.
	 */
	TArrayView<FCompositeBuffer> ShaderCode;

	/* View on array of symbol file arrays, one per shader/stage. Each inner array holds the named
	 * symbol files for that shader. May or may not point to OwnedShaderSymbolFiles.
	 */
	TArrayView<TArray<FShaderSymbolFile>> ShaderSymbolFiles;

	/* View on array of per-shader debug name strings (one per code buffer). Stored in record metadata, not in
	 * the binary blob, to allow non-determinism (deduplication means multiple different upstream owners could 
	 * race to generate the data). This is only used for generating shader symbols info - and so is empty when
	 * that feature is disabled. May or may not point to OwnedShaderDebugInfos.
	 */
	TArrayView<FString> ShaderDebugInfos;

	/* Array of code buffers actually owned by this context object; it is valid for this to be empty in cases
	 * where the array of ShaderCode buffers is stored externally.
	 */
	TArray<FCompositeBuffer> OwnedShaderCode;

	/* Array of symbol file arrays actually owned by this context object; it is valid for this to be empty in cases
	 * where the array of ShaderSymbolFiles is stored externally.
	 */
	TArray<TArray<FShaderSymbolFile>> OwnedShaderSymbolFiles;

	/* Array of debug name strings actually owned by this context object; it is valid for this to be empty
	 * when ShaderDebugInfos is stored externally or when symbols-info is not enabled.
	 */
	TArray<FString> OwnedShaderDebugInfos;

	/* Subclasses of this type must implement custom code serialization function */
	virtual bool EnableCustomCodeSerialize() override { return true; }

	/* Get the total serialized size of data for this context; note that this will return 0 if called prior to the FSharedBuffers
	 * being set (this is done in the derived implementations, see below).
	 */
	int64 GetSerializedSize() const
	{
		int64 Size = 0u;
		if (ShaderObjectData)
		{
			Size += ShaderObjectData.GetSize();

			for (FCompositeBuffer& CodeBuf : ShaderCode)
			{
				Size += CodeBuf.GetSize();
			}
		}
		return Size;
	}

	/* Populates the given code array (transfering ownership) and resets the internal view to point to the new owning array's data */
	RENDERCORE_API void MoveCode(TArray<FCompositeBuffer>& TargetCode, TArray<TArray<FShaderSymbolFile>>& TargetSymbolFiles);

	/* Returns true if there is valid serialized data referenced by this context. */
	bool HasData() const { return ShaderObjectData && !ShaderCode.IsEmpty(); }
};

/* Implementation of FShaderCacheSerializeContext used for saving data to caches. */
struct FShaderCacheSaveContext : public FShaderCacheSerializeContext
{
	/* Sets up base class FArchive pointing to the owned memory writer. */
	RENDERCORE_API explicit FShaderCacheSaveContext(FName InShaderFormat);

	RENDERCORE_API virtual ~FShaderCacheSaveContext();

	// Writer holds a reference into ShaderObjectRawData, so default move would leave it dangling.
	FShaderCacheSaveContext(FShaderCacheSaveContext&&) = delete;
	FShaderCacheSaveContext& operator=(FShaderCacheSaveContext&&) = delete;

	/* Converts the raw serialized object data into the ShaderObjectData FSharedBuffer.
	 * Note that this is called by BuildCacheRecord as well, calls subsequent to the first will have no effect.
	 */
	RENDERCORE_API void Finalize();

	/* Overridden code serialize implementation. */
	RENDERCORE_API virtual void SerializeCode(FShaderCodeResource& Resource, int32 Index) override;

	/* Overridden code reserve implementation. */
	RENDERCORE_API virtual void ReserveCode(int32 Count) override;

#if WITH_EDITOR
	/* Helper function to generate a DDC record from the data serialized using this context. Serialization must
	 * be executed prior to calling this function.
	 */
	RENDERCORE_API UE::DerivedData::FCacheRecord BuildCacheRecord(const UE::DerivedData::FCacheKey& Key);
#endif

	/* Call to reset internal state, this allows re-using internal allocations to store other objects (as an optimization). */
	RENDERCORE_API void Reset();

	/* Data that will be written to when serializing */
	TArray64<uint8> ShaderObjectRawData;

	/* FArchive that is passed to the base class, which writes to ShaderObjectRawData */
	TUniquePtr<FMemoryWriter64> Writer;
};

/* Implementation of FShaderCacheSerializeContext used for loading data from caches. */
struct FShaderCacheLoadContext : public FShaderCacheSerializeContext
{
	/* Constructor for use when buffer arrays will be allocated via ReadFromRecord. */
	RENDERCORE_API explicit FShaderCacheLoadContext(FName InShaderFormat);

	/* Constructor which references buffers (and an array of code buffers) owned elsewhere, does not allocate the OwnedShaderCode array */
	RENDERCORE_API FShaderCacheLoadContext(FName InShaderFormat, FSharedBuffer ShaderObjectData, TArrayView<FCompositeBuffer> CodeBuffers, TArrayView<TArray<FShaderSymbolFile>> SymbolFiles);

	RENDERCORE_API virtual ~FShaderCacheLoadContext();

	// FMemoryReaderView views the FSharedBuffer memory, which is address-stable across the move,
	// so the defaulted forms preserve the Reader binding without explicit rebinding.
	FShaderCacheLoadContext(FShaderCacheLoadContext&&) = default;
	FShaderCacheLoadContext& operator=(FShaderCacheLoadContext&&) = default;

	/* Resets internal state to point to the given buffers and recreates the owned memoryreader */
	RENDERCORE_API void Reset(FSharedBuffer ShaderObjectData, TArrayView<FCompositeBuffer> CodeBuffers, TArrayView<TArray<FShaderSymbolFile>> SymbolFiles);

	/* Call to reset reader to start position so the same load context can be used to populate multiple objects. */
	RENDERCORE_API void Reuse();

	/* Overridden code serialize implementation. */
	RENDERCORE_API virtual void SerializeCode(FShaderCodeResource& Resource, int32 Index) override;

#if WITH_EDITOR
	/* Populates this load context from a DDC record: extracts the main object buffer, per-shader code buffers, and prepares
	 * the internal archive for subsequent Serialize() calls.
	 * When local symbol export is enabled for the associated ShaderFormat, this will submit async DDC get requests for the
	 * associated symbol records at SymbolFetchPriority (FTasks can be retrieved and waited on via AppendSymbolFetchTasks).
	 * When symbol generation is enabled but export is not, this instead issues a batched existence check whose miss
	 * downgrades the record (also refreshing the symbol records' GC timers). Both feed AreAllSymbolFetchesValid.
	 */
	RENDERCORE_API void ReadFromRecord(const UE::DerivedData::FCacheRecord& CacheRecord, UE::DerivedData::EPriority SymbolFetchPriority);

	/* True iff at least one populated FShaderSymbolFile in this context has an async fetch in flight. */
	RENDERCORE_API bool HasPendingSymbolFetches() const;

	/* Appends every in-flight symbol DDC fetch task across all loaded symbol files to OutTasks. */
	RENDERCORE_API void AppendSymbolFetchTasks(TArray<UE::Tasks::FTask>& OutTasks) const;

	/* Returns true iff every asynchronous symbol fetch task has completed and populated the resulting file data.
	 * False signals a DDC miss for at least one symbol record, and the caller should treat the entire record
	 * as a cache miss. Must only be called after all tasks returned from AppendSymbolFetchTasks are complete. */
	RENDERCORE_API bool AreAllSymbolFetchesValid() const;

	/* Sync convenience: blocks until any in-flight symbol fetches kicked by ReadFromRecord complete; returns
	 * true iff every payload landed (or none were kicked). Gate Serialize() on this on sync paths. */
	RENDERCORE_API bool WaitForSymbolFetches();

	/* Async convenience: caller transfers LoadContext ownership via MoveTemp; the API owns it until
	 * OnComplete returns. OnComplete receives bValid plus a reference to the (API-owned) LoadCtx, and
	 * may MoveTemp(LoadCtx) into its own storage if it needs the data longer. If no fetches are in
	 * flight, OnComplete runs inline; otherwise it's launched on Owner gated on the fetches. */
	static RENDERCORE_API void OnSymbolFetchesComplete(FShaderCacheLoadContext&& LoadContext,
		UE::DerivedData::FRequestOwner& Owner,
		TUniqueFunction<void(bool bValid, FShaderCacheLoadContext& LoadCtx)> OnComplete);
#endif

	/* FArchive passed to the base class; this will be used to read data from the FShaderCacheSerializeContext::ShaderObjectData shared buffer */
	TUniquePtr<FMemoryReaderView> Reader;

#if WITH_EDITOR
	/* Set by ReadFromRecord in the generation-on/export-off path: gate task and "all records present"
	 * result of the batched symbol existence check. Folded into AppendSymbolFetchTasks / AreAllSymbolFetchesValid
	 * so a missing symbol downgrades the record exactly as a failed payload fetch does. */
	UE::Tasks::FTask SymbolVerifyReady;
	TSharedPtr<std::atomic<bool>, ESPMode::ThreadSafe> bSymbolsAllPresent;
#endif
};

