// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringFwd.h"
#include "Containers/Utf8String.h"
#include "DerivedDataBuildKey.h"
#include "DerivedDataRequestTypes.h"
#include "Features/IModularFeature.h"
#include "IO/IoHash.h"
#include "Misc/Guid.h"
#include "Misc/NotNull.h"
#include "Misc/OptionalFwd.h"
#include "Serialization/CompactBinary.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"

#define UE_API DERIVEDDATACACHE_API

class FCompressedBuffer;

template <typename FuncType> class TFunctionRef;
template <typename FuncType> class TUniqueFunction;

namespace UE::DerivedData { class FBuildAction; }
namespace UE::DerivedData { class FBuildPolicy; }
namespace UE::DerivedData { class FBuildWorkerBuilder; }
namespace UE::DerivedData { class FOptionalBuildInputs; }
namespace UE::DerivedData { class FOptionalBuildOutput; }
namespace UE::DerivedData { class IBuild; }
namespace UE::DerivedData { class IBuildWorkerResolver; }
namespace UE::DerivedData { class IRequestOwner; }
namespace UE::DerivedData { struct FBuildWorkerActionCompleteParams; }
namespace UE::DerivedData { struct FBuildWorkerResolvedParams; }

namespace UE::DerivedData
{

using FOnBuildWorkerActionComplete = TUniqueFunction<void (FBuildWorkerActionCompleteParams&& Params)>;
using FOnBuildWorkerResolved = TUniqueFunction<void (FBuildWorkerResolvedParams&& Params)>;

/** A key that uniquely identifies a build worker. */
struct FBuildWorkerKey final
{
	FIoHash Hash;
};

/**
 * A build worker is an immutable reference to a build worker program and its dependencies.
 *
 * The purpose of a build worker is to capture which build functions a program contains and refer
 * to everything required to execute the program, including files and environment.
 *
 * The key for the worker uniquely identifies the worker using a hash of the serialized compact
 * binary representation of the worker.
 *
 * A build worker resolver is used to resolve file hashes to the referenced file data.
 */
class FBuildWorker final
{
public:
	UE_API FBuildWorkerKey GetKey() const;
	UE_API FUtf8StringView GetName() const;
	UE_API FUtf8StringView GetPath() const;
	UE_API FUtf8StringView GetHostPlatform() const;
	UE_API FGuid GetBuildSystemVersion() const;
	UE_API void IterateFunctions(TFunctionRef<void (FUtf8StringView Name, const FGuid& Version)> Visitor) const;
	UE_API void IterateFiles(TFunctionRef<void (FUtf8StringView Path, const FIoHash& RawHash, uint64 RawSize)> Visitor) const;
	UE_API void IterateExecutables(TFunctionRef<void (FUtf8StringView Path, const FIoHash& RawHash, uint64 RawSize)> Visitor) const;
	UE_API void IterateEnvironment(TFunctionRef<void (FUtf8StringView Name, FUtf8StringView Value)> Visitor) const;

	/** Resolve files and executables referenced by this worker, by raw hash. */
	UE_API void Resolve(TConstArrayView<FIoHash> RawHashes, IRequestOwner& Owner, FOnBuildWorkerResolved&& OnResolved) const;

	/** Saves the build worker to a compact binary object. */
	inline const FCbObject& Save(FCbWriter& Writer) const
	{
		return Worker;
	}

	/**
	 * Loads a build worker from a compact binary object.
	 *
	 * @param Key        The key of the worker being loaded. The key is validated during load.
	 * @param Worker     An object saved from a build worker. Holds a reference and is cloned if not owned.
	 * @param Resolver   A resolver used to find file data referenced by the build worker.
	 * @return A valid build worker, or unset on error.
	 */
	UE_API static TOptional<FBuildWorker> Load(const FBuildWorkerKey& Key, FCbObject&& Worker, TUniquePtr<IBuildWorkerResolver> Resolver);

	static constexpr bool bHasIntrusiveUnsetOptionalState = true;

	inline explicit FBuildWorker(FIntrusiveUnsetOptionalState)
	{
	}

	inline bool operator==(FIntrusiveUnsetOptionalState) const
	{
		return !Resolver;
	}

private:
	explicit FBuildWorker(const FBuildWorkerKey& Key, FCbObject&& Worker, TUniquePtr<IBuildWorkerResolver> Resolver);

	FCbObject Worker;
	FBuildWorkerKey Key;
	TUniquePtr<IBuildWorkerResolver> Resolver;

	friend FBuildWorkerBuilder;
};

/** A builder to construct a build worker. */
class FBuildWorkerBuilder
{
public:
	// Destructor is virtual to allow an include-only dependency on this module.
	virtual ~FBuildWorkerBuilder() = default;

	inline void SetName(FUtf8StringView Name)
	{
		WorkerName = Name;
	}

	inline void SetPath(FUtf8StringView Path)
	{
		WorkerPath = Path;
	}

	inline void SetHostPlatform(FUtf8StringView Name)
	{
		HostPlatform = Name;
	}

	inline void SetBuildSystemVersion(const FGuid& Version)
	{
		BuildSystemVersion = Version;
	}

	inline void AddFunction(FUtf8StringView Name, const FGuid& Version)
	{
		Functions.Emplace(Name, Version);
	}

	inline void AddFile(FUtf8StringView Path, const FIoHash& RawHash, uint64 RawSize)
	{
		Files.Emplace(Path, RawHash, RawSize);
	}

	inline void AddSymbolFile(FUtf8StringView Path, const FIoHash& RawHash, uint64 RawSize)
	{
		SymbolFiles.Emplace(Path, RawHash, RawSize);
	}

	inline void AddExecutable(FUtf8StringView Path, const FIoHash& RawHash, uint64 RawSize)
	{
		Executables.Emplace(Path, RawHash, RawSize);
	}

	inline void SetEnvironment(FUtf8StringView Name, FUtf8StringView Value)
	{
		Environment.Emplace(Name, Value);
	}

	// Build is virtual to allow an include-only dependency on this module.
	UE_API virtual FBuildWorker Build(TUniquePtr<IBuildWorkerResolver> Resolver);

private:
	FUtf8String WorkerName;
	FUtf8String WorkerPath;
	FUtf8String HostPlatform;
	FGuid BuildSystemVersion;
	TArray<TTuple<FUtf8String, FGuid>> Functions;
	TArray<TTuple<FUtf8String, FIoHash, uint64>> Files;
	TArray<TTuple<FUtf8String, FIoHash, uint64>> SymbolFiles;
	TArray<TTuple<FUtf8String, FIoHash, uint64>> Executables;
	TArray<TTuple<FUtf8String, FUtf8String>> Environment;
};

class IBuildWorkerResolver
{
public:
	virtual ~IBuildWorkerResolver() = default;

	virtual void Resolve(TConstArrayView<FIoHash> RawHashes, IRequestOwner& Owner, FOnBuildWorkerResolved&& OnResolved) = 0;
};

class IBuildWorkerFactory : public IModularFeature
{
public:
	static inline const FLazyName FeatureName{"BuildWorkerFactory"};

	virtual ~IBuildWorkerFactory() = default;

	// Builder is provided to allow an include-only dependency on this module.
	virtual TOptional<FBuildWorker> Build(FBuildWorkerBuilder& Builder) = 0;
};

class IBuildWorkerExecutor : public IModularFeature
{
public:
	static inline const FLazyName FeatureName{"BuildWorkerExecutor"};

	virtual ~IBuildWorkerExecutor() = default;

	virtual void Build(
		const FBuildAction& Action,
		const FOptionalBuildInputs& Inputs,
		const FBuildPolicy& Policy,
		const FBuildWorker& Worker,
		IBuild& BuildSystem,
		IRequestOwner& Owner,
		FOnBuildWorkerActionComplete&& OnComplete) = 0;

	virtual TConstArrayView<FUtf8StringView> GetHostPlatforms() const = 0;
};

struct FBuildWorkerActionCompleteParams final
{
	FBuildActionKey Key;
	FOptionalBuildOutput&& Output;
	TConstArrayView<FUtf8StringView> MissingInputs;
	EStatus Status = EStatus::Error;
};

struct FBuildWorkerResolvedParams final
{
	TConstArrayView<FCompressedBuffer> Files;
	EStatus Status = EStatus::Error;
};

} // UE::DerivedData

#undef UE_API
