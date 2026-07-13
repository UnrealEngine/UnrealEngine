// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Containers/Map.h"
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Containers/UniquePointer.h"

namespace uLang 
{ 
class CClass;
class CEnumeration;
class CFunction;
class CFunctionType;
class CModule;
class CModulePart;
class CNominalType;
class CScope;
class CSemanticProgram;
class CTypeBase;
struct SSignature;
}

// Helper methods to fetch the scope from a definition
const uLang::CScope& GetScope(const uLang::CClass& Definition);
const uLang::CScope& GetScope(const uLang::CEnumeration& Definition);
const uLang::CScope& GetScope(const uLang::CModule& Definition);
const uLang::CScope& GetScope(const uLang::CModulePart& Definition);

enum class EImportType
{
	None,			// Type defined by a verse script
	Script,			// UE type defined in the _Scripts package.
	Verse,			// UE type defined in the package's VNI package.
};

// Information about a definition needed to generate code
struct FDefinitionInfo
{
	// Origin of the definition
	EImportType ImportType = EImportType::None;

	// CPP name of the definition as it appears in generated code.  The 'IName' versions are for use with TInterfaceInstance.
	uLang::CUTF8String CppNamespace;
	uLang::CUTF8String CppName;
	uLang::CUTF8String CppNameUpper;
	uLang::CUTF8String QualifiedCppName;
	uLang::CUTF8String QualifiedCppIName;

	// The import names are mostly used to generate forward declaration and generating the UHT sample code.  The 'IName' versions are for use with TInterfaceInstance.
	uLang::CUTF8String ImportNamespace;
	uLang::CUTF8String ImportName;
	uLang::CUTF8String ImportIName;
	uLang::CUTF8String QualifiedImportName;
	uLang::CUTF8String QualifiedImportIName;

	// Verse names that also dictate how the types are represented in UE's type system and Verse's type system
	uLang::CUTF8String VerseName;
	uLang::CUTF8String MangledVerseName;
	uLang::CUTF8String DecoratedVerseName;

	bool bIsRootModule = false;

	bool IsImported() const
	{
		return ImportType != EImportType::None;
	}
};

// Information about a function definition
struct FFunctionInfo
{
	const uLang::CFunction* Function;
	const FFunctionInfo* BaseOverriddenInfo;
	const uLang::SSignature* Signature;
	const uLang::CTypeBase* ResultType;
	bool bResultIsIncompleteType;
	uLang::CUTF8String VerseName;
	uLang::CUTF8String CppName;
	uLang::CUTF8String MangledVerseName;
	uLang::CUTF8String DecoratedVerseName;
	bool bDecides;
	bool bSuspends; // Also known as bCoroutine
	bool bNative;
	bool bNativeCall;
	bool bEffectful;
	bool bWrites;
	bool bNoRollback;
	bool bAlwaysOpen;
};

/**
 * Responsible for maintaining a collection of information about a given definition
 */
class FDefinitionInfoCache
{
public:
	FDefinitionInfoCache(uLang::TSRef<uLang::CSemanticProgram> InSemProgram);
	const FDefinitionInfo& GetInfo(const uLang::CNominalType& NominalType);
	const FDefinitionInfo& GetInfo(const uLang::CClass& Type);
	const FDefinitionInfo& GetInfo(const uLang::CEnumeration& Type);
	const FDefinitionInfo& GetInfo(const uLang::CModulePart& Type);
	const FDefinitionInfo& GetSuperClassInfo(const uLang::CClass& Class);

	const FFunctionInfo& GetInfo(const uLang::CFunction& Function);

private:
	template<typename DefinitionType>
	void FillImportInfo(const DefinitionType& Definition, FDefinitionInfo& Info);

	void FinalizeInfo(FDefinitionInfo& Info, bool bIsInterface);

	template <typename DefinitionType>
	const FDefinitionInfo& GetInfoInternal(const DefinitionType& Definition, uLang::TMap<const DefinitionType*, uLang::TUPtr<FDefinitionInfo>>& Cache);

	const uLang::CTypeBase& GetFallibleReturnType(const uLang::CFunctionType& FunctionType) const;

private:
	uLang::TSRef<uLang::CSemanticProgram> SemProgram;
	uLang::TMap<const uLang::CClass*, uLang::TUPtr<FDefinitionInfo>> ClassCache;
	uLang::TMap<const uLang::CEnumeration*, uLang::TUPtr<FDefinitionInfo>> EnumerationCache;
	uLang::TMap<const uLang::CModulePart*, uLang::TUPtr<FDefinitionInfo>> ModulePartCache;
	uLang::TMap<const uLang::CFunction*, uLang::TUPtr<FFunctionInfo>> FunctionCache;
	FDefinitionInfo UObjectInfo;
	FDefinitionInfo EmptyInfo;
};

