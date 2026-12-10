// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Serialization/PublicExportHash.h"

#include "Containers/Array.h"
#include "Hash/CityHash.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Char.h"
#include "Misc/PackagePath.h"
#include "Misc/StringBuilder.h"
#include "Templates/Casts.h"
#include "UObject/Object.h"
#include "UObject/Package.h"

namespace UE::PublicExportHash
{

static void AppendLowerCase(FName Name, FStringBuilderBase& Out)
{
	const int32 Start = Out.Len();
	Out << Name;
	for (TCHAR& Char : MakeArrayView(Out.GetData() + Start, Out.Len() - Start))
	{
		Char = TChar<TCHAR>::ToLower(Char);
	}
}

/** Appends the names from the outermost in, the first after FirstSeparator and each following name after '/' */
static void AppendNames(TConstArrayView<FName> InnermostFirstNames, TCHAR FirstSeparator, FStringBuilderBase& Out)
{
	TCHAR Separator = FirstSeparator;
	for (int32 NameIndex = InnermostFirstNames.Num() - 1; NameIndex >= 0; --NameIndex)
	{
		Out << Separator;
		AppendLowerCase(InnermostFirstNames[NameIndex], Out);
		Separator = TEXT('/');
	}
}

/** Returns the name of the package that holds an import or export */
static FName GetHoldingPackageName(TConstArrayView<FObjectImport> Imports, FName PackageName, FPackageIndex Index)
{
	while (Index.IsImport())
	{
		const FObjectImport& Import = Imports[Index.ToImport()];
		if (Import.HasPackageName())
		{
			return Import.GetPackageName();
		}
		if (Import.OuterIndex.IsNull())
		{
			return Import.ObjectName;
		}
		Index = Import.OuterIndex;
	}
	return PackageName;
}

void AppendKey(TConstArrayView<FObjectImport> Imports, TConstArrayView<FObjectExport> Exports, FName PackageName, FPackageIndex Index, FStringBuilderBase& OutKey)
{
	if (Index.IsNull())
	{
		return;
	}
	if (Index.IsImport())
	{
		const FObjectImport& Import = Imports[Index.ToImport()];
		if (!Import.HasPackageName() && Import.OuterIndex.IsNull())
		{
			// A package has no key
			return;
		}
	}

	const FName HoldingPackageName = GetHoldingPackageName(Imports, PackageName, Index);

	// The names of the objects stored in the package that holds the object, up to an outer stored in another package
	TArray<FName, TInlineAllocator<64>> Names;
	FPackageIndex OuterInOtherPackage;
	while (!Index.IsNull())
	{
		if (Index.IsExport())
		{
			const FObjectExport& Export = Exports[Index.ToExport()];
			Names.Add(Export.ObjectName);
			Index = Export.OuterIndex;
			if (Index.IsImport() && GetHoldingPackageName(Imports, PackageName, Index) != HoldingPackageName)
			{
				OuterInOtherPackage = Index;
				break;
			}
		}
		else
		{
			const FObjectImport& Import = Imports[Index.ToImport()];
			if (Import.HasPackageName())
			{
				Names.Add(Import.ObjectName);
				Index = Import.OuterIndex;
				if (!Index.IsNull() && GetHoldingPackageName(Imports, PackageName, Index) != HoldingPackageName)
				{
					OuterInOtherPackage = Index;
					break;
				}
				continue;
			}
			if (Import.OuterIndex.IsNull())
			{
				// The package that holds the objects
				break;
			}
			Names.Add(Import.ObjectName);
			Index = Import.OuterIndex;
		}
	}
	if (!OuterInOtherPackage.IsNull())
	{
		FName OuterPackageName = PackageName;
		for (FPackageIndex Cur = OuterInOtherPackage; !Cur.IsNull(); )
		{
			if (Cur.IsImport())
			{
				const FObjectImport& Import = Imports[Cur.ToImport()];
				if (Import.OuterIndex.IsNull())
				{
					if (Import.HasPackageName())
					{
						Names.Add(Import.ObjectName);
						OuterPackageName = Import.GetPackageName();
					}
					else
					{
						OuterPackageName = Import.ObjectName;
					}
					break;
				}
				Names.Add(Import.ObjectName);
				Cur = Import.OuterIndex;
			}
			else
			{
				const FObjectExport& Export = Exports[Cur.ToExport()];
				Names.Add(Export.ObjectName);
				Cur = Export.OuterIndex;
			}
		}
		AppendLowerCase(OuterPackageName, OutKey);
		AppendNames(Names, TEXT(':'), OutKey);
		return;
	}
	AppendNames(Names, TEXT('/'), OutKey);
}

void AppendKey(const UObject* Object, FStringBuilderBase& OutKey)
{
	if (!Object)
	{
		return;
	}
	const UPackage* Package = Object->GetPackage();
	TArray<FName, TInlineAllocator<64>> Names;
	const UObject* Outer = Object;
	for (; Outer != Package && Outer->GetPackage() == Package; Outer = Outer->GetOuter())
	{
		Names.Add(Outer->GetFName());
	}
	if (Outer != Package)
	{
		for (; Outer->GetOuter(); Outer = Outer->GetOuter())
		{
			Names.Add(Outer->GetFName());
		}
		// The tables have the name the package was saved under, which is not its name when it is loaded instanced
		FName OuterPackageName = CastChecked<UPackage>(Outer)->GetLoadedPath().GetPackageFName();
		if (OuterPackageName.IsNone())
		{
			OuterPackageName = Outer->GetFName();
		}
		AppendLowerCase(OuterPackageName, OutKey);
		AppendNames(Names, TEXT(':'), OutKey);
		return;
	}
	AppendNames(Names, TEXT('/'), OutKey);
}

uint64 GetHash(FStringView Key)
{
	// Leave out a leading '/', as was done when the key always started with '/'
	if (Key.StartsWith(TEXT('/')))
	{
		Key.RightChopInline(1);
	}
	check(!Key.IsEmpty());
	return CityHash64(reinterpret_cast<const char*>(Key.GetData()), Key.Len() * sizeof(TCHAR));
}

} // namespace UE::PublicExportHash
