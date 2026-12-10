// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "DefinitionInfo.h"
#include "VniFileWriterInterface.h"
#include "VniBlockWriter.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Semantics/Expression.h"
#include "uLang/Common/Text/UTF8StringView.h"
#include "uLang/Common/Containers/Map.h"
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Common/Text/Symbol.h"

struct FDiagnosticsProxy;
struct FFunctionInfo;
namespace uLang { class CClass; }
namespace uLang { class CTypeBase; }
namespace uLang { class CDataDefinition; }
namespace uLang { class CScope; }
namespace uLang { class CFunctionType; }

enum class ECppTypeContext
{
	Value,
	Return,
	Parameter,
	ClassMember,
	StructMember
};

enum class EFunctionHookContext
{
	Instance,
	Module,
	Interface,
};

uLang::CUTF8String GetUPackagePathForVni(const uLang::CAstPackage* Package);

/**
 * Responsible for writing/generating C++ for the specified semantic 
 * expressions.
 * Knows nothing of the files it is writing for.
 */
class FNativeInterfaceWriter
{
public:
	FNativeInterfaceWriter(
		const uLang::TSRef<uLang::CSemanticProgram>& InSemProgram,
		const uLang::CUTF8StringView&                InAPIMacro,
		bool                                         bInUseVerseBPVM,
		FDiagnosticsProxy&                           OutDiagnostics);

	void WriteModuleClass(
		const uLang::CModulePart* Module, 
		const uLang::TArray<uLang::CFunction*>& NativeModuleFunctions, 
		const uLang::TArray<uLang::CDataDefinition*>& NativeModuleDataDefinitions, 
		IFileWriter& VniFileWriter,
		IFileWriter& UhtFileWriter);

	void WriteClass(
		const uLang::CClass& Class,
		IFileWriter& VniFileWriter, 
		IFileWriter& UhtFileWriter);

	void WriteEnumeration(
		const uLang::CEnumeration* Enumeration, 
		IFileWriter& VniFileWriter,
		IFileWriter& UhtFileWriter);

	void WriteInterface(
		const uLang::CClass* Interface,
		IFileWriter& VniFileWriter,
		IFileWriter& UhtFileWriter);

private:

	void CommitOutput(bool bSave, IFileWriter& VniFileWriter);

	/**
	* Search all inherited interfaces for data members that need to be added to this class.
	*/
	void WriteClassDataMembersDueToInterfaces(
		const uLang::CClass& Class,
		uLang::TArray<uLang::CClass*>& InheritedInterfaces,
		const uLang::TArray<const uLang::CDataDefinition*>& ImmediateOverrides,
		uLang::CClass* Interface,
		FVniBlockWriter& DataMemberHasBlock,
		FVniBlockWriter& DataMemberStaticAssertBlock);

	/**
	 * Writes out the MY_CLASS_BODY() macro as part of the WriteClass function. This is the old way of defining the
	 * required elements for structs/classes. Uses of this should be swapped for the two part
	 * MY_CLASS_DEF/MY_CLASS_IMPL defined below.
	 */
	void WriteClassBody(const uLang::CClass& Class,
		FVniBlockWriter& HWriter,
		const FDefinitionInfo& Info,
		const FDefinitionInfo& SuperInfo) const;

	/**
	 * Writes out the MY_CLASS_DEF() macro as part of the WriteClass function. This contains the required header
	 * definitions for a Verse native class. The implementations are provided in the MY_CLASS_IMPL() macro.
	 */
	void WriteClassDef(const uLang::CClass& Class, 
		FVniBlockWriter& HWriter,
		const FDefinitionInfo& Info,
		const FDefinitionInfo& SuperInfo) const;

	/**
	 * Writes out the MY_CLASS_IMPL() macro as part of the WriteClass function. This contains the required
	 * implementations for a Verse native class. The definitions are provided in the MY_CLASS_DEF() macro.
	 */
	void WriteClassImpl(const uLang::CClass& Class, 
		FVniBlockWriter& HWriter,
		const FDefinitionInfo& Info,
		const FDefinitionInfo& SuperInfo) const;

	void WriteModuleDataMember(const uLang::CDataDefinition& DataMember);
	void WriteClassDataMember(const uLang::CDataDefinition& DataMember, const uLang::CClass& ClassContext, FVniBlockWriter& HasDataBlock, FVniBlockWriter& StaticAssertBlock);
	void WriteDataMember(const uLang::CDataDefinition& DataMember, const char* CppName, const uLang::CTypeBase* MemberType, ECppTypeContext CppTypeContext, 
		bool bIsNative, bool bIsNativeRepresentation, FVniBlockWriter& VniWriter, FVniBlockWriter& UhtWriter);
	bool WriteFunction(const FFunctionInfo& FunctionInfo);
	void WriteInterfaceFunctionHooks(const uLang::CClass* Interface, bool bWriteToUht);
	void WriteSuperInterfaceCoercions(const FDefinitionInfo& Info, const uLang::CClass* SuperInterface);
	void WriteInterfaces(const uLang::TArray<uLang::CClass*>& Interfaces, FVniBlockWriter& Writer);
	void WriteUhtBlocks(FVniBlockWriter& Writer);

	void WriteClassForward(const uLang::CClass* Class, FVniBlockWriter& HWriter);
	void WriteInterfaceForward(const uLang::CClass* Interface, FVniBlockWriter& HWriter);
	void WriteEnumerationForward(const uLang::CEnumeration* Enumeration, FVniBlockWriter& HWriter);
	void WriteForwardDeclarations(FVniBlockWriter& HWriter);
	void Reset();

	// Function pieces
	void WriteFunctionDecl(
		const FFunctionInfo& FunctionInfo,
		const uLang::CNominalType* ClassContext,
		FVniBlockWriter& StaticAssertBlock);
	void WriteFunctionUhtDecl(
		const FFunctionInfo& FunctionInfo,
		const uLang::CNominalType* ClassContext,
		bool bIsVirtual);
	void WriteFunctionReturn(
		const FFunctionInfo& FunctionInfo,
		const char* TrailingText,
		FVniBlockWriter& Writer,
		bool bIsNativeCallableFunction);
	void WriteFunctionDeclNameAndArgs(
		const FFunctionInfo& FunctionInfo,
		const uLang::CNominalType* ClassContext,
		FVniBlockWriter& Writer);
	void WriteFunctionCallable(
		const FFunctionInfo& FunctionInfo,
		EFunctionHookContext Context,
		const uLang::CClass* MaybeInterface,
		bool bWriteToUht);
    void WriteFunctionThunk(
		const FFunctionInfo& FunctionInfo,
		const uLang::CScope* Scope,
		const FVniBlockWriter& StaticAssertBlock);

	// Coroutine pieces
	void WriteCoroutineTask(const char* Name, const uLang::SSignature& Signature, bool bIsInstance, uLang::EExtensionFieldAccessorKind ExtensionFieldAccessorKind, FVniBlockWriter& TaskBlock);

	// Type util/helper methods
	bool WriteCppTypeStr(const uLang::CTypeBase* Type, ECppTypeContext CppContext, FVniBlockWriter& OutWriter, bool bIsNativeCallableFunction = false);
	bool WriteCppTupleTypeStr(const uLang::CTupleType* Tuple, FVniBlockWriter& OutWriter);
	bool WriteBraceInitializerStr(const uLang::CTypeBase* Type, FVniBlockWriter& OutWriter);
	bool WriteParamStr(uLang::CSymbol ParamName, const uLang::CTypeBase* ParamType, bool bHasValue, FVniBlockWriter& OutWriter);
	bool WriteParamMarshallingMacroStart(const uLang::CDataDefinition& Param, FVniBlockWriter& OutWriter);
	bool WriteParamMarshallingMacroStart(const uLang::CTypeBase* Type, FVniBlockWriter& OutWriter);
	bool WriteParamMarshallingMacro(const uLang::CDataDefinition& Param, FVniBlockWriter& OutWriter);
	template <typename TParamDefinitionIterator>
	TParamDefinitionIterator WriteParamMarshallingMacros(const uLang::CExpressionBase& Expression, TParamDefinitionIterator, FVniBlockWriter& OutWriter);
	const uLang::CTypeBase& GetFallibleReturnType(const uLang::CFunctionType& FunctionType) const;
	static uLang::CUTF8String GetDataMemberCppName(const uLang::CDataDefinition& DataMember, bool bIsNative);

	uLang::TSRef<uLang::CSemanticProgram> SemProgram;
	uLang::TArray<const uLang::CClass*> WorkingClassDependencies;
	uLang::TArray<const uLang::CEnumeration*> WorkingEnumDependencies;
	uLang::TArray<const uLang::CClass*> WorkingInterfaceDependencies;
	uLang::CUTF8String APIMacro;

	uLang::TMap<uLang::CSymbol, uLang::CUTF8String> GeneratedSymbolMap;

	uLang::CUTF8StringView GetRemappedParameterName(const uLang::CDataDefinition& Param);
	uLang::CUTF8StringView GetRemappedSymbolString(uLang::CSymbol Symbol);

	// Header blocks
	FVniBlockWriter DeclBlock;
	FVniBlockWriter DeclCallBlock;
	FVniBlockWriter ImplBlock;
	FVniBlockWriter UhtDeclBlock;
	FVniBlockWriter UhtPrivateDeclBlock;
	FVniBlockWriter UhtFunctionBlock;

	// CPP blocks
	FVniBlockWriter InterfaceBlock;
	FVniBlockWriter InteropBlock;
	FVniBlockWriter BindingBlock;
	FVniBlockWriter ThunkBlock;

	// Whether the BPVM is used to run Verse (if false, use VerseVM instead)
	bool bUseVerseBPVM = false;

	FDiagnosticsProxy& Diagnostics;

	FDefinitionInfoCache InfoCache;
};
