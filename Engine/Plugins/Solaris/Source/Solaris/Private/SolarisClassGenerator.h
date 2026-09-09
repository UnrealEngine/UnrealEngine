// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "SolarisAssemblerTypes.h" // for FSolarisScopeBindingData
#include "UObject/Field.h"
#include "UObject/GCObject.h"

#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Containers/SharedPointerArray.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Diagnostics/Glitch.h"

class UPackage;
class UClass;
namespace uLang { class CClass; class CFunction; class CEnumeration; class CScope; class CLogicalScope; class CModule; class CDataDefinition; class CAstNode; class CAstPackage; struct SBuildParams; }
class FSolarisRuntime;
class UStruct;
class UVerseClass;
class UVerseEnum;
class UVerseFunction;
class UVerseStruct;
enum class EVersePackageType : uint8;
struct FSolPropertyGenerator;
struct FSolarisSetCheckObject;

namespace Verse
{
enum class EAddInterfaceType : uint8;
struct FInitOrValidateUVerseEnum;
struct FInitOrValidateUVerseStruct;
struct FInitOrValidateUVerseClass;
class FPropertyGenerator;
struct FUObjectGenerator;
namespace Private::VersePropertyTypeTraits
{
struct FClassTraits;
struct FEnumerationTraits;
struct FFunctionTraits;
}
}

/**
 * Helper for generating UClasses from semantic classes -- handled in passes,
 * to account for out-of-order dependencies.
 */
class AUTORTFM_DISABLE FSolClassGenerator : public FGCObject
{
public:
	
	/** The name used for the self member of task classes, or the self parameter of struct init functions. */
	static const FName ContextSelfName;

	FSolClassGenerator(
		const uLang::TSRef<uLang::CSemanticProgram>& InProgram, 
		const TSharedPtr<FSolarisRuntime>& InRuntime, 
		const uLang::SBuildParams& InBuildParams,
		const uLang::TSRef<uLang::CDiagnostics>& OutDiagnostics, 
		Verse::FUObjectGenerator& OutUObjectGenerator);

	void AddReferencedObjects(FReferenceCollector&) override;

	virtual FString GetReferencerName() const override { return "SolClassGenerator"; }

	// Generate (or, for external packages, find) UClasses, UStructs, UEnums etc. for a given compilation unit
	// Return an unset optional to indicate failure (usually when a UClass/UStruct/UEnum is not found during link of an external package)
	TOptional<TArray<const uLang::CScope*>> GenerateUClassesForCompilationUnit(const uLang::CAstCompilationUnit* CompilationUnit, const uint32_t PackageRevision);

	const FSolarisScopeBindingData* FindBindingDataForScope(const uLang::CScope* Scope) const;
	FSolarisScopeBindingData* FindBindingDataForScope(const uLang::CScope* Scope)
	{
		return const_cast<FSolarisScopeBindingData*>(const_cast<const FSolClassGenerator*>(this)->FindBindingDataForScope(Scope));
	}

	FSolarisScopeBindingDataSimple* FindBindingDataForTuple(UPackage* Package, const uLang::CTupleType* SemanticTupleType) const;

	const FSolarisFunctionBindingData* FindBindingDataForFunction(const uLang::CFunction* SemanticFunction, const uLang::CScope* Scope) const
	{
		return FunctionBindingDatas.Find(FFunctionBindingKey{SemanticFunction, Scope});
	}
	FSolarisFunctionBindingData* FindBindingDataForFunction(const uLang::CFunction* SemanticFunction, const uLang::CScope* Scope)
	{
		return FunctionBindingDatas.Find(FFunctionBindingKey{SemanticFunction, Scope});
	}

	// Return any Verse function that has been mapped to a given UEFunction. Useful when we have a symbol ambiguity in code-gen.
	TArray<const uLang::CFunction*> GatherBoundFunctionsForUEFunction(const UFunction* UEFunction) const
	{
		TArray<const uLang::CFunction*> Result;
		for (const auto& Pair : FunctionBindingDatas)
		{
			if (Pair.Value.GetUEFunctionNullable() == UEFunction)
			{
				Result.Add(Pair.Key.Key);
			}
		}
		return Result;
	}
	const FSolarisEnumerationBindingData* FindBindingDataForEnum(const uLang::CEnumeration* SemanticEnum) const
	{
		return EnumBindingDatas.Find(SemanticEnum);
	}
	FSolarisEnumerationBindingData* FindBindingDataForEnum(const uLang::CEnumeration* SemanticEnum)
	{
		return EnumBindingDatas.Find(SemanticEnum);
	}

	bool AnyNewFunctionsGenerated() const { return bNewFunctionsGenerated; }

	UFunction* MakeSignatureFunction(UPackage*, const uLang::CAstNode* LocusExpr) const;

	FProperty* GeneratePropertyFromType(
		const FName& Name,
		const uLang::CTypeBase* Type,
		EPropertyFlags PropertyFlags,
		FFieldVariant Outer,
		const uLang::CAstNode* LocusExpr) const;

	FProperty* GeneratePropertyFromType(
		const uLang::CUTF8String& Name,
		const uLang::CUTF8String& CrcName,
		const uLang::CTypeBase* Type,
		EPropertyFlags PropertyFlags,
		FFieldVariant Outer,
		const uLang::CAstNode* LocusExpr) const;

	FProperty* FindPropertyForDataDef(const uLang::CDataDefinition& DataDef) const;
	FProperty* FindPropertyForDataDef(const uLang::CDataDefinition& DataDef, const FSolarisScopeBindingData* ClassBindingData) const;

	Verse::FUObjectGenerator& GetUObjectGenerator() const { return UObjectGenerator; }
	const uLang::TSRef<uLang::CDiagnostics>& GetDiagnostics() const { return Diagnostics; }
	const uLang::SBuildParams& GetBuildParams() const { return BuildParams; }

	void AddLinkDependencyOnFunction(const uLang::CDefinition* Function, UObject* Object) { LinkDependencyOnFunction.FindOrAdd(Function).Add(Object); }
	// The returned pointer is only valid until the next call to AddLinkDependencyOnFunction
	TSet<UObject*>* GetLinkDependencyOnFunction(const uLang::CDefinition* Function) { return LinkDependencyOnFunction.Find(Function); }
private:
	enum class EEnsure { Failure, Skipped, Processed };

	using FFunctionMap = TMap<FName, UVerseFunction*>;

	static bool ShouldGenerateUClassForModule(const uLang::CModule* Module, const uLang::CAstPackage* Package);
	UPackage* FindOrCreateUPackage(const uLang::CAstPackage* Package);
	void CreateDataProperty(FSolarisScopeBindingData* BindingData, const uLang::CDefinition* Definition, FSolPropertyGenerator& PropertyGenerator, const uLang::CDataDefinition* DataDefinition, bool bIsVirtual = false);
	void PopulateDataMembersFromInterfaces(FSolarisScopeBindingData* BindingData, const uLang::CClass* SemanticClass, const uLang::TArray<const uLang::CDataDefinition*>& ImmediateOverrides, FSolPropertyGenerator& PropertyGenerator, uLang::TArray<uLang::CClass*>& InheritedInterfaces, uLang::CClass* Interface);
	bool PopulateClassMembers(const uLang::CClass* SemanticClass, const uint32_t PackageRevision);
	bool PopulateDataMembersFromInterfaceInitializer(FSolarisScopeBindingData* ScopeBindingData, const uLang::CAstPackage* Package, const uLang::CClass* SemanticClass, const uLang::TArray<const uLang::CDataDefinition*>& ImmediateOverrides, uLang::TArray<uLang::CClass*>& InheritedInterfaces, uLang::CClass* Interface);
	bool PopulateInterfaceDataMemberInitializers(const uLang::CClass* SemanticInterface);
	bool PopulateClassDataMemberInitializers(const uLang::CClass* Class);
	bool PopulateDataMemberInitializers(const uLang::CScope* Scope);
	void ProcessOptionalAccessors(FSolarisScopeBindingData* ScopeBindingData, const uLang::CDataDefinition* DataMember);
	bool PopulateDataMemberInitializer(FSolarisScopeBindingData* ScopeBindingData, const uLang::CAstPackage* Package, const uLang::CDataDefinition* DataMember);
	bool PopulateInterfaceMembers(const uLang::CClass* SemanticInterface, const uint32_t PackageRevision);
	bool PopulateModuleMembers(const uLang::CModulePart* SemanticModule, const uint32_t PackageRevision);
	UFunction* FindOrGenerateFunctionForClass(const uLang::CFunction* SemanticFunction, const uLang::CScope* Scope, FSolarisScopeBindingData* OwningClassBindingData, const uint32_t PackageRevision, const FFunctionMap& UHTNativeFunctionMap);
	UFunction* FindOrGenerateFunctionFromFunction(const uLang::CFunction* SemanticFunction, FSolarisFunctionBindingData& FuncBindingData, FSolarisScopeBindingData* OwningClassBindingData, const FFunctionMap& UHTNativeFunctionMap);
	UFunction* FindOrCreateClassFunction(UClass* UeClass, FName InitFunctionName);
	bool FindOrCreateInitFunctionForCDO(FSolarisScopeBindingData* ScopeBindingData);
	bool FindOrCreateBlockFunctionForInstance(FSolarisScopeBindingData* ScopeBindingData);
	bool FindOrCreateInitFunctionForInstance(FSolarisScopeBindingData* ScopeBindingData);
	bool FindOrCreateFactoryFunctionsForStruct(FSolarisScopeBindingData* ScopeBindingData, UClass* ModuleClass);
	bool FindOrCreateInitFunctionForStruct(FSolarisScopeBindingData* ScopeBindingData, UClass* ModuleClass);
	void LinkClassHierarchy(const uLang::CClass* SemanticClass);
	void LinkSuperClass(Verse::FInitOrValidateUVerseClass& InitOrValidate, const FSolarisScopeBindingDataSimple* SuperBindingData);
	void LinkInterfaceHierarchy(const uLang::CClass* Interface);
	void LinkSuperInterface(Verse::FInitOrValidateUVerseClass& InitOrValidate, const uLang::CClass* SuperInterface, Verse::EAddInterfaceType InterfaceType);
	void LinkFunction(FSolarisFunctionBindingData& FunctionBindingData);
	void AppendLinkerGlitch(const char* SymbolName, const char* TypeName, const uLang::CAstNode* DefinitionAstNode) const;
	static FFunctionMap CollectUHTNativeFunctions(const FSolarisScopeBindingData* BindingData);
	bool ValidateFunction(const uLang::CFunction* SemanticFunction, FName MangledName, const uLang::CAstNode* FunctionLocusExpr, const uLang::SSignature& Signature, 
		const uLang::CTypeBase* FallibleResultType, FSolarisScopeBindingData* OwningClassBindingData, const FFunctionMap& UHTNativeFunctionMap);
	bool ValidateFunctionParameter(const uLang::CFunction* SemanticFunction, FSolarisScopeBindingData* OwningClassBindingData, const uLang::CTypeBase* ArgType, const FProperty* FunctionProperty, int ArgCount) const;

	// Given a semantic type, go through the process or checking for existing instances, import_as, and finally creating new UE types as needed
	template<typename UEType, typename ULangSemanticType>
	EEnsure FindOrCreateType(const ULangSemanticType* SemanticType);

	// Find an existing type or create a new one.  Such things as external module checks and import_as checks are not done
	template<typename UEType, typename BindingDataType, typename ULangSemanticType>
	EEnsure FindOrCreateType(BindingDataType* BindingData, const ULangSemanticType* SemanticType, UPackage* ClassPackage, const TCHAR* ClassName, UEType*& OutType) const;

	template<typename UEType>
	bool ImportAsResolve(FSolarisScopeBindingDataBase<UEType>& BindingData, const uLang::CDefinition* Definition, const uLang::CScope* Scope, const uLang::CScope* ParametricScope);

	// For the three UE types (enum, struct, class), do initialization, verification, and binding data population
	template<typename ULangSemanticType>
	void Prepare(const Verse::FInitOrValidateUVerseClass& InitOrValidate, const ULangSemanticType* SemanticType, const uLang::CAstNode* AstNode);
	template<typename ULangSemanticType>
	void Prepare(const Verse::FInitOrValidateUVerseStruct& InitOrValidate, const ULangSemanticType* SemanticType, const uLang::CAstNode* AstNode);
	template<typename ULangSemanticType>
	void Prepare(const Verse::FInitOrValidateUVerseEnum& InitOrValidate, const ULangSemanticType* SemanticType, const uLang::CAstNode* AstNode);

	// Common operation for all three types such as name redirects and native bound checks.
	template<typename UEType, typename BindingDataType, typename ULangSemanticType>
	EEnsure CommonPrepare(BindingDataType* BindingData, const ULangSemanticType* SemanticType, UEType* VerseType);

	// Create new binding for the given semantic types.  Same name to allow for generic algorithms
	FSolarisScopeBindingData& CreateBindingData(const uLang::CModulePart* SemanticModule);
	FSolarisScopeBindingData& CreateBindingData(const uLang::CClass* SemanticType);
	FSolarisEnumerationBindingData& CreateBindingData(const uLang::CEnumeration* SemanticEnum);

	TObjectPtr<UScriptStruct> DummyStruct;

	const uLang::TSRef<uLang::CSemanticProgram> SemanticProgram;
	const TSharedPtr<FSolarisRuntime>& TargetRuntime;
	const uLang::SBuildParams& BuildParams;
	const uLang::TSRef<uLang::CDiagnostics>& Diagnostics;
	Verse::FUObjectGenerator& UObjectGenerator;

	using FFunctionBindingKey = TPair<const uLang::CFunction*, const uLang::CScope*>;

	struct FSolarisTupleBindingData
	{
		FSolarisScopeBindingDataSimple* BindingData = nullptr;
		TUniquePtr<FSolarisScopeBindingDataSimple> OwnedBindingData; // Only used with version 32 and below
	};

	struct FPackageInfo
	{
		UClass* SignatureFunctionOuter{nullptr};
		TMap<const uLang::CTupleType*, FSolarisTupleBindingData> TuplePtrBindingDatas;
		TMap<FString, TUniquePtr<FSolarisScopeBindingDataSimple>> TupleNameBindingDatas;
	};
	mutable TMap<const UPackage*, FPackageInfo> PackageInfoMap;

	TMap<const uLang::CScope*, FSolarisScopeBindingData> ScopeBindingDatas;
	TMap<FFunctionBindingKey, FSolarisFunctionBindingData> FunctionBindingDatas;
	TMap<const uLang::CEnumeration*, FSolarisEnumerationBindingData> EnumBindingDatas;
	
	TMap<const uLang::CDefinition*, TSet<UObject*>> LinkDependencyOnFunction;

	const uLang::CClass* GenericTaskClass = nullptr;
	FSolarisScopeBindingData* GenericTaskClassBinding = nullptr;
	bool bNewFunctionsGenerated = false;
	bool bCurrentCompilationUnitIsExternal = false;
	bool bCurrentCompilationUnitAllowsNative = false;
	bool bCurrentPackageCreated = false;

	friend class Verse::FPropertyGenerator;
	friend struct Verse::Private::VersePropertyTypeTraits::FClassTraits;
	friend struct Verse::Private::VersePropertyTypeTraits::FEnumerationTraits;
	friend struct Verse::Private::VersePropertyTypeTraits::FFunctionTraits;
};
