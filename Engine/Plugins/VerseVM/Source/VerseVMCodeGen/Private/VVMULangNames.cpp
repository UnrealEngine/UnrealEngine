// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VVMULangNames.h"
#include "ULangUEUtils.h"
#include "UObject/CoreRedirects.h"
#include "UObject/Package.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMPackageName.h"
#include "VerseVM/VVMPackageTypes.h"
#include "uLang/Diagnostics/Diagnostics.h"
#include "uLang/Diagnostics/Glitch.h"
#include "uLang/Semantics/Expression.h"
#include "uLang/Semantics/DataDefinition.h"
#include "uLang/Semantics/SemanticClass.h"
#include "uLang/Semantics/SemanticFunction.h"
#include "uLang/Semantics/SemanticScope.h"
#include "uLang/Semantics/SemanticTypes.h"
#include "uLang/Semantics/TypeAlias.h"

namespace Verse::Names
{

FName GetTruncatedFName(uLang::CDiagnostics* Diagnostics, const uLang::CAstNode* LocusExpr, FStringView Name)
{
	if (Diagnostics != nullptr)
	{
		if (Name.Len() >= NAME_SIZE)
		{
			Diagnostics->AppendGlitch(uLang::EDiagnostic::ErrSemantic_TooLongIdentifier, LocusExpr);
			Name.LeftInline(NAME_SIZE - 1); // Brutal truncation to make it possible to continue
		}
	}
	return FName(Name);
}

FName VersePropToUEFName(uLang::CDiagnostics* Diagnostics, const uLang::CAstNode* LocusExpr, const uLang::CUTF8StringView& VerseName, const uLang::CUTF8StringView& CrcVerseName, bool* bWasVerseName /* = nullptr */)
{
	// Non-FName names are mangled
	FString UEName = VersePropToUEName(FULangConversionUtils::ULangStrToFString(VerseName), FULangConversionUtils::ULangStrToFString(CrcVerseName), bWasVerseName);
	return GetTruncatedFName(Diagnostics, LocusExpr, UEName);
}

FName VersePropToUEFName(uLang::CDiagnostics* Diagnostics, const uLang::CAstNode* LocusExpr, const uLang::CUTF8StringView& VerseName, bool* bWasVerseName /* = nullptr */)
{
	return VersePropToUEFName(Diagnostics, LocusExpr, VerseName, VerseName, bWasVerseName);
}

// This version of the method above will not generate any diagnostics if the name gets truncated.
FName VersePropToUEFName(const uLang::CUTF8StringView& VerseName, const uLang::CUTF8StringView& CrcVerseName, bool* bWasVerseName /* = nullptr */)
{
	return VersePropToUEFName(nullptr, nullptr, VerseName, CrcVerseName, bWasVerseName);
}

FName VersePropToUEFName(const uLang::CUTF8StringView& VerseName, bool* bWasVerseName /* = nullptr */)
{
	return VersePropToUEFName(nullptr, nullptr, VerseName, VerseName, bWasVerseName);
}

FName VerseFuncToUEFName(uLang::CDiagnostics* Diagnostics, const uLang::CAstNode* LocusExpr, const uLang::CUTF8StringView& VerseName)
{
	FString UEName = VerseFuncToUEName(FULangConversionUtils::ULangStrToFString(VerseName));
	return GetTruncatedFName(Diagnostics, LocusExpr, UEName);
}

FName VerseFuncToUEFName(const uLang::CUTF8StringView& VerseName)
{
	return VerseFuncToUEFName(nullptr, nullptr, VerseName);
}

static void GetInterfacePropertyRedirects(const uLang::CUTF8String& OldInterfacePath, const uLang::CClass& Interface, TArray<FCoreRedirect>& OutRedirects)
{
	for (const uLang::CDataDefinition* DataMember : Interface.GetDefinitionsOfKind<uLang::CDataDefinition>())
	{
		// Names are taken from the generic prototype definition, not from instantiated copies of the member (e.g. for parametric interfaces).
		const uLang::CDataDefinition& PrototypeMember = *DataMember->GetPrototypeDefinition();

		// Inherited members are not affected, as they take their name from the base definition.
		if (DataMember->GetBaseOverriddenDefinition().GetPrototypeDefinition() != &PrototypeMember)
		{
			continue;
		}

		// Example: If we have the following interface and alias:
		//    new_iface := interface { Value:int = 0 }   # declared in /NewPath
		//    old_iface := (/NewPath:)new_iface          # declared in /OldPath
		// then we need the following redirect:
		//    __verse_0x<CRC of "(/OldPath/old_iface:)Value">_Value -> __verse_0x<CRC of "(/NewPath/new_iface:)Value">_Value
		const FString VerseName = FULangConversionUtils::ULangStrToFString(PrototypeMember.AsNameStringView());
		const uLang::CUTF8String OldCrcName("(%s:)%s", OldInterfacePath.AsCString(), PrototypeMember.AsNameCString());
		OutRedirects.Emplace(
			ECoreRedirectFlags::Type_Property,
			VersePropToUEName(VerseName, FULangConversionUtils::ULangStrToFString(OldCrcName)),
			VersePropToUEName(VerseName, FULangConversionUtils::ULangStrToFString(uLang::GetCrcNameString(PrototypeMember))));
	}
}

void GetInterfaceAliasPropertyRedirects(const uLang::CTypeAlias& TypeAlias, TArray<FCoreRedirect>& OutRedirects)
{
	const uLang::CClass* Interface = TypeAlias.GetType() ? TypeAlias.GetType()->GetNormalType().AsNullable<uLang::CClass>() : nullptr;
	if (!Interface || !Interface->IsInterface())
	{
		return;
	}

	GetInterfacePropertyRedirects(TypeAlias.GetPath('/', uLang::EPathMode::PrefixSeparator), *Interface, OutRedirects);
}

void GetInterfaceForwarderPropertyRedirects(const uLang::CFunction& Function, TArray<FCoreRedirect>& OutRedirects)
{
	const uLang::CFunctionType* FunctionType = Function._Signature.GetFunctionType();
	if (!FunctionType)
	{
		return;
	}

	const uLang::CTypeType* ReturnTypeType = FunctionType->GetReturnType().GetNormalType().AsNullable<uLang::CTypeType>();
	if (!ReturnTypeType || !ReturnTypeType->PositiveType())
	{
		return;
	}

	const uLang::CClass* Interface = ReturnTypeType->PositiveType()->GetNormalType().AsNullable<uLang::CClass>();
	if (!Interface || !Interface->IsInterface())
	{
		return;
	}

	// Skip the real definition and only consider forwarders:
	//    new_iface(t:type) := interface { Value:t } # the real definition
	//    old_iface(t:type) := new_iface(t)          # a forwarder
	// The real definition returns its own interface, whose type function is Function itself.
	const uLang::CScope& InterfaceTypeFunctionScope = Interface->_Generalized->GetParametricTypeScope();
	if (&InterfaceTypeFunctionScope == &Function)
	{
		return;
	}

	// The path of a parametric interface's members is the path of its type function (see CScope::GetScopePath), so the
	// forwarder's path is the old interface path.
	GetInterfacePropertyRedirects(Function.GetScopePath('/', uLang::EPathMode::PrefixSeparator), *Interface, OutRedirects);
}

} // namespace Verse::Names