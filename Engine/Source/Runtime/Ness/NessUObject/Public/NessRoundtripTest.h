// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Misc/EnumClassFlags.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

class FStructProperty;
class UStruct;
namespace UE::Ness { struct FDiffObjectContext; }

#define UE_API NESSUOBJECT_API

class UObject;
class UPackage;
struct FSavePackageArgs;

namespace UE::Ness
{

enum class EBindMode : uint8 { None, All, Source, Runtime };

enum class EBatchType : uint8 { Plain, Linker} ; // todo: Iostore, Zen

enum class ERoundtrip : uint8
{
	None 		= 0,
	TPS 		= 1 << 0,
	UPS 		= 1 << 1,
};
ENUM_CLASS_FLAGS(ERoundtrip);

enum class EPrint : uint8
{
	None 		= 0,
	Stringify	= 1 << 0,
	Yaml		= 1 << 1,
	Json		= 1 << 2,
};
ENUM_CLASS_FLAGS(EPrint);

enum class ESandboxMode : uint8
{
	Wipe,	// Clear the sandbox and save every package afresh
	Resave,	// Keep the sandbox but save every package again, overwriting what a previous run left
	Reuse,	// Keep whatever a previous run left on disk and only save the packages missing from it
	Bypass,	// Save nothing and skip mounting the sandbox, diffing loads of the original package files
};

using FDiffStructFunction = TFunction<bool(const void*, const void*, const FStructProperty*, struct FDiffObjectContext&)>;

struct FLinkerDiffSettings
{
	// Structs for which to bypass the native identical function
	TSet<FName> BypassNativeIdenticalStructs;
	// Structs for which to ignore any diffs
	TSet<FName> IgnoreStructs;
	// Struct specific properties for which to ignore any diffs
	TSet<TPair<FName, FName>> IgnorePropertiesForStructs;
	// Base class properties for which to ignore any diffs (more expensive to check)
	TMap<FName, FName> IgnorePropertiesForBases;
	// Cast flags for properties for which to ignore any diffs
	uint64 IgnoreCastFlags = 0;
	// Extra diff functions for custom bound types
	TMap<UScriptStruct*, FDiffStructFunction> DiffFunctions;
};

using FDropPackagesFunc = void (*)(TArray<UPackage*>&&, int32);

UE_API int32 ResavePackages(TConstArrayView<UObject*> Objects, TConstArrayView<FName> SkipPackages, EPrint PrintFlags);
UE_API int32 RoundtripViaPlainBatch(TConstArrayView<UObject*> Objects, TConstArrayView<FName> SkipPackages, ERoundtrip RoundtripFlags, EPrint PrintFlags);

struct FDiffObjectContext;

UE_API bool DiffStructs(const void* A, const void* B, const UStruct* Struct, FDiffObjectContext& Ctx);

class FLinkerSandbox;
class FLinkerRoundtrip
{
public:
	UE_API FLinkerRoundtrip();
	UE_API ~FLinkerRoundtrip();
	UE_API FString Save(
		TConstArrayView<UObject*> Objects,
		TConstArrayView<FName> SkipPackages,
		ESandboxMode SandboxMode,
		EPrint PrintFlags);
	UE_API int32 LoadAndDiff(const FLinkerDiffSettings& DiffSettings, FDropPackagesFunc DropPackagesFunc);

private:
	TUniquePtr<FLinkerSandbox> Impl;
};

UE_API bool SaveTestPackage(UPackage* Package, const FString& Filename, const FSavePackageArgs& SaveArgs);
UE_API UPackage* LoadTestPackage(UPackage* Package, const FString& Filename, ELoadFlags LoadFlags);

}

#undef UE_API
