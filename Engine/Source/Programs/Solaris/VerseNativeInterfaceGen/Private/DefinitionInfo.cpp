// Copyright Epic Games, Inc. All Rights Reserved.

#include "DefinitionInfo.h"
#include "uLang/Common/Algo/AnyOf.h"
#include "uLang/Common/Text/CppMangling.h"
#include "uLang/Common/Text/StringUtils.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Semantics/SemanticClass.h"
#include "uLang/Semantics/SemanticEnumeration.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Semantics/SemanticTypes.h"

extern bool IsIncompleteType(const uLang::CTypeBase& Type);

namespace
{
constexpr const char* ModuleClassSuffix = "_module_impl";
constexpr const char* RootModuleClassName = "_Root"; // Keep in sync with RootModuleClassName in VVMPackageName.h

static uLang::CUTF8String GetPackageCppModuleName(const uLang::CAstPackage* Package)
{
	uLang::CUTF8StringView PackageName = Package->_Name;
	int LastFound = PackageName.Find("/");
	return LastFound != uLang::IndexNone ? PackageName.SubViewTrimBegin(LastFound + 1) : "";
}
}

const uLang::CScope& GetScope(const uLang::CClass& Definition)
{
	return Definition.GetParametricTypeScope();
}

const uLang::CScope& GetScope(const uLang::CEnumeration& Definition)
{
	return Definition;
}

const uLang::CScope& GetScope(const uLang::CModule& Definition)
{
	return Definition;
}

const uLang::CScope& GetScope(const uLang::CModulePart& Definition)
{
	return *Definition.GetModule();
}

FDefinitionInfoCache::FDefinitionInfoCache(uLang::TSRef<uLang::CSemanticProgram> InSemProgram)
	: SemProgram(InSemProgram)
{
	UObjectInfo.CppName = "UObject";
	UObjectInfo.ImportName = "UObject";
	FinalizeInfo(UObjectInfo, false);
}

template<typename DefinitionType>
void FDefinitionInfoCache::FillImportInfo(const DefinitionType& Definition, FDefinitionInfo& Info)
{
	using namespace uLang;

	const CScope& Scope = GetScope(Definition);

	// Try to fetch the @import_as attribute value first.  We need this regardless of VNI being enabled or not.
	uLang::TOptional<CUTF8String> MaybeImportPath;
	if (const CClass* ImportAsAttribute = SemProgram->_import_as_attribute.Get())
	{
		MaybeImportPath = Scope.ScopeAsDefinition()->GetAttributes().GetAttributeTextValue(ImportAsAttribute, *SemProgram);
		if (MaybeImportPath.IsSet())
		{
			// String doesn't contain the expected package path and import name.  This should be an error.
			CUTF8StringView UePkgPath, ImportName;
			if (!SplitString(MaybeImportPath.GetValue().AsCString(), static_cast<UTF8Char>('.'), UePkgPath, ImportName, /*bReverse =*/true))
			{
				Info.ImportType = EImportType::Script;
				Info.ImportName = CUTF8String();
				return;
			}

			// If the package name doesn't have the '*', then just use the import name as is
			if (UePkgPath != "/*")
			{
				Info.ImportType = EImportType::Script;
				Info.ImportName = ImportName;
				return;
			}

			// Remove the UE package path since non-UHT @import_as has already been handled
			MaybeImportPath = CUTF8String(ImportName);
		}
	}

	// If we didn't get an @import_as
	if (!MaybeImportPath.IsSet())
	{

		// If VNI is enabled, then this is not an import
		if (Definition.GetPackage()->_bEnableVNI)
		{
			return;
		}

		// If this isn't native (it should always be), then this is not an import
		if constexpr (std::is_same_v<DefinitionType, CClass>)
		{
			if (!Definition.IsNative())
			{
				return;
			}
		}
		if constexpr (std::is_same_v<DefinitionType, CEnumeration>)
		{
			if (!Definition.IsNative())
			{
				return;
			}
		}

		// Try to fetch the cpp_name
		if (const CClass* CppNameAttribute = SemProgram->_cpp_name_attribute.Get())
		{
			MaybeImportPath = Scope.ScopeAsDefinition()->GetAttributes().GetAttributeTextValue(CppNameAttribute, *SemProgram);
		}
	}

	// Fetch the import name
	CUTF8String ImportNameStr = MaybeImportPath.IsSet() ? *MaybeImportPath : CUTF8String("");
	CUTF8StringView ImportName = ImportNameStr.ToStringView();

	// If the import name starts with a namespace, then extract that
	int StartIndex = 0;
	for (;;)
	{
		int NamespaceIndex = ImportName.SubViewTrimBegin(StartIndex).Find("::");
		if (NamespaceIndex == uLang::EIndex::IndexNone)
		{
			break;
		}
		StartIndex = StartIndex + NamespaceIndex + 2;
	}
	if (StartIndex > 0)
	{
		Info.ImportNamespace = ImportName.SubViewBegin(StartIndex - 2);
		ImportName = ImportName.SubViewTrimBegin(StartIndex);
	}

	Info.ImportType = EImportType::Verse;
	Info.ImportName = ImportName;
	return;
}

template <typename DefinitionType>
const FDefinitionInfo& FDefinitionInfoCache::GetInfoInternal(const DefinitionType& Definition, uLang::TMap<const DefinitionType*, uLang::TUPtr<FDefinitionInfo>>& Cache)
{
	using namespace uLang;

	uLang::TKeyValuePair<const DefinitionType*, TUPtr<FDefinitionInfo>>& Pair = Cache.FindOrInsert(&Definition);
	if (!Pair._Value)
	{
		Pair._Value.SetNew();
		FDefinitionInfo& Info = *Pair._Value;

		const CScope& Scope = GetScope(Definition);

		Info.VerseName = Scope.GetScopeName().AsString();

		FillImportInfo(Definition, Info);
		if (Info.IsImported())
		{
			Info.CppName = Info.ImportName;
			Info.CppNamespace = Info.ImportNamespace;
		}
		else
		{
			if constexpr (std::is_same_v<DefinitionType, CEnumeration>)
			{
				// not in a namespace
				Info.CppName = CUTF8String("E") + Info.VerseName;
			}
			else if constexpr (std::is_same_v<DefinitionType, CModulePart> || std::is_same_v<DefinitionType, CModule>)
			{
				Info.CppNamespace = "verse";
				Info.CppName = GetPackageCppModuleName(Definition.GetPackage()) + "_" + Definition.GetScopePath('_', CScope::EPathMode::Default).Replace(".", "_") + ModuleClassSuffix;
			}
			else
			{
				Info.CppNamespace = "verse";
				Info.CppName = Info.VerseName;
			}

			// Fatch the cpp_name attribute for things that aren't imported.  This overrides other CppName settings.
			if (const CClass* CppNameAttrClass = SemProgram->_cpp_name_attribute.Get())
			{
				uLang::TOptional<CUTF8String> MaybeCppName = Scope.ScopeAsDefinition()->GetAttributes().GetAttributeTextValue(CppNameAttrClass, *SemProgram);
				if (MaybeCppName.IsSet())
				{
					const CUTF8String& CppName = *MaybeCppName;
					if (CppName.IsFilled())
					{
						Info.CppName = CppName;
						Info.CppNamespace = "verse";
					}
				}
			}

			// Simulate an import name.  This is used only when generating UHT samples
			Info.ImportName = Info.CppName;
			Info.ImportNamespace = Info.CppNamespace;
		}

		if constexpr (std::is_same_v<DefinitionType, CModulePart> || std::is_same_v<DefinitionType, CModule>)
		{
			Info.MangledVerseName = Definition.GetScopePath('_', CScope::EPathMode::PackageRelative);
			if (Info.MangledVerseName.IsEmpty())
			{
				Info.MangledVerseName = RootModuleClassName;
				Info.bIsRootModule = true;
			}
		}
		else
		{
			Info.MangledVerseName = Scope.GetScopePath('_', CScope::EPathMode::PackageRelative);
		}
		Info.DecoratedVerseName = CUTF8String("(%s:)%s", *Scope.GetParentScope()->GetScopePath('/', CScope::EPathMode::PrefixSeparator), Info.VerseName.AsCString());

		bool bIsInterface = false;
		if constexpr (std::is_same_v<DefinitionType, CClass>)
		{
			bIsInterface = Definition.IsInterface();
		}
		FinalizeInfo(Info, bIsInterface);
	}

	return *Pair._Value;
}

void FDefinitionInfoCache::FinalizeInfo(FDefinitionInfo& Info, bool bIsInterface)
{
	using namespace uLang;

	Info.CppNameUpper = ToUpper(Info.CppName);

	// For things that aren't interfaces, the names and the interface names (IName) match. In general, for these types the
	// interface names shouldn't ever need to be used.
	CUTF8String CppIName = Info.CppName;
	if (!bIsInterface)
	{
		Info.ImportIName = Info.ImportName;
	}

	// For interface types, we have to "guess" what the interface name is based on the type
	else
	{
		if (Info.ImportType != EImportType::Verse)
		{
			Info.ImportIName = CUTF8String("I%s__Proxy", Info.ImportName.AsCString());
		}
		else if (Info.CppName.ToStringView().StartsWith("U"))
		{
			Info.ImportIName = CUTF8String("I%s__Proxy", Info.ImportName.AsCString() + 1);
			CppIName = Info.ImportIName;
		}
		else
		{
			Info.ImportIName = CUTF8String("I%s__Proxy", Info.ImportName.AsCString());
			CppIName = Info.ImportIName;
		}
	}

	Info.QualifiedCppName = CUTF8String("%s::%s", Info.CppNamespace.AsCString(), Info.CppName.AsCString());
	Info.QualifiedCppIName = CUTF8String("%s::%s", Info.CppNamespace.AsCString(), CppIName.AsCString());
	Info.QualifiedImportName = CUTF8String("%s::%s", Info.ImportNamespace.AsCString(), Info.ImportName.AsCString());
	Info.QualifiedImportIName = CUTF8String("%s::%s", Info.ImportNamespace.AsCString(), Info.ImportIName.AsCString());
}

const FDefinitionInfo& FDefinitionInfoCache::GetInfo(const uLang::CClass& Type)
{ 
	return GetInfoInternal(Type, ClassCache); 
}

const FDefinitionInfo& FDefinitionInfoCache::GetInfo(const uLang::CEnumeration& Type)
{
	return GetInfoInternal(Type, EnumerationCache);
}

const FDefinitionInfo& FDefinitionInfoCache::GetInfo(const uLang::CModulePart& Type)
{
	return GetInfoInternal(Type, ModulePartCache); 
}

const FDefinitionInfo& FDefinitionInfoCache::GetInfo(const uLang::CNominalType& NominalType)
{
	if (const uLang::CClass* Class = NominalType.GetNormalType().AsNullable<uLang::CClass>())
	{
		return GetInfo(*Class);
	}
	if (const uLang::CEnumeration* Enumeration = NominalType.GetNormalType().AsNullable<uLang::CEnumeration>())
	{
		return GetInfo(*Enumeration);
	}
	if (const uLang::CModule* Module = NominalType.GetNormalType().AsNullable<uLang::CModule>())
	{
		return GetInfo(*Module);
	}
	return EmptyInfo;
}

const FDefinitionInfo& FDefinitionInfoCache::GetSuperClassInfo(const uLang::CClass& Class)
{
	return Class._Superclass != nullptr ? GetInfo(*Class._Superclass) : UObjectInfo;
}

const uLang::CTypeBase& FDefinitionInfoCache::GetFallibleReturnType(const uLang::CFunctionType& FunctionType) const
{
	const uLang::CTypeBase& ReturnType = FunctionType.GetReturnType();
	if (FunctionType.GetEffects()[uLang::EEffect::decides])
	{
		return SemProgram->GetOrCreateOptionType(&ReturnType);
	}
	return ReturnType;
}

const FFunctionInfo& FDefinitionInfoCache::GetInfo(const uLang::CFunction& Function)
{
	using namespace uLang;

	uLang::TKeyValuePair<const CFunction*, TUPtr<FFunctionInfo>>& Pair = FunctionCache.FindOrInsert(&Function);
	if (Pair._Value)
	{
		return *Pair._Value;
	}

	const CFunction* BaseOverriddenFunction = Function.GetBaseOverriddenDefinition().GetPrototypeDefinition();
	const CDefinition* PrototypeFunction = Function.GetPrototypeDefinition();

	Pair._Value.SetNew();
	FFunctionInfo& Info = *Pair._Value;
	Info.Function = &Function;
	Info.BaseOverriddenInfo = BaseOverriddenFunction != &Function ? &GetInfo(*BaseOverriddenFunction) : &Info;
	Info.Signature = &BaseOverriddenFunction->_Signature;
	Info.ResultType = &GetFallibleReturnType(*Info.Signature->GetFunctionType());
	Info.bResultIsIncompleteType = IsIncompleteType(*Info.ResultType);
	Info.bDecides = Info.Signature->GetEffects()[EEffect::decides];
	Info.bSuspends = Info.Signature->GetEffects()[EEffect::suspends];
	Info.bEffectful = Info.Signature->GetEffects().HasAny(~EffectSets::Converges) && !PrototypeFunction->HasAttributeClass(SemProgram->_vmNoEffectToken, *SemProgram);
	Info.bWrites = Info.Signature->GetEffects()[EEffect::writes];
	Info.bNoRollback = Info.Signature->GetEffects()[EEffect::no_rollback];
	Info.bAlwaysOpen = PrototypeFunction->HasAttributeClass(SemProgram->_rtfmAlwaysOpen, *SemProgram);
	Info.bNative = PrototypeFunction->HasAttributeClass(SemProgram->_nativeClass, *SemProgram);
	Info.bNativeCall = PrototypeFunction->HasAttributeClass(SemProgram->_nativeCallClass, *SemProgram);

	Info.VerseName = Function.AsNameStringView();
	Info.DecoratedVerseName = Function.GetDecoratedName();
	Info.MangledVerseName = uLang::CppMangling::Mangle(Info.DecoratedVerseName);

	// Extension methods creates function names that can not be used in C++,
	// e.g., operator'.FunctionName' 
	if (SemProgram->_IntrinsicSymbols.IsOperatorOpName(Function.GetName()) || SemProgram->_IntrinsicSymbols.IsPrefixOpName(Function.GetName()))
	{
		Info.CppName = uLang::CppMangling::Mangle(Function.AsNameStringView());
	}
	else
	{
		Info.CppName = Info.VerseName;
	}
	return Info;
}

