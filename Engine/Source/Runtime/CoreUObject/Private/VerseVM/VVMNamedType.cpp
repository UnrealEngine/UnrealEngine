// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMNamedType.h"
#include "UObject/Class.h"
#include "UObject/CoreRedirects.h"
#include "VerseVM/VVMArray.h"
#include "VerseVM/VVMPackage.h"
#include "VerseVM/VVMProgram.h"
#include "VerseVM/VVMValuePrinting.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VNamedType)

template <typename TVisitor>
void VNamedType::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(Package, TEXT("Package"));
	Visitor.Visit(RelativePath, TEXT("RelativePath"));
	Visitor.Visit(BaseName, TEXT("BaseName"));
	Visitor.Visit(AttributeIndices, TEXT("AttributeIndices"));
	Visitor.Visit(Attributes, TEXT("Attributes"));
	Visitor.Visit(AssociatedUEType, TEXT("AssociatedUEType"));
}

VNamedType::VNamedType(FAllocationContext Context, VEmergentType* EmergentType, VPackage* InPackage, VArray* InRelativePath, VArray* InBaseName, VArray* InAttributeIndices, VArray* InAttributes, UField* InImportType, bool bInNativeBound)
	: VType(Context, EmergentType)
	, Package(Context, InPackage)
	, RelativePath(Context, InRelativePath)
	, BaseName(Context, InBaseName)
	, AttributeIndices(Context, InAttributeIndices)
	, Attributes(Context, InAttributes)
	, bNativeBound(bInNativeBound)
{
	if (InImportType != nullptr)
	{
		AssociatedUEType.Set(Context, InImportType);
		Package->NotifyUsedImport(Context, this);
	}
}

void VNamedType::AppendToStringImpl(FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth)
{
	Builder.Append(Format == EValueStringFormat::JSON ? UTF8TEXT("\"") : UTF8TEXT(""));
	AppendQualifiedName(Builder);
	Builder.Append(Format == EValueStringFormat::JSON ? UTF8TEXT("\"") : UTF8TEXT(""));
}

void VNamedType::AppendQualifiedName(FUtf8StringBuilderBase& Builder) const
{
	Builder << "(";
	Builder << Package->GetRootPath().AsStringView();
	if (FUtf8StringView Path = RelativePath->AsStringView(); !Path.IsEmpty())
	{
		Builder << "/";
		Builder << Path;
	}
	Builder << ":)";
	Builder << BaseName->AsStringView();
}

void VNamedType::AppendMangledName(FUtf8StringBuilderBase& Builder) const
{
	if (FUtf8StringView Path = RelativePath->AsStringView(); !Path.IsEmpty())
	{
		int32 Slash;
		while (Path.FindChar(UTF8CHAR('/'), Slash))
		{
			Builder << Path.Left(Slash);
			Builder << "_";
			Path.RightChopInline(Slash + 1);
		}
		Builder << Path;
		Builder << "_";
	}
	Builder << BaseName->AsStringView();
}

void VNamedType::AddRedirect(ECoreRedirectFlags Kind)
{
#if WITH_EDITORONLY_DATA
	// Verse previously put each individual content and asset class in its own package.
	// Redirect their old names to support uncooked data that was authored using them.

	FUtf8StringView VersePackageName = Package->GetName().AsStringView();

	EVersePackageType PackageType;
	TUtf8StringBuilder<Verse::Names::DefaultNameLength> PackageName = Verse::Names::GetUPackagePath(VersePackageName, &PackageType);
	if (PackageType != EVersePackageType::VNI)
	{
		TUtf8StringBuilder<Verse::Names::DefaultNameLength> MangledName;
		AppendMangledName(MangledName);

		// Redirect the package "/<plugin_name>/_Verse[/Assets]/<mangled_name>" to "/<plugin_name>/_Verse[/Assets]".
		TUtf8StringBuilder<Verse::Names::DefaultNameLength> OldName(InPlace, PackageName, '/', MangledName);
		TUtf8StringBuilder<Verse::Names::DefaultNameLength> NewName(InPlace, PackageName);
		Package->AddRedirect(FCoreRedirect(ECoreRedirectFlags::Type_Package, FString(OldName), FString(NewName)));

		// Redirect the type "<old_package>.<name>" to "<new_package>.<mangled_name>".
		OldName << '.' << GetBaseName().AsStringView();
		NewName << '.' << MangledName;
		Package->AddRedirect(FCoreRedirect(Kind, FString(OldName), FString(NewName)));
	}
#endif
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
