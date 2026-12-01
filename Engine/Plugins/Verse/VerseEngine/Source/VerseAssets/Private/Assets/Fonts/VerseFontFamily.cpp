// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets/VerseFontFamily.h"
#include "Assets/Fonts/EngineFontFamilies.h"

#include "Containers/Map.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "UObject/SoftObjectPath.h"

namespace UE::VerseAssets::Fonts
{
namespace Private
{
	// MakeFontFamilyAsset runs inside a closed AutoRTFM transaction, where a plain FRWLock is a fatal hazard.
	FTransactionallySafeRWLock GFontFamilyRegistryLock;
	TMap<FName, TSharedRef<const FFontFamilyDesc>> GFontFamilyRegistry;
	uint32 GFontFamilyRegistryGeneration = 0;

	/**
	 * The registry key of a font path: its FSoftObjectPath form, naming the package's main asset when only a package is
	 * given.
	 */
	FName MakeRegistryKey(FName ObjectPath)
	{
		FSoftObjectPath Path(ObjectPath.ToString());
		if (Path.IsNull())
		{
			return NAME_None;
		}
		// A package path loads the asset named after the package, so both forms name the same font.
		if (Path.GetAssetFName().IsNone())
		{
			const FName PackageName = Path.GetLongPackageFName();
			Path = FSoftObjectPath(FTopLevelAssetPath(PackageName, FName(FPackageName::GetShortName(PackageName))));
		}
		return FName(Path.ToString());
	}
} // namespace Private

void RegisterFontFamily(FName ObjectPath, TSharedRef<const FFontFamilyDesc> Desc)
{
	const FName Key = Private::MakeRegistryKey(ObjectPath);
	UE::TWriteScopeLock WriteLock(Private::GFontFamilyRegistryLock);
	Private::GFontFamilyRegistry.Add(Key, MoveTemp(Desc));
	++Private::GFontFamilyRegistryGeneration;
}

TSharedPtr<const FFontFamilyDesc> FindRegisteredFontFamily(FName ObjectPath)
{
	const FName Key = Private::MakeRegistryKey(ObjectPath);
	UE::TReadScopeLock ReadLock(Private::GFontFamilyRegistryLock);
	if (const TSharedRef<const FFontFamilyDesc>* Found = Private::GFontFamilyRegistry.Find(Key))
	{
		return *Found;
	}
	return nullptr;
}

uint32 GetFontFamilyRegistryGeneration()
{
	UE::TReadScopeLock ReadLock(Private::GFontFamilyRegistryLock);
	return Private::GFontFamilyRegistryGeneration;
}

FFontFamilyDesc GetEngineFontFamilyDesc(FName ObjectPath)
{
	auto MakeFace = [](const TCHAR* Name, float Weight, EVerseFontStyle Style, int32 UnitsPerEm, int32 LineHeight,
		int32 CapHeight, int32 ExHeight, int32 ZeroAdvance)
	{
		FFontFaceDesc Face;
		Face.TypefaceName = FName(Name);
		Face.Weight = Weight;
		Face.Style = Style;
		Face.Metrics = FFontFaceMetrics{ UnitsPerEm, LineHeight, CapHeight, ExHeight, ZeroAdvance };
		return Face;
	};

	// Measured from the engine fonts' OS/2 tables and outlines; a font update must update these too.
	FFontFamilyDesc Desc;
	if (ObjectPath == GetDefaultFontFamilyPath())
	{
		Desc.Faces =
		{
			MakeFace(TEXT("Regular"), 400.f, EVerseFontStyle::Normal, 2048, 2400, 1456, 1082, 1153),
			MakeFace(TEXT("Bold"), 700.f, EVerseFontStyle::Normal, 2048, 2400, 1456, 1082, 1175),
			MakeFace(TEXT("Italic"), 400.f, EVerseFontStyle::Italic, 2048, 2400, 1456, 1082, 1153),
			MakeFace(TEXT("Bold Italic"), 700.f, EVerseFontStyle::Italic, 2048, 2400, 1456, 1082, 1175),
			MakeFace(TEXT("Light"), 300.f, EVerseFontStyle::Normal, 2048, 2400, 1456, 1082, 1135),
		};
	}
	else if (ObjectPath == GetDefaultMonospaceFontFamilyPath())
	{
		Desc.Faces =
		{
			MakeFace(TEXT("Default"), 400.f, EVerseFontStyle::Normal, 2048, 2384, 1462, 1098, 1229),
		};
	}
	return Desc;
}

void RegisterEngineFontFamilies()
{
	for (const FName ObjectPath : { GetDefaultFontFamilyPath(), GetDefaultMonospaceFontFamilyPath() })
	{
		RegisterFontFamily(ObjectPath, MakeShared<const FFontFamilyDesc>(GetEngineFontFamilyDesc(ObjectPath)));
	}
}

FName GetDefaultFontFamilyPath()
{
	static const FName Path(TEXT("/Engine/EngineFonts/Roboto.Roboto"));
	return Path;
}

FName GetDefaultMonospaceFontFamilyPath()
{
	static const FName Path(TEXT("/Engine/EngineFonts/DroidSansMono.DroidSansMono"));
	return Path;
}

} // namespace UE::VerseAssets::Fonts
