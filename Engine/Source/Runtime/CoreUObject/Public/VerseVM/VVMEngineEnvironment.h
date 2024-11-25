// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringFwd.h"
#include "VerseVM/VVMVerseClass.h"

#if WITH_VERSE_BPVM
#include "Serialization/StructuredArchive.h"
#endif

class FString;
class UPackage;
class UStruct;
class UEnum;
struct FTopLevelAssetPath;

#if WITH_VERSE_BPVM
class FOutputDevice;
namespace UE::Verse
{
struct FRuntimeType;
}
#endif

namespace uLang
{
class CTypeBase;
class CScope;
struct SBuildParams;
} // namespace uLang

namespace Verse
{
struct FAllocationContext;
struct VClass;
struct VPackage;
struct VPropertyType;
struct VTupleType;
class CSymbolToResult;

// This interface must be implemented if Verse needs to create UObject instances.
class IEngineEnvironment
{
public:
	// Bind a VNI structure
	virtual void TryBindVniStruct(UStruct* Struct) = 0;

	// Bind a VNI enumeration
	virtual void TryBindVniEnum(UEnum* Enum) = 0;

	// Add persistent vars
	virtual void AddPersistentVars(UObject* Object, const TArray<FVersePersistentVar>& Vars) = 0;

	// Add session vars
	virtual void AddSessionVars(UObject* Object, const TArray<FVerseSessionVar>& Vars) = 0;

#if WITH_VERSE_BPVM
	virtual void ArchiveType(FStructuredArchive::FSlot Slot, UE::Verse::FRuntimeType*& Type) = 0;
	virtual UE::Verse::FRuntimeType* ImportRuntimeTypeFromText(const TCHAR*& InputCursor, FOutputDevice* ErrorText) = 0;
	virtual void ExportRuntimeTypeToText(FString& OutputString, UE::Verse::FRuntimeType& Type) = 0;
#endif

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	// Collect property information during code generation.
	virtual VPropertyType* CollectPropertyInfo(FAllocationContext Context, const uLang::SBuildParams& BuildParams, CSymbolToResult* Environment, VPackage* Scope, const uLang::CTypeBase* Type) = 0;

	// Create a property
	virtual FProperty* CreateProperty(FAllocationContext Context, VPackage* Scope, UStruct* Struct, FUtf8StringView PropertyName, const VPropertyType* Type, bool bIsNative) = 0;

	// Validate property information during code generation
	virtual bool ValidateProperty(FAllocationContext Context, const uLang::SBuildParams& BuildParams, Verse::CSymbolToResult* Environment, const FName& Name, const VPropertyType* Type, const FProperty* ExistingProperty, bool bIsNative) = 0;

	// Bind a native module, class, or struct.
	virtual void TryBindNativeAsset(FAllocationContext Context, const FTopLevelAssetPath& Path) = 0;

	// Bind a native structure
	virtual void TryBindNativeStruct(VPackage* Scope, UStruct* Struct) = 0;

	// Create a new UPackage with the given package name
	virtual UPackage* CreateUPackage(FAllocationContext Context, const TCHAR* PackageName) = 0;
#endif // WITH_VERSE_VM
};
} // namespace Verse
