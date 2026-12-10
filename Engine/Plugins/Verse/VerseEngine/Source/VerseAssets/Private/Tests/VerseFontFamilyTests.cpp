// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Assets/AssetTypes.h"
#include "Assets/VerseFontFamily.h"
#include "Assets/VerseFontTypes.h"
#include "AutoRTFM.h"
#include "Engine/Font.h"
#include "Engine/FontFace.h"
#include "Engine/Texture2D.h"
#include "Fonts/CompositeFont.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#if WITH_EDITOR && WITH_VERSE_COMPILER
#include "AssetRegistry/AssetData.h"
#include "Assets/VerseFontReflection.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ISolarisIde.h"
#include "ISolarisModule.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryWriter.h"
#include "SolBuildDiagnostic.h"
#include "UObject/ObjectRedirector.h"
#include "VerseAssetReflection.h"
#include "VerseAssetsConfig.h"
#include "VerseProjectTypes.h"
#include "VerseVM/VVMPackageName.h"
#include "VerseVM/VVMVerseClass.h"
#endif

namespace UE::VerseAssets::Fonts::Tests
{
	struct FExpectedFace
	{
		const TCHAR* Name;
		float Weight;
		EVerseFontStyle Style;
	};

	FName MakeUniqueFamilyPath(const TCHAR* Name)
	{
		return FName(FString::Printf(TEXT("/Temp/FontFamilyTest_%s/%s.%s"), *FGuid::NewGuid().ToString(), Name, Name));
	}

	FName MakeUniquePackagePath(const TCHAR* Name)
	{
		return FName(FString::Printf(TEXT("/Temp/FontFamilyTest_%s/%s"), *FGuid::NewGuid().ToString(), Name));
	}

	FName ToObjectPath(FName PackagePath)
	{
		const FString Package = PackagePath.ToString();
		return FName(Package + TEXT(".") + FPackageName::GetShortName(Package));
	}

	verse::font_face_desc MakeVerseFace(const char* TypefaceName, double Weight, bool bItalic, double Width,
		int64 UnitsPerEm, int64 LineHeight, int64 CapHeight, int64 ExHeight, int64 ZeroAdvance)
	{
		verse::font_face_desc Face;
		Face.TypefaceName = verse::string(TypefaceName);
		Face.Weight = Weight;
		Face.Italic = bItalic;
		Face.Width = Width;
		Face.UnitsPerEm = UnitsPerEm;
		Face.LineHeight = LineHeight;
		Face.CapHeight = CapHeight;
		Face.ExHeight = ExHeight;
		Face.ZeroAdvance = ZeroAdvance;
		return Face;
	}

	FString DescribeFaces(const FFontFamilyDesc& Desc)
	{
		return FString::JoinBy(Desc.Faces, TEXT("; "), [](const FFontFaceDesc& Face)
		{
			return FString::Printf(TEXT("%s %g %s %g {%d %d %d %d %d}"), *Face.TypefaceName.ToString(), Face.Weight,
				Face.Style == EVerseFontStyle::Italic ? TEXT("italic") : TEXT("upright"), Face.Width,
				Face.Metrics.UnitsPerEm, Face.Metrics.LineHeight, Face.Metrics.CapHeight, Face.Metrics.ExHeight,
				Face.Metrics.ZeroAdvance);
		});
	}

	void CheckEngineFamily(FAutomationTestBase& Test, FName ObjectPath, TConstArrayView<FExpectedFace> ExpectedFaces)
	{
		const FString Path = ObjectPath.ToString();
		const FFontFamilyDesc EngineDesc = GetEngineFontFamilyDesc(ObjectPath);

		const TSharedPtr<const FFontFamilyDesc> Registered = FindRegisteredFontFamily(ObjectPath);
		if (Test.TestTrue(FString::Printf(TEXT("%s face table is registered at startup"), *Path), Registered.IsValid()))
		{
			Test.TestTrue(FString::Printf(TEXT("%s registered face table is the compiled-in one"), *Path),
				*Registered == EngineDesc);
		}

		if (!Test.TestEqual(FString::Printf(TEXT("%s face count"), *Path), EngineDesc.Faces.Num(), ExpectedFaces.Num()))
		{
			return;
		}
		for (int32 Index = 0; Index < ExpectedFaces.Num(); ++Index)
		{
			const FFontFaceDesc& Face = EngineDesc.Faces[Index];
			const FExpectedFace& Expected = ExpectedFaces[Index];
			const FString What = FString::Printf(TEXT("%s face %d"), *Path, Index);
			Test.TestEqual(What + TEXT(" name"), Face.TypefaceName, FName(Expected.Name));
			Test.TestEqual(What + TEXT(" weight"), Face.Weight, Expected.Weight);
			Test.TestTrue(What + TEXT(" style"), Face.Style == Expected.Style);
			Test.TestEqual(What + TEXT(" width"), Face.Width, 1.f);
			Test.TestTrue(What + TEXT(" has metrics"), Face.Metrics.IsKnown() && Face.Metrics.LineHeight > 0
				&& Face.Metrics.CapHeight > 0 && Face.Metrics.ExHeight > 0 && Face.Metrics.ZeroAdvance > 0);
			Test.TestTrue(What + TEXT(" capitals are taller than lowercase"),
				Face.Metrics.CapHeight > Face.Metrics.ExHeight);
		}

		// The compiled-in faces name the font's typeface entries, which is what FSlateFontInfo selects by.
		const UFont* Font = LoadObject<UFont>(nullptr, *Path);
		const FCompositeFont* CompositeFont = Font ? Font->GetCompositeFont() : nullptr;
		if (!Test.TestNotNull(FString::Printf(TEXT("%s loads as a composite font"), *Path), CompositeFont))
		{
			return;
		}
		TArray<FName> EntryNames;
		for (const FTypefaceEntry& Entry : CompositeFont->DefaultTypeface.Fonts)
		{
			if (Entry.Font.HasFont())
			{
				EntryNames.Add(Entry.Name);
			}
		}
		TArray<FName> FaceNames;
		for (const FFontFaceDesc& Face : EngineDesc.Faces)
		{
			FaceNames.Add(Face.TypefaceName);
		}
		if (!Test.TestTrue(FString::Printf(TEXT("%s compiled-in faces match the font's typeface entries"), *Path),
			FaceNames == EntryNames))
		{
			auto Join = [](const TArray<FName>& Names)
			{
				return FString::JoinBy(Names, TEXT(", "), [](FName Name) { return Name.ToString(); });
			};
			Test.AddInfo(FString::Printf(TEXT("Compiled-in: %s; font: %s"), *Join(FaceNames), *Join(EntryNames)));
		}
	}

#if VERSEASSETS_WITH_FONT_PROBE
	/** Compares an engine family's compiled-in face table with what the probe reads from its font files, per field. */
	void CheckEngineFontTable(FAutomationTestBase& Test, FName ObjectPath)
	{
		const FString Path = ObjectPath.ToString();
		const UFont* Font = LoadObject<UFont>(nullptr, *Path);
		if (!Test.TestNotNull(FString::Printf(TEXT("%s loads for the probe"), *Path), Font))
		{
			return;
		}
		const FFontFamilyDesc Probed = DescribeFontFamily(*Font, EFontProbe::FreeType);
		const FFontFamilyDesc Table = GetEngineFontFamilyDesc(ObjectPath);
		if (!Test.TestEqual(FString::Printf(TEXT("%s compiled-in face count"), *Path), Table.Faces.Num(),
			Probed.Faces.Num()))
		{
			Test.AddInfo(FString::Printf(TEXT("Probed: %s"), *DescribeFaces(Probed)));
			Test.AddInfo(FString::Printf(TEXT("Compiled-in: %s"), *DescribeFaces(Table)));
			return;
		}
		for (int32 Index = 0; Index < Table.Faces.Num(); ++Index)
		{
			const FFontFaceDesc& Face = Table.Faces[Index];
			const FFontFaceDesc& FromFont = Probed.Faces[Index];
			const FString What = FString::Printf(TEXT("%s face %d (%s) compiled-in"), *Path, Index,
				*FromFont.TypefaceName.ToString());
			Test.TestEqual(What + TEXT(" TypefaceName"), Face.TypefaceName, FromFont.TypefaceName);
			Test.TestEqual(What + TEXT(" Weight"), Face.Weight, FromFont.Weight);
			Test.TestEqual(What + TEXT(" Style"), static_cast<int32>(Face.Style), static_cast<int32>(FromFont.Style));
			Test.TestEqual(What + TEXT(" Width"), Face.Width, FromFont.Width);
			Test.TestEqual(What + TEXT(" UnitsPerEm"), Face.Metrics.UnitsPerEm, FromFont.Metrics.UnitsPerEm);
			Test.TestEqual(What + TEXT(" LineHeight"), Face.Metrics.LineHeight, FromFont.Metrics.LineHeight);
			Test.TestEqual(What + TEXT(" CapHeight"), Face.Metrics.CapHeight, FromFont.Metrics.CapHeight);
			Test.TestEqual(What + TEXT(" ExHeight"), Face.Metrics.ExHeight, FromFont.Metrics.ExHeight);
			Test.TestEqual(What + TEXT(" ZeroAdvance"), Face.Metrics.ZeroAdvance, FromFont.Metrics.ZeroAdvance);
		}
	}
#endif
} // namespace UE::VerseAssets::Fonts::Tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyEngineDefaultsTest,
	"System.Verse.Fonts.EngineDefaults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyEngineDefaultsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;

	TestEqual(TEXT("DefaultFontFamily path"), GetDefaultFontFamilyPath(),
		FName(TEXT("/Engine/EngineFonts/Roboto.Roboto")));
	TestEqual(TEXT("DefaultMonospaceFontFamily path"), GetDefaultMonospaceFontFamilyPath(),
		FName(TEXT("/Engine/EngineFonts/DroidSansMono.DroidSansMono")));

	const FExpectedFace RobotoFaces[] =
	{
		{ TEXT("Regular"), 400.f, EVerseFontStyle::Normal },
		{ TEXT("Bold"), 700.f, EVerseFontStyle::Normal },
		{ TEXT("Italic"), 400.f, EVerseFontStyle::Italic },
		{ TEXT("Bold Italic"), 700.f, EVerseFontStyle::Italic },
		{ TEXT("Light"), 300.f, EVerseFontStyle::Normal },
	};
	CheckEngineFamily(*this, GetDefaultFontFamilyPath(), RobotoFaces);

	const FExpectedFace DroidSansMonoFaces[] =
	{
		{ TEXT("Default"), 400.f, EVerseFontStyle::Normal },
	};
	CheckEngineFamily(*this, GetDefaultMonospaceFontFamilyPath(), DroidSansMonoFaces);

	// Only the engine default families have compiled-in tables.
	TestTrue(TEXT("Another engine font has no compiled-in face table"),
		GetEngineFontFamilyDesc(FName(TEXT("/Engine/EngineFonts/RobotoDistanceField.RobotoDistanceField")))
			.Faces.IsEmpty());
	TestTrue(TEXT("No path has no compiled-in face table"), GetEngineFontFamilyDesc(NAME_None).Faces.IsEmpty());

	return true;
}

#if VERSEASSETS_WITH_FONT_PROBE
// Builds without the probe describe the engine families by their compiled-in tables, so those must track the fonts.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyEngineFontTablesTest,
	"System.Verse.Fonts.EngineFontTables",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyEngineFontTablesTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;

	for (const FName ObjectPath : { GetDefaultFontFamilyPath(), GetDefaultMonospaceFontFamilyPath() })
	{
		CheckEngineFontTable(*this, ObjectPath);
	}
	return true;
}
#endif // VERSEASSETS_WITH_FONT_PROBE

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyRegistryTest,
	"System.Verse.Fonts.Registry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyRegistryTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;

	const FName Path = MakeUniqueFamilyPath(TEXT("RegistrySans"));
	TestFalse(TEXT("An unregistered path has no face table"), FindRegisteredFontFamily(Path).IsValid());
	TestFalse(TEXT("No path has no face table"), FindRegisteredFontFamily(NAME_None).IsValid());

	TSharedRef<FFontFamilyDesc> First = MakeShared<FFontFamilyDesc>();
	FFontFaceDesc& Regular = First->Faces.AddDefaulted_GetRef();
	Regular.TypefaceName = TEXT("Regular");
	Regular.Metrics = FFontFaceMetrics{ 1000, 1200, 700, 500, 550 };

	const uint32 GenerationBefore = GetFontFamilyRegistryGeneration();
	RegisterFontFamily(Path, First);
	const uint32 GenerationAfterFirst = GetFontFamilyRegistryGeneration();
	TestTrue(TEXT("Registering a family advances the generation"), GenerationAfterFirst != GenerationBefore);

	const TSharedPtr<const FFontFamilyDesc> FoundFirst = FindRegisteredFontFamily(Path);
	if (TestTrue(TEXT("A registered path has a face table"), FoundFirst.IsValid()))
	{
		TestTrue(TEXT("The registered face table is the one given"), *FoundFirst == *First);
	}

	TSharedRef<FFontFamilyDesc> Second = MakeShared<FFontFamilyDesc>(*First);
	FFontFaceDesc& Bold = Second->Faces.AddDefaulted_GetRef();
	Bold.TypefaceName = TEXT("Bold");
	Bold.Weight = 700.f;
	RegisterFontFamily(Path, Second);
	TestTrue(TEXT("Registering the same path again advances the generation"),
		GetFontFamilyRegistryGeneration() != GenerationAfterFirst);
	const TSharedPtr<const FFontFamilyDesc> FoundSecond = FindRegisteredFontFamily(Path);
	if (TestTrue(TEXT("A re-registered path has a face table"), FoundSecond.IsValid()))
	{
		TestEqual(TEXT("A later registration replaces the earlier one"), FoundSecond->Faces.Num(), 2);
	}
	TestTrue(TEXT("A table already handed out is not changed by a later registration"),
		FoundFirst.IsValid() && FoundFirst->Faces.Num() == 1);

	RegisterFontFamily(Path, MakeShared<FFontFamilyDesc>());
	const TSharedPtr<const FFontFamilyDesc> FoundEmpty = FindRegisteredFontFamily(Path);
	TestTrue(TEXT("A family with no faces is registered as empty, not dropped"),
		FoundEmpty.IsValid() && FoundEmpty->Faces.IsEmpty());

	TestFalse(TEXT("Registering one path leaves others unregistered"),
		FindRegisteredFontFamily(MakeUniqueFamilyPath(TEXT("Other"))).IsValid());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyMetricsTest,
	"System.Verse.Fonts.Metrics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyMetricsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;

	const FFontFaceMetrics Unknown;
	TestFalse(TEXT("Default metrics are unknown"), Unknown.IsKnown());
	TestFalse(TEXT("A zero em is unknown even with other metrics set"),
		FFontFaceMetrics{ 0, 1200, 700, 500, 500 }.IsKnown());

	const FFontFaceMetrics Fallback = MakeFallbackFontFaceMetrics();
	TestTrue(TEXT("Fallback metrics are known"), Fallback.IsKnown());
	TestEqual(TEXT("Fallback em"), Fallback.UnitsPerEm, 1000);
	TestEqual(TEXT("Fallback line height"), Fallback.LineHeight, 1200);
	TestEqual(TEXT("Fallback cap height"), Fallback.CapHeight, 700);
	TestEqual(TEXT("Fallback ex height"), Fallback.ExHeight, 500);
	TestEqual(TEXT("Fallback zero advance"), Fallback.ZeroAdvance, 500);

	FFontFaceDesc Face;
	TestEqual(TEXT("A face defaults to regular weight"), Face.Weight, 400.f);
	TestEqual(TEXT("A face defaults to upright"), Face.Style, EVerseFontStyle::Normal);
	TestEqual(TEXT("A face defaults to normal width"), Face.Width, 1.f);
	FFontFaceDesc Other = Face;
	Other.Metrics.ZeroAdvance = 1;
	TestFalse(TEXT("Faces differing only in metrics are not equal"), Face == Other);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyMakeAssetTest,
	"System.Verse.Fonts.MakeFontFamilyAsset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyMakeAssetTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;

	const verse::subtype<verse::font_family> FamilyType(verse::font_family::StaticClass());
	TestTrue(TEXT("font_family is the Verse type of UFont"),
		GetDefault<verse::font_family>()->GetAssetStaticClass() == UFont::StaticClass());

	const FName Path = MakeUniqueFamilyPath(TEXT("BakedSans"));
	TArray<verse::font_face_desc> Faces;
	Faces.Add(MakeVerseFace("Regular", 400.0, false, 1.0, 2048, 2400, 1456, 1082, 1153));
	Faces.Add(MakeVerseFace("Condensed Bold Italic", 700.0, true, 0.75, 1000, 1170, 690, 480, 510));
	Faces.Add(MakeVerseFace("Unmeasured", 300.0, false, 1.0, 0, 0, 0, 0, 0));

	const verse::string VersePath(TCHAR_TO_UTF8(*Path.ToString()));
	const TNonNullPtr<verse::font_family> Family = verse::Assets::MakeFontFamilyAsset(FamilyType, VersePath, Faces);
	TestTrue(TEXT("The family is a font_family"), Family->IsA(verse::font_family::StaticClass()));
	TestEqual(TEXT("The family names the asset path"), Family->GetSoftObjectPath().ToString(), Path.ToString());

	const TSharedPtr<const FFontFamilyDesc> Desc = FindRegisteredFontFamily(Path);
	if (!TestTrue(TEXT("MakeFontFamilyAsset registers the face table"), Desc.IsValid())
		|| !TestEqual(TEXT("Every face is registered, in order"), Desc->Faces.Num(), 3))
	{
		return false;
	}

	const FFontFaceDesc& Regular = Desc->Faces[0];
	TestEqual(TEXT("Regular name"), Regular.TypefaceName, FName(TEXT("Regular")));
	TestEqual(TEXT("Regular weight"), Regular.Weight, 400.f);
	TestTrue(TEXT("Regular is upright"), Regular.Style == EVerseFontStyle::Normal);
	TestEqual(TEXT("Regular width"), Regular.Width, 1.f);
	TestTrue(TEXT("Regular metrics"), Regular.Metrics == FFontFaceMetrics{ 2048, 2400, 1456, 1082, 1153 });

	const FFontFaceDesc& BoldItalic = Desc->Faces[1];
	TestEqual(TEXT("Bold italic name"), BoldItalic.TypefaceName, FName(TEXT("Condensed Bold Italic")));
	TestEqual(TEXT("Bold italic weight"), BoldItalic.Weight, 700.f);
	TestTrue(TEXT("Italic maps to the italic style"), BoldItalic.Style == EVerseFontStyle::Italic);
	TestEqual(TEXT("Condensed width"), BoldItalic.Width, 0.75f);
	TestTrue(TEXT("Bold italic metrics"), BoldItalic.Metrics == FFontFaceMetrics{ 1000, 1170, 690, 480, 510 });

	TestFalse(TEXT("A face with a zero em has unknown metrics"), Desc->Faces[2].Metrics.IsKnown());

	// The same path made again, as when a digest is regenerated, replaces the face table.
	TArray<verse::font_face_desc> NoFaces;
	const TNonNullPtr<verse::font_family> Remade = verse::Assets::MakeFontFamilyAsset(FamilyType, VersePath, NoFaces);
	TestTrue(TEXT("Each call makes its own family object"), Remade.Get() != Family.Get());
	const TSharedPtr<const FFontFamilyDesc> RemadeDesc = FindRegisteredFontFamily(Path);
	TestTrue(TEXT("A family made with no faces replaces the table with an empty one"),
		RemadeDesc.IsValid() && RemadeDesc->Faces.IsEmpty());

	// A family naming a real font resolves to that UFont. Making it replaces that font's table, so whatever was
	// registered before is put back for the tests and callers that run later.
	const FName RobotoPath = GetDefaultFontFamilyPath();
	const TSharedPtr<const FFontFamilyDesc> PreviousRoboto = FindRegisteredFontFamily(RobotoPath);
	{
		ON_SCOPE_EXIT
		{
			if (PreviousRoboto.IsValid())
			{
				RegisterFontFamily(RobotoPath, PreviousRoboto.ToSharedRef());
			}
		};
		const TNonNullPtr<verse::font_family> Roboto = verse::Assets::MakeFontFamilyAsset(FamilyType,
			verse::string(TCHAR_TO_UTF8(*RobotoPath.ToString())),
			TArray<verse::font_face_desc>{ MakeVerseFace("Regular", 400.0, false, 1.0, 2048, 2400, 1456, 1082, 1153) });
		TestNotNull(TEXT("A family naming an engine font resolves to the UFont"), Cast<UFont>(Roboto->Get()));
		TestTrue(TEXT("Making an engine font's family replaces its table"),
			FindRegisteredFontFamily(RobotoPath) != PreviousRoboto);
	}
	TestTrue(TEXT("The table registered before the test is restored"),
		FindRegisteredFontFamily(RobotoPath) == PreviousRoboto);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyPathFormsTest,
	"System.Verse.Fonts.PathForms",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyPathFormsTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;

	const verse::subtype<verse::font_family> FamilyType(verse::font_family::StaticClass());
	const TArray<verse::font_face_desc> Faces{ MakeVerseFace("Regular", 400.0, false, 1.0, 1000, 1200, 700, 500, 550) };

	// MakeFontFamilyAsset given the package path: found by the object path and by the package path.
	const FName PackagePath = MakeUniquePackagePath(TEXT("PackageSans"));
	const FName ObjectPath = ToObjectPath(PackagePath);
	verse::Assets::MakeFontFamilyAsset(FamilyType, verse::string(TCHAR_TO_UTF8(*PackagePath.ToString())), Faces);
	const TSharedPtr<const FFontFamilyDesc> ByObjectPath = FindRegisteredFontFamily(ObjectPath);
	TestTrue(TEXT("A family made from a package path is found by its object path"), ByObjectPath.IsValid());
	TestTrue(TEXT("and by its package path, as the same table"),
		ByObjectPath.IsValid() && FindRegisteredFontFamily(PackagePath) == ByObjectPath);

	// MakeFontFamilyAsset given the object path: found by the package path.
	const FName OtherPackagePath = MakeUniquePackagePath(TEXT("ObjectSans"));
	verse::Assets::MakeFontFamilyAsset(FamilyType,
		verse::string(TCHAR_TO_UTF8(*ToObjectPath(OtherPackagePath).ToString())), Faces);
	TestTrue(TEXT("A family made from an object path is found by its package path"),
		FindRegisteredFontFamily(OtherPackagePath).IsValid());

	// Both forms are one entry: a later registration through either replaces the table seen through both.
	RegisterFontFamily(PackagePath, MakeShared<FFontFamilyDesc>());
	const TSharedPtr<const FFontFamilyDesc> Replaced = FindRegisteredFontFamily(ObjectPath);
	TestTrue(TEXT("Registering the package path replaces the object path's table"),
		Replaced.IsValid() && Replaced->Faces.IsEmpty());

	TestFalse(TEXT("A package path names only its own asset"),
		FindRegisteredFontFamily(FName(PackagePath.ToString() + TEXT(".Other"))).IsValid());
	TestFalse(TEXT("A path that is no object path is not registered"),
		FindRegisteredFontFamily(FName(TEXT("NotAPath"))).IsValid());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyAbortedRegistrationTest,
	"System.Verse.Fonts.AbortedRegistration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyAbortedRegistrationTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;

	if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		AddInfo(TEXT("Skipped: the AutoRTFM runtime is disabled."));
		return true;
	}

	const FName NewPath = MakeUniqueFamilyPath(TEXT("AbortedSans"));
	const FName ExistingPath = MakeUniqueFamilyPath(TEXT("KeptSans"));
	const TSharedRef<const FFontFamilyDesc> Existing = MakeShared<const FFontFamilyDesc>();
	RegisterFontFamily(ExistingPath, Existing);
	const uint32 GenerationBefore = GetFontFamilyRegistryGeneration();

	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
	{
		TSharedRef<FFontFamilyDesc> Desc = MakeShared<FFontFamilyDesc>();
		Desc->Faces.AddDefaulted();
		RegisterFontFamily(NewPath, Desc);
		RegisterFontFamily(ExistingPath, Desc);
		AutoRTFM::AbortTransaction();
	});

	TestTrue(TEXT("The transaction aborted"), Result == AutoRTFM::ETransactionResult::AbortedByRequest);
	TestFalse(TEXT("An aborted registration of a new path leaves it unregistered"),
		FindRegisteredFontFamily(NewPath).IsValid());
	TestTrue(TEXT("An aborted registration of a registered path keeps its table"),
		FindRegisteredFontFamily(ExistingPath) == Existing);
	TestEqual(TEXT("An aborted registration leaves the generation unchanged"),
		GetFontFamilyRegistryGeneration(), GenerationBefore);

	return true;
}

#if WITH_EDITOR && WITH_VERSE_COMPILER
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyNameTokensTest,
	"System.Verse.Fonts.NameTokens",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyNameTokensTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;

	struct FCase
	{
		const TCHAR* Name;
		TOptional<float> Weight;
		TOptional<EVerseFontStyle> Style;
		TOptional<float> Width;
	};
	const FCase Cases[] =
	{
		{ TEXT("Bold Italic"), 700.f, EVerseFontStyle::Italic, {} },
		{ TEXT("SemiBold"), 600.f, {}, {} },
		{ TEXT("Semi Bold Condensed"), 600.f, {}, 0.75f },
		{ TEXT("BlackItalic"), 900.f, EVerseFontStyle::Italic, {} },
		{ TEXT("Roboto-BoldCondensedItalic"), 700.f, EVerseFontStyle::Italic, 0.75f },
		{ TEXT("Default"), {}, {}, {} },
		{ TEXT("Book"), 400.f, {}, {} },
		{ TEXT("extra_light"), 200.f, {}, {} },
		{ TEXT("UltraExpanded Oblique"), {}, EVerseFontStyle::Italic, 2.f },
		{ TEXT("Light Oblique"), 300.f, EVerseFontStyle::Italic, {} },
		{ TEXT("Extra Black"), 950.f, {}, {} },
		{ TEXT("UltraBlack"), 950.f, {}, {} },
		{ TEXT("Black"), 900.f, {}, {} },
		// A family name can hold a token; the face's own token comes last.
		{ TEXT("Black Ops One Bold"), 700.f, {}, {} },
		{ TEXT("Black Ops One Regular"), 400.f, {}, {} },
		// Only the words after the family name describe the face.
		{ TEXT("Black Ops One"), {}, {}, {} },
		{ TEXT("Heavy Metal Rock Italic"), {}, EVerseFontStyle::Italic, {} },
		// Lowercase style names run together have no case change to split on.
		{ TEXT("bolditalic"), 700.f, EVerseFontStyle::Italic, {} },
		{ TEXT("semiboldcondensed"), 600.f, {}, 0.75f },
		{ TEXT("Roboto-extrabolditalic"), 800.f, EVerseFontStyle::Italic, {} },
		{ TEXT("extra bolditalic"), 800.f, EVerseFontStyle::Italic, {} },
		{ TEXT("Boldface"), {}, {}, {} },
	};
	for (const FCase& Case : Cases)
	{
		TOptional<float> Weight;
		TOptional<EVerseFontStyle> Style;
		TOptional<float> Width;
		ApplyNameTokens(Case.Name, Weight, Style, Width);
		TestTrue(FString::Printf(TEXT("'%s' weight"), Case.Name), Weight == Case.Weight);
		TestTrue(FString::Printf(TEXT("'%s' style"), Case.Name), Style == Case.Style);
		TestTrue(FString::Printf(TEXT("'%s' width"), Case.Name), Width == Case.Width);
	}

	// An attribute set before the name is read keeps its value.
	TOptional<float> Weight = 300.f;
	TOptional<EVerseFontStyle> Style;
	TOptional<float> Width;
	ApplyNameTokens(TEXT("Bold"), Weight, Style, Width);
	TestTrue(TEXT("An existing weight wins over the name"), Weight == TOptional<float>(300.f));

	return true;
}

#if VERSEASSETS_WITH_FONT_PROBE
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyUFontFilesTest,
	"System.Verse.Fonts.UFontFiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyUFontFilesTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;

	const UFont* Roboto = LoadObject<UFont>(nullptr, *GetDefaultFontFamilyPath().ToString());
	if (!TestNotNull(TEXT("Roboto loads"), Roboto))
	{
		return false;
	}
	const FFontFamilyDesc Expected = DescribeFontFamily(*Roboto, EFontProbe::FreeType);

	// The saved directory is mounted content (/Temp); the intermediate directory is not.
	const FString TestDirectory = FString::Printf(TEXT("FontFamilyTests_%s"), *FGuid::NewGuid().ToString());
	const FString MountedDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TestDirectory);
	const FString UnmountedDirectory =
		FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TestDirectory);
	ON_SCOPE_EXIT
	{
		for (const FString& Directory : { MountedDirectory, UnmountedDirectory })
		{
			IFileManager::Get().DeleteDirectory(*Directory, /*RequireExists*/ false, /*Tree*/ true);
		}
	};

	enum class EFileForm : uint8
	{
		// A cooked face: a .ufont file holding its serialized FFontFaceData.
		Serialized,
		// The standalone editor's simulated cook (UI.Slate.Font.SimulateCookedFontFilesInStandalone) writes the raw
		// font file under the .ufont name.
		Raw,
		// Serialized face data whose data size runs past the end of the file.
		Truncated,
	};
	struct FVariant
	{
		const TCHAR* Name;
		EFileForm Form;
		const FString& Directory;
		const TCHAR* Extension;
		bool bIsRead;
	};
	const FVariant Variants[] = {
		{ TEXT("serialized face data"), EFileForm::Serialized, MountedDirectory, TEXT(".ufont"), true },
		{ TEXT("raw font bytes"), EFileForm::Raw, MountedDirectory, TEXT(".ufont"), true },
		// The digest must not depend on files outside the project, such as a legacy absolute font file name.
		{ TEXT("a .ufont outside mounted content"), EFileForm::Serialized, UnmountedDirectory, TEXT(".ufont"), false },
		{ TEXT("a raw font file that is not a .ufont"), EFileForm::Raw, MountedDirectory, TEXT(".ttf"), false },
		{ TEXT("a .ufont with a corrupt data size"), EFileForm::Truncated, MountedDirectory, TEXT(".ufont"), false },
	};
	for (const FVariant& Variant : Variants)
	{
		UFont* Copy = DuplicateObject<UFont>(Roboto, GetTransientPackage());
		ON_SCOPE_EXIT
		{
			Copy->MarkAsGarbage();
		};
		bool bWritten = true;
		for (FTypefaceEntry& Entry : Copy->GetMutableInternalCompositeFont().DefaultTypeface.Fonts)
		{
			const FFontFaceDataConstPtr FaceData = Entry.Font.GetFontFaceData();
			if (!TestTrue(FString::Printf(TEXT("%s has face data"), *Entry.Name.ToString()),
				FaceData.IsValid() && FaceData->HasData()))
			{
				return false;
			}
			TArray<uint8> FileBytes;
			if (Variant.Form == EFileForm::Raw)
			{
				FileBytes = FaceData->GetData();
			}
			else
			{
				FFontFaceDataRef Serialized = FFontFaceData::MakeFontFaceData(CopyTemp(FaceData->GetData()));
				FMemoryWriter Writer(FileBytes, /*bIsPersistent*/ true);
				Serialized->Serialize(Writer);
			}
			if (Variant.Form == EFileForm::Truncated)
			{
				// The data size leads the serialized face data; the whole file's size does not fit after it.
				const int32 DataSize = FileBytes.Num();
				FMemory::Memcpy(FileBytes.GetData(), &DataSize, sizeof(DataSize));
			}
			const FString FileName = Entry.Name.ToString().Replace(TEXT(" "), TEXT(""));
			const FString Path = Variant.Directory
				/ FString::Printf(TEXT("%s_%d%s"), *FileName, static_cast<int32>(Variant.Form), Variant.Extension);
			bWritten &= FFileHelper::SaveArrayToFile(FileBytes, *Path);
			Entry.Font =
				FFontData(Path, Entry.Font.GetHinting(), Entry.Font.GetLoadingPolicy(), Entry.Font.GetSubFaceIndex());
		}
		if (!TestTrue(FString::Printf(TEXT("The files for %s are written"), Variant.Name), bWritten))
		{
			return false;
		}
		const FFontFamilyDesc Desc = DescribeFontFamily(*Copy, EFontProbe::FreeType);
		// A face that cannot be read is still listed, so matching can select it by name.
		TestEqual(FString::Printf(TEXT("Faces described from %s"), Variant.Name), Desc.Faces.Num(),
			Expected.Faces.Num());
		if (Variant.bIsRead)
		{
			TestTrue(FString::Printf(TEXT("Faces read from %s match the asset's faces"), Variant.Name),
				Desc == Expected);
		}
		for (const FFontFaceDesc& Face : Desc.Faces)
		{
			TestEqual(FString::Printf(TEXT("%s from %s has metrics"), *Face.TypefaceName.ToString(), Variant.Name),
				Face.Metrics.IsKnown(), Variant.bIsRead);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyCoreStyleFontTest,
	"System.Verse.Fonts.CoreStyleFont",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyCoreStyleFontTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;

	UFont* Font = NewObject<UFont>(GetTransientPackage(), NAME_None, RF_Transient);
	ON_SCOPE_EXIT
	{
		Font->MarkAsGarbage();
	};
	Font->FontCacheType = EFontCacheType::Runtime;
	Font->RuntimeFontSource = ERuntimeFontSource::CoreStyleDefault;
	const FCompositeFont* CompositeFont = Font->GetCompositeFont();
	if (!TestNotNull(TEXT("A CoreStyleDefault font has a composite font"), CompositeFont)
		|| !TestFalse(TEXT("The CoreStyle default typeface has faces"), CompositeFont->DefaultTypeface.Fonts.IsEmpty()))
	{
		return false;
	}

	// The CoreStyle faces name the engine's Slate font files rather than holding face data.
	const FFontFamilyDesc Desc = DescribeFontFamily(*Font, EFontProbe::FreeType);
	TestEqual(TEXT("Every CoreStyle face is described"), Desc.Faces.Num(), CompositeFont->DefaultTypeface.Fonts.Num());
	for (const FFontFaceDesc& Face : Desc.Faces)
	{
		TestTrue(FString::Printf(TEXT("CoreStyle face %s has metrics"), *Face.TypefaceName.ToString()),
			Face.Metrics.IsKnown());
	}
	const FFontFaceDesc* Bold = Desc.Faces.FindByPredicate(
		[](const FFontFaceDesc& Face) { return Face.TypefaceName == FName(TEXT("Bold")); });
	if (TestNotNull(TEXT("CoreStyle has a Bold face"), Bold))
	{
		TestEqual(TEXT("CoreStyle Bold weight"), Bold->Weight, 700.f);
		TestEqual(TEXT("CoreStyle Bold units per em"), Bold->Metrics.UnitsPerEm, 2048);
	}
	return true;
}
#endif // VERSEASSETS_WITH_FONT_PROBE

namespace UE::VerseAssets::Fonts::Tests
{
	/** A mounted content plugin with a Verse path whose packages do (or do not) require the internal API. */
	TSharedPtr<IPlugin> FindHostPlugin(bool bInternal)
	{
		for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPluginsWithContent())
		{
			const FPluginDescriptor& Descriptor = Plugin->GetDescriptor();
			if (Descriptor.VersePath.IsEmpty() || !Plugin->IsMounted())
			{
				continue;
			}
			const bool bRequiresInternalAPI = ::Verse::FPackageName::PackageRequiresInternalAPI(
				TCHAR_TO_UTF8(*Plugin->GetName()), static_cast<EVersePackageScope>(Descriptor.VerseScope));
			if (bRequiresInternalAPI == bInternal && (!bInternal || Descriptor.VerseScope == EVerseScope::InternalUser))
			{
				return Plugin;
			}
		}
		return nullptr;
	}

	/** Finds the plugin that hosts the test fonts, or notes that this project has none. */
	TSharedPtr<IPlugin> FindHostPluginOrSkip(FAutomationTestBase& Test, bool bInternal)
	{
		TSharedPtr<IPlugin> Plugin = FindHostPlugin(bInternal);
		if (!Plugin)
		{
			Test.AddInfo(FString::Printf(TEXT("Skipped: this project mounts no %s Verse plugin with content"),
				bInternal ? TEXT("InternalUser") : TEXT("public")));
		}
		return Plugin;
	}

	/** Lists font_family in VerseAssetsConfig with the given versions, or unlists it, for the guard's lifetime. */
	struct FScopedFontFamilyAssetConfig
	{
		static constexpr const TCHAR* AssetType = TEXT("Assets_font_family");

		explicit FScopedFontFamilyAssetConfig(TOptional<uint32> Version)
			: FScopedFontFamilyAssetConfig(Version, Version)
		{
		}

		FScopedFontFamilyAssetConfig(TOptional<uint32> PublicVersion, TOptional<uint32> MinUploadedAtFNVersion)
		{
			// The list is private config data; the tests reach it through reflection.
			const FArrayProperty* Property =
				CastField<FArrayProperty>(UVerseAssetsConfig::StaticClass()->FindPropertyByName(TEXT("AssetConfigs")));
			if (!Property)
			{
				return;
			}
			Configs =
				Property->ContainerPtrToValuePtr<TArray<FVerseAssetConfig>>(GetMutableDefault<UVerseAssetsConfig>());
			Saved = *Configs;
			Configs->RemoveAll([](const FVerseAssetConfig& Entry) { return Entry.AssetType == AssetType; });
			if (PublicVersion || MinUploadedAtFNVersion)
			{
				FVerseAssetConfig& Entry = Configs->AddDefaulted_GetRef();
				Entry.AssetType = AssetType;
				Entry.PublicVersion = PublicVersion.Get(Entry.PublicVersion);
				Entry.MinUploadedAtFNVersion = MinUploadedAtFNVersion.Get(Entry.MinUploadedAtFNVersion);
			}
		}

		~FScopedFontFamilyAssetConfig()
		{
			if (Configs)
			{
				*Configs = MoveTemp(Saved);
			}
		}

		bool IsSet() const { return Configs != nullptr; }

	private:
		TArray<FVerseAssetConfig>* Configs = nullptr;
		TArray<FVerseAssetConfig> Saved;
	};

	/** A transient copy of Roboto in a package of its own under Plugin's mount point, or an empty offline font. */
	struct FTestFont
	{
		UFont* Font = nullptr;

		FTestFont(const IPlugin& Plugin, const UFont& Roboto, const TCHAR* Name = TEXT("TestSans"),
			EFontCacheType CacheType = EFontCacheType::Runtime)
		{
			UPackage* Package = CreatePackage(*FString::Printf(TEXT("/%s/FontFamilyReflectionTest_%s/%s"),
				*Plugin.GetName(), *FGuid::NewGuid().ToString(), Name));
			Package->SetFlags(RF_Transient);
			if (CacheType == EFontCacheType::Runtime)
			{
				Font = DuplicateObject<UFont>(&Roboto, Package, Name);
			}
			else
			{
				Font = NewObject<UFont>(Package, Name, RF_Public);
				Font->FontCacheType = CacheType;
			}
		}

		~FTestFont()
		{
			Font->GetPackage()->MarkAsGarbage();
			Font->MarkAsGarbage();
		}
	};

	/** Generates one manifest for Objects, as a package build of their mount point would reflect them together. */
	FString GenerateManifest(FAutomationTestBase& Test, TConstArrayView<const UObject*> Objects,
		FString* OutDigestNotes = nullptr)
	{
		TArray<FAssetData> Assets;
		for (const UObject* Object : Objects)
		{
			Assets.Emplace(Object);
		}
		const FString What = Objects[0]->GetPathName();

		// Manifest generation cannot run inside a transaction.
		TOptional<ISolarisModule::FAssetManifestResult> Result;
		UE_AUTORTFM_OPEN
		{
			Result = ISolarisModule::Get().GenerateAssetManifest(Assets);
		};
		if (!Test.TestTrue(FString::Printf(TEXT("A manifest is generated for %s"), *What), Result.IsSet()))
		{
			return FString();
		}
		const FString Manifest = UTF8_TO_TCHAR(Result->Manifest.AsCString());
		Test.AddInfo(FString::Printf(TEXT("Manifest for %s:\n%s"), *What, *Manifest));
		if (OutDigestNotes)
		{
			*OutDigestNotes = UTF8_TO_TCHAR(Result->DigestNotes.AsCString());
		}
		return Manifest;
	}

	FString GenerateManifest(FAutomationTestBase& Test, const UFont& Font, FString* OutDigestNotes = nullptr)
	{
		const UObject* const Object = &Font;
		return GenerateManifest(Test, MakeArrayView(&Object, 1), OutDigestNotes);
	}

	/** A manifest's font_family values, by whether their attributes gate them at 45.00 and mark them experimental. */
	struct FFontFamilyValues
	{
		int32 Gated = 0;
		int32 Ungated = 0;
	};

	FFontFamilyValues CountFontFamilyValues(const FString& Manifest)
	{
		TArray<FString> Lines;
		Manifest.ParseIntoArrayLines(Lines, /*bCullEmpty*/ false);
		FFontFamilyValues Values;
		bool bAvailable = false;
		bool bExperimental = false;
		for (const FString& Line : Lines)
		{
			const FString Trimmed = Line.TrimStartAndEnd();
			if (Trimmed.StartsWith(TEXT("@")))
			{
				bAvailable |= Trimmed == TEXT("@available{MinUploadedAtFNVersion := 4500}");
				bExperimental |= Trimmed == TEXT("@experimental");
				continue;
			}
			if (Trimmed.Contains(TEXT(":(/Verse.org/Assets:)font_family = "), ESearchCase::CaseSensitive))
			{
				++(bAvailable && bExperimental ? Values.Gated : Values.Ungated);
			}
			bAvailable = false;
			bExperimental = false;
		}
		return Values;
	}

	/** Checks what the digest of a project with internal API access holds for a runtime font at each upload version. */
	void CheckDigestGate(FAutomationTestBase& Test, const IPlugin& HostPlugin, const UFont& Roboto, const TCHAR* What)
	{
		for (const int32 UploadedAt : { 4400, 4499, 4500 })
		{
			// A font per version, as a manifest of the same font may be cached.
			const FTestFont TestFont(HostPlugin, Roboto);
			TGuardConsoleVariable<int32> UploadedAtGuard(TEXT("Verse.UploadedAtFNVersion"), UploadedAt);
			const FFontFamilyValues Values = CountFontFamilyValues(GenerateManifest(Test, *TestFont.Font));
			if (UploadedAt < 4500)
			{
				// A package uploaded before 45.00 cannot name font_family even in a definition gated at 45.00.
				Test.TestEqual(FString::Printf(TEXT("%s: a %d internal digest has no font_family value"),
					What, UploadedAt), Values.Gated + Values.Ungated, 0);
			}
			else
			{
				Test.TestEqual(FString::Printf(TEXT("%s: a %d internal digest has no ungated font_family value"),
					What, UploadedAt), Values.Ungated, 0);
				Test.TestEqual(FString::Printf(
					TEXT("%s: a %d internal digest has the font as a gated font_family value"), What, UploadedAt),
					Values.Gated, 1);
			}
		}
	}
} // namespace UE::VerseAssets::Fonts::Tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyDigestGateTest,
	"System.Verse.Fonts.DigestGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyDigestGateTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;

	// Fortnite lists font_family in VerseFortnite's VerseEngine.ini, at the version the type is available at.
	if (IPluginManager::Get().FindEnabledPlugin(TEXT("VerseFortnite")))
	{
		const FVerseAssetConfig* Config =
			GetDefault<UVerseAssetsConfig>()->GetAssetConfig(FScopedFontFamilyAssetConfig::AssetType);
		if (TestNotNull(TEXT("VerseFortnite lists font_family in VerseAssetsConfig"), Config))
		{
			TestEqual(TEXT("font_family's PublicVersion"), Config->PublicVersion, 4500u);
			TestEqual(TEXT("font_family's MinUploadedAtFNVersion"), Config->MinUploadedAtFNVersion, 4500u);
		}
	}

	// font_family is available from 45.00, so an internal digest uploaded earlier must not hold a value of it.
	const TSharedPtr<IPlugin> HostPlugin = FindHostPluginOrSkip(*this, /*bInternal*/ true);
	const UFont* Roboto = LoadObject<UFont>(nullptr, *GetDefaultFontFamilyPath().ToString());
	if (!HostPlugin || !TestNotNull(TEXT("Roboto loads"), Roboto))
	{
		return true;
	}
	CheckDigestGate(*this, *HostPlugin, *Roboto, TEXT("Project config"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyDigestGateUnlistedTest,
	"System.Verse.Fonts.DigestGateUnlisted",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyDigestGateUnlistedTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;

	const TSharedPtr<IPlugin> HostPlugin = FindHostPluginOrSkip(*this, /*bInternal*/ true);
	const UFont* Roboto = LoadObject<UFont>(nullptr, *GetDefaultFontFamilyPath().ToString());
	if (!HostPlugin || !TestNotNull(TEXT("Roboto loads"), Roboto))
	{
		return true;
	}

	// A project that does not list font_family still gets its fonts from 45.00, gated as if listed at 45.00.
	const FScopedFontFamilyAssetConfig Unlisted(/*Version*/ {});
	if (TestTrue(TEXT("font_family is unlisted for the test"), Unlisted.IsSet()))
	{
		CheckDigestGate(*this, *HostPlugin, *Roboto, TEXT("Unlisted"));
	}
	return true;
}

namespace UE::VerseAssets::Fonts::Tests
{
	/**
	 * Queries Reflector for the redirector Asset and writes what its fragments emit as aliases, for a digest of the
	 * package at PackageVersePath uploaded at UploadedAt, from its module at CurrentPath.
	 */
	FString ReflectRedirectorAlias(const verse::FontReflection::FFontFamilyReflection& Reflector,
		const ::Verse::AssetReflection::FAsset& Asset, uint32 UploadedAt, const char* PackageVersePath,
		const char* CurrentPath, int32& OutFragments)
	{
		using namespace ::Verse::AssetReflection;

		const UVerseAssetsConfig& AssetsConfig = *GetDefault<UVerseAssetsConfig>();
		const FInstancedAssetQueryInput QueryInput{ .Asset = Asset, .AssetsConfig = AssetsConfig,
			.bIsSceneGraphEnabled = true, .bProjectRequiresInternalAPI = true, .bIsRedirector = true,
			.VerseUploadedAtFNVersion = UploadedAt };
		TSet<FString> LoadingAssets;
		TArray<int> LoadingAssetIds;
		FInstancedAssetQueryOutput QueryOutput(LoadingAssets, LoadingAssetIds);
		Reflector.Query(QueryOutput, QueryInput);
		OutFragments = QueryOutput.Fragments.Num();

		uLang::CUTF8StringBuilder Manifest;
		uLang::CUTF8StringBuilder Notes;
		uLang::CUTF8StringBuilder Redirectors;
		TSet<uLang::CUTF8String> UsingPaths;
		TSet<uLang::CUTF8String> Dependencies;
		TSet<FSoftObjectPath> Imports;
		FInstancedAssetReflectionOutput Output{ Manifest, Notes, Redirectors, UsingPaths, Dependencies, Imports };
		const uLang::CUTF8String VersePath(PackageVersePath);
		const uLang::CUTF8String ModulePath(CurrentPath);
		const uLang::TSet<uLang::CUTF8String> ReservedWords;
		::Verse::FIndent::FactoryType Indents;
		const FInstancedAssetReflectionInput Input{ .Asset = Asset,
			.Definitions = MakeArrayView(QueryOutput.Definitions),
			.AssetsConfig = AssetsConfig, .PackageVersePath = VersePath, .ReservedWords = ReservedWords,
			.VerseUploadedAtFNVersion = UploadedAt, .CurrentPath = ModulePath, .Indent = Indents.Indent(0),
			.RootModule = nullptr, .bIsValidModulePath = true, .bProjectRequiresInternalAPI = true,
			.bIsSceneGraphEnabled = true };
		for (const FInstancedAssetQueryOutput::FFragment& Fragment : QueryOutput.Fragments)
		{
			Fragment.Function(Output, Input);
		}
		return UTF8_TO_TCHAR(*Redirectors);
	}

	/** The line of Alias that defines the alias, unindented. */
	FString FindAliasDefinition(const FString& Alias)
	{
		TArray<FString> Lines;
		Alias.ParseIntoArrayLines(Lines);
		for (const FString& Line : Lines)
		{
			const FString Trimmed = Line.TrimStartAndEnd();
			if (!Trimmed.StartsWith(TEXT("@")))
			{
				return Trimmed;
			}
		}
		return FString();
	}
} // namespace UE::VerseAssets::Fonts::Tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyRedirectorAliasTest,
	"System.Verse.Fonts.RedirectorAlias",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyRedirectorAliasTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;
	using namespace ::Verse::AssetReflection;

	const UFont* Roboto = LoadObject<UFont>(nullptr, *GetDefaultFontFamilyPath().ToString());
	UVerseClass* FontFamilyClass = Cast<UVerseClass>(verse::font_family::StaticClass());
	const FVniTypeDesc* ClassDesc = FontFamilyClass ? FontFamilyClass->GetNativeTypeDesc() : nullptr;
	if (!TestNotNull(TEXT("Roboto loads"), Roboto) || !TestNotNull(TEXT("font_family type description"), ClassDesc))
	{
		return false;
	}

	// What renaming a runtime font leaves behind: the font at its new path and a redirector at its old one.
	const FString Root = FString::Printf(TEXT("/Temp/FontFamilyRedirectorTest_%s"), *FGuid::NewGuid().ToString());
	UPackage* NewPackage = CreatePackage(*(Root / TEXT("NewSans")));
	UPackage* OldPackage = CreatePackage(*(Root / TEXT("OldSans")));
	NewPackage->SetFlags(RF_Transient);
	OldPackage->SetFlags(RF_Transient);
	UFont* Runtime = DuplicateObject<UFont>(Roboto, NewPackage, TEXT("NewSans"));
	UFont* Offline = NewObject<UFont>(NewPackage, TEXT("NewOffline"), RF_Public | RF_Transient);
	Offline->FontCacheType = EFontCacheType::Offline;
	UObjectRedirector* Redirector = NewObject<UObjectRedirector>(OldPackage, TEXT("OldSans"), RF_Public | RF_Transient);
	Redirector->DestinationObject = Runtime;
	ON_SCOPE_EXIT
	{
		for (UObject* Object : { static_cast<UObject*>(Redirector), static_cast<UObject*>(Offline),
			static_cast<UObject*>(Runtime),
			static_cast<UObject*>(OldPackage), static_cast<UObject*>(NewPackage) })
		{
			Object->MarkAsGarbage();
		}
	};

	const FAssetType Type{ .ClassDesc = *ClassDesc, .PublifiedClassDesc = *ClassDesc, .bIsInternal = true };
	const FAssetData RedirectorData(Redirector);
	const FAssetData TargetData(Runtime);
	const verse::FontReflection::FFontFamilyReflection Reflector(verse::font_family::StaticClass()->GetName());

	FVerseAssetConfig Listed;
	Listed.AssetType = TEXT("Assets_font_family");
	Listed.PublicVersion = 4500;
	Listed.MinUploadedAtFNVersion = 4500;

	// A configured gate before 45.00 must not let the alias appear before the value it names.
	FVerseAssetConfig ListedEarly = Listed;
	ListedEarly.PublicVersion = 4400;
	ListedEarly.MinUploadedAtFNVersion = 4400;

	auto ReflectAlias = [&](const FVerseAssetConfig* Config, uint32 UploadedAt, int32& OutFragments)
	{
		const FAsset Asset{ .Data = RedirectorData, .Type = Type, .RedirectorTarget = TargetData,
			.AssetTypeConfig = Config };
		return ReflectRedirectorAlias(Reflector, Asset, UploadedAt, "/localhost/FontFamilyRedirectorTest", "OldSans",
			OutFragments);
	};

	struct FCase
	{
		const TCHAR* What;
		const FVerseAssetConfig* Config;
	};
	const FCase Cases[] = {
		{ TEXT("Listed"), &Listed },
		{ TEXT("Listed at 44.00"), &ListedEarly },
		{ TEXT("Unlisted"), nullptr },
	};
	for (const FCase& Case : Cases)
	{
		const TCHAR* What = Case.What;
		const FVerseAssetConfig* Config = Case.Config;
		int32 Fragments = 0;
		const FString Alias = ReflectAlias(Config, 4500, Fragments);
		AddInfo(FString::Printf(TEXT("%s redirectors:\n%s"), What, *Alias));
		// A class alias is a fragment with no definition of its own, so the fragments are what is counted.
		TestEqual(FString::Printf(TEXT("%s: under Scene Graph a font redirector is reflected as an alias"), What),
			Fragments, 1);
		const int32 AvailableIndex =
			Alias.Find(TEXT("@available{MinUploadedAtFNVersion := 4500}\n"), ESearchCase::CaseSensitive);
		const int32 ExperimentalIndex = Alias.Find(TEXT("@experimental\n"), ESearchCase::CaseSensitive);
		const int32 DeprecatedIndex = Alias.Find(TEXT("@deprecated{"), ESearchCase::CaseSensitive);
		TestTrue(FString::Printf(TEXT("%s: the alias keeps the old name"), What),
			Alias.Contains(TEXT("OldSans"), ESearchCase::CaseSensitive));
		TestTrue(FString::Printf(TEXT("%s: the alias is deprecated"), What), DeprecatedIndex != INDEX_NONE);
		TestTrue(FString::Printf(TEXT("%s: the alias is gated at 45.00"), What),
			AvailableIndex != INDEX_NONE && AvailableIndex < DeprecatedIndex);
		TestEqual(FString::Printf(TEXT("%s: the alias has one @available"), What),
			FString(Alias).ReplaceInline(TEXT("@available{"), TEXT("")), 1);
		TestTrue(FString::Printf(TEXT("%s: the alias of an experimental value is experimental"), What),
			ExperimentalIndex != INDEX_NONE && ExperimentalIndex < DeprecatedIndex);
		// The value has an explicit type, so the alias names it too rather than deducing one with ":=".
		const FString Definition = FindAliasDefinition(Alias);
		TestTrue(FString::Printf(TEXT("%s: the alias is typed font_family (%s)"), What, *Definition),
			Definition.Contains(TEXT(":(/Verse.org/Assets:)font_family= "), ESearchCase::CaseSensitive)
			&& Definition.EndsWith(TEXT("NewSans"), ESearchCase::CaseSensitive));

		// A digest uploaded before 45.00 gets no font values, so a redirector gets no alias either.
		int32 BeforeGateFragments = 0;
		ReflectAlias(Config, 4499, BeforeGateFragments);
		TestEqual(FString::Printf(TEXT("%s: a font redirector in a 44.99 digest is not reflected"), What),
			BeforeGateFragments, 0);
	}

	// An offline font gets no value at its new path, so its redirector gets no alias.
	Redirector->DestinationObject = Offline;
	int32 OfflineFragments = 0;
	TestTrue(TEXT("A redirector to an offline font gets no alias"),
		ReflectAlias(&Listed, 4500, OfflineFragments).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyGatedFontModuleTest,
	"System.Verse.Fonts.GatedFontModule",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyGatedFontModuleTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;

	const TSharedPtr<IPlugin> HostPlugin = FindHostPluginOrSkip(*this, /*bInternal*/ true);
	const UFont* Roboto = LoadObject<UFont>(nullptr, *GetDefaultFontFamilyPath().ToString());
	if (!HostPlugin || !TestNotNull(TEXT("Roboto loads"), Roboto))
	{
		return true;
	}

	for (const int32 UploadedAt : { 4499, 4500 })
	{
		// A texture named Shared and a font in a folder named Shared next to it: a reflected font puts the texture's
		// name on a module too.
		const FString Root = FString::Printf(TEXT("/%s/FontFamilyModuleTest_%s"),
			*HostPlugin->GetName(), *FGuid::NewGuid().ToString());
		UPackage* TexturePackage = CreatePackage(*(Root / TEXT("Shared")));
		UPackage* FontPackage = CreatePackage(*(Root / TEXT("Shared") / TEXT("NestedSans")));
		TexturePackage->SetFlags(RF_Transient);
		FontPackage->SetFlags(RF_Transient);
		UTexture2D* Texture = NewObject<UTexture2D>(TexturePackage, TEXT("Shared"), RF_Public | RF_Transient);
		UFont* Font = DuplicateObject<UFont>(Roboto, FontPackage, TEXT("NestedSans"));
		ON_SCOPE_EXIT
		{
			for (UObject* Object : { static_cast<UObject*>(Texture), static_cast<UObject*>(Font),
				static_cast<UObject*>(TexturePackage), static_cast<UObject*>(FontPackage) })
			{
				Object->MarkAsGarbage();
			}
		};

		TGuardConsoleVariable<int32> UploadedAtGuard(TEXT("Verse.UploadedAtFNVersion"), UploadedAt);
		const UObject* const Objects[] = { Texture, Font };
		const FString Manifest = GenerateManifest(*this, Objects);
		const bool bConflict = Manifest.Contains(TEXT("Assets whose names conflict with identically-named modules"),
			ESearchCase::CaseSensitive);
		if (UploadedAt < 4500)
		{
			TestFalse(TEXT("A 4499 internal digest: a font that is not reflected leaves its folder's name free"),
				bConflict);
			TestTrue(TEXT("A 4499 internal digest has the same-named texture"),
				Manifest.Contains(TEXT(":(/Verse.org/Assets:)texture = "), ESearchCase::CaseSensitive));
		}
		else
		{
			// Shows that the setup produces the conflict once the font is reflected.
			TestTrue(TEXT("A 4500 internal digest: the reflected font's module conflicts with the texture"), bConflict);
		}
	}

	// An offline font gets no value, so it must not claim its folder either.
	{
		const FString Root = FString::Printf(TEXT("/%s/FontFamilyModuleTest_%s"),
			*HostPlugin->GetName(), *FGuid::NewGuid().ToString());
		UPackage* TexturePackage = CreatePackage(*(Root / TEXT("Shared")));
		UPackage* FontPackage = CreatePackage(*(Root / TEXT("Shared") / TEXT("NestedOffline")));
		TexturePackage->SetFlags(RF_Transient);
		FontPackage->SetFlags(RF_Transient);
		UTexture2D* Texture = NewObject<UTexture2D>(TexturePackage, TEXT("Shared"), RF_Public | RF_Transient);
		UFont* Font = NewObject<UFont>(FontPackage, TEXT("NestedOffline"), RF_Public | RF_Transient);
		Font->FontCacheType = EFontCacheType::Offline;
		ON_SCOPE_EXIT
		{
			for (UObject* Object : { static_cast<UObject*>(Texture), static_cast<UObject*>(Font),
				static_cast<UObject*>(TexturePackage), static_cast<UObject*>(FontPackage) })
			{
				Object->MarkAsGarbage();
			}
		};

		TGuardConsoleVariable<int32> UploadedAtGuard(TEXT("Verse.UploadedAtFNVersion"), 4500);
		const UObject* const Objects[] = { Texture, Font };
		const FString Manifest = GenerateManifest(*this, Objects);
		TestFalse(TEXT("A 4500 internal digest: an offline font leaves its folder's name free"),
			Manifest.Contains(TEXT("Assets whose names conflict with identically-named modules"),
				ESearchCase::CaseSensitive));
		TestTrue(TEXT("A 4500 internal digest has the texture next to the offline font's folder"),
			Manifest.Contains(TEXT(":(/Verse.org/Assets:)texture = "), ESearchCase::CaseSensitive));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyConfigHashTest,
	"System.Verse.Fonts.ConfigHash",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyConfigHashTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts::Tests;

	const verse::FontReflection::FFontFamilyReflection Reflector(verse::font_family::StaticClass()->GetName());
	TestEqual(TEXT("The reflector's asset type is the one VerseAssetsConfig lists"), Reflector.GetAssetTypeName(),
		FString(FScopedFontFamilyAssetConfig::AssetType));

	// The cached manifest is keyed by the reflection config hash, so it must change with what Query depends on.
	auto HashWith = [&Reflector](TOptional<uint32> PublicVersion, TOptional<uint32> MinUploadedAtFNVersion)
	{
		const FScopedFontFamilyAssetConfig Config(PublicVersion, MinUploadedAtFNVersion);
		return Config.IsSet() ? TOptional<uint32>(Reflector.GetReflectionConfigHash()) : TOptional<uint32>();
	};
	const TOptional<uint32> Listed = HashWith(4500, 4500);
	if (!TestTrue(TEXT("font_family is listed for the test"), Listed.IsSet()))
	{
		return false;
	}
	TestNotEqual(TEXT("Changing PublicVersion changes the hash"), HashWith(4600, 4500).Get(0), *Listed);
	TestNotEqual(TEXT("Changing the gate changes the hash"), HashWith(4500, 4600).Get(0), *Listed);
	TestEqual(TEXT("A gate before 45.00 hashes like 45.00, where it takes effect"), HashWith(4500, 4400).Get(0),
		*Listed);
	TestEqual(TEXT("An unlisted config hashes like one listed at 45.00"), HashWith({}, {}).Get(0), *Listed);
	return true;
}
namespace UE::VerseAssets::Fonts::Tests
{
	/**
	 * Compiles Source (semantic analysis only) as the one file of an InternalUser package that depends on the
	 * editor's /Verse.org/Assets, uploaded at UploadedAt. Returns false when the build cannot be set up.
	 * OutErrors gets the build failures of that package only, and OutNumOtherErrors counts the others. With
	 * bAddBrokenSibling, the build also has a package whose dependency it leaves out, which fails the build without
	 * touching the digest package.
	 */
	bool CompileWithVerseAssets(FAutomationTestBase& Test, const FString& Source, int32 UploadedAt,
		TArray<FSolDiagnosticInfo>& OutErrors, bool bAddBrokenSibling = false, int32* OutNumOtherErrors = nullptr)
	{
		// Builds a Verse project through ISolarisModule/ISolarisIde, which are AutoRTFM-disabled; never runs in a transaction.
		AutoRTFM::UnreachableIfClosed();
		const FString Guid = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString PackageName = TEXT("FontFamilyDigestCompileTest_") + Guid;
		// Neither name contains PackageName, so their diagnostics are not taken for the digest package's.
		const FString SiblingName = TEXT("FontFamilyDigestSibling_") + Guid;
		const FString MissingName = TEXT("FontFamilyDigestMissing_") + Guid;
		FVerseProjectContainer Container;
		FVersePackageContainer& Package = Container.Packages.AddDefaulted_GetRef();
		Package.Name = PackageName;
		Package.DirPath = TEXT("/generated_in_memory/");
		Package.PackageType = EVersePackageType::Content;
		Package.Settings.VersePath = TEXT("/localhost/FontFamilyDigestCompileTest");
		Package.Settings.VerseScope = EVersePackageScope::InternalUser;
		Package.Settings.bAllowExperimental = true;
		Package.Settings.DependencyPackages = { TEXT("VerseEngine/VerseAssets"), TEXT("Verse/Verse") };
		FVerseSourceFile& SourceFile = Package.SourceFiles.AddDefaulted_GetRef();
		// Named after the package, so a diagnostic's file tells which package it belongs to.
		SourceFile.Filename = Package.DirPath + PackageName + TEXT(".verse");
		const FTCHARToUTF8 SourceUtf8(*Source);
		SourceFile.SetSourceCode(MakeArrayView(reinterpret_cast<const uint8*>(SourceUtf8.Get()), SourceUtf8.Length()));
		const FString PackageFilePath = SourceFile.Filename;

		// The packages the build compiles. The dependency of the sibling is not among them, so the build leaves it
		// out, as it does editor packages the editor has not compiled, and the sibling fails.
		TArray<FString> PackageRoots = { PackageName };
		TArray<FString> MountRoots = { PackageName };
		if (bAddBrokenSibling)
		{
			const auto AddPackage =
				[&Container](const FString& Name, const TCHAR* VersePath, const TArray<FString>& Dependencies)
			{
				FVersePackageContainer& Added = Container.Packages.AddDefaulted_GetRef();
				Added.Name = Name;
				Added.DirPath = TEXT("/generated_in_memory/");
				Added.PackageType = EVersePackageType::Content;
				Added.Settings.VersePath = VersePath;
				Added.Settings.VerseScope = EVersePackageScope::InternalUser;
				Added.Settings.DependencyPackages = Dependencies;
				FVerseSourceFile& AddedFile = Added.SourceFiles.AddDefaulted_GetRef();
				AddedFile.Filename = Added.DirPath + Name + TEXT(".verse");
				static const ANSICHAR AddedSource[] = "Value:int = 0\n";
				AddedFile.SetSourceCode(
					MakeArrayView(reinterpret_cast<const uint8*>(AddedSource), UE_ARRAY_COUNT(AddedSource) - 1));
			};
			AddPackage(MissingName, TEXT("/localhost/FontFamilyDigestMissing"), { TEXT("Verse/Verse") });
			AddPackage(SiblingName, TEXT("/localhost/FontFamilyDigestSibling"), { MissingName, TEXT("Verse/Verse") });
			PackageRoots.Add(SiblingName);
			MountRoots.Append({ SiblingName, MissingName });
		}

		// Editor code paths can fatal on a package root that has no mount point.
		TArray<TPair<FString, FString>> MountPoints;
		for (const FString& Root : MountRoots)
		{
			MountPoints.Emplace(
				FString::Printf(TEXT("/%s/"), *Root), FPaths::ProjectIntermediateDir() / Root / TEXT(""));
			FPackageName::RegisterMountPoint(MountPoints.Last().Key, MountPoints.Last().Value);
		}
		ON_SCOPE_EXIT
		{
			for (const TPair<FString, FString>& MountPoint : MountPoints)
			{
				FPackageName::UnRegisterMountPoint(MountPoint.Key, MountPoint.Value);
			}
		};

		// Other packages of the build can fail on their own, as editor packages do that depend on one the build
		// leaves out.
		const FString QuotedPackageName = TEXT("`") + PackageName + TEXT("`");
		int32 NumOtherErrors = 0;
		const TSharedRef<ISolarisIdeDiagnostics> Diagnostics = MakeIdeDiagnostics(
			[&OutErrors, &NumOtherErrors, &PackageFilePath, &QuotedPackageName](const FSolDiagnostic& Diagnostic)
			{
				if (!Diagnostic.IsBuildFailure())
				{
					return;
				}
				if (Diagnostic.Location.FilePath == PackageFilePath
					|| Diagnostic.Info.Message.Contains(QuotedPackageName, ESearchCase::CaseSensitive))
				{
					OutErrors.Add(Diagnostic.Info);
				}
				else
				{
					++NumOtherErrors;
				}
			});
		ISolarisModule& Solaris = ISolarisModule::Get();
		const TOptional<TSharedRef<ISolIdeSourceProject>> SourceProject =
			Solaris.CreateProjectSource(*PackageName, ISolarisModule::EBuildMode::Incremental, Diagnostics, &Container);
		if (!Test.TestTrue(TEXT("The Verse project for the digest is created"), SourceProject.IsSet()))
		{
			return false;
		}

		// The editor's compiled packages, /Verse.org/Assets among them, become external: their digests are used as is.
		const uLang::SBuildParams BuildParams{ ._bGenerateDigests = true, ._bGenerateCode = true };
		ISolarisModule::FIncrementalizeOutcome Outcome;
		Solaris.IncrementalizeProjectSource(
			*SourceProject, BuildParams, ISolarisModule::EBuildMode::Incremental, &Outcome);
		const FName PackageFName(*PackageName);
		const ISolarisModule::EPackageIncrementalOutcome* PackageOutcome = Outcome.PackageOutcomes.Find(PackageFName);
		if (!Test.TestTrue(TEXT("The digest package is compiled"),
			PackageOutcome && *PackageOutcome == ISolarisModule::EPackageIncrementalOutcome::WillBeCompiled))
		{
			return false;
		}
		// Only PackageRoots are compiled. Other packages the editor has not compiled are left out, which fails the
		// editor packages that depend on them.
		(*SourceProject)->GetProject()->_Packages.RemoveAll(
			[&Outcome, &PackageRoots](const uLang::CSourceProject::SPackage& Entry)
			{
				if (!Entry._Package.IsValid())
				{
					return false;
				}
				const FName EntryName(*Entry._Package->GetName());
				const ISolarisModule::EPackageIncrementalOutcome* EntryOutcome = Outcome.PackageOutcomes.Find(EntryName);
				return !PackageRoots.Contains(EntryName.ToString()) && EntryOutcome
					&& *EntryOutcome == ISolarisModule::EPackageIncrementalOutcome::WillBeCompiled;
			});

		FSolIdeConfig Config;
		Config.bAllowExperimental = true;
		const TSharedRef<ISolarisIde> Ide = Solaris.MakeDevEnvironment(Config);
		if (!Test.TestTrue(TEXT("The dev environment accepts the project"), Ide->SetSourceProject(*SourceProject)))
		{
			return false;
		}
		FSolIdeBuildSettings Settings;
		Settings.bSemanticAnalysisOnly = true;
		IConsoleVariable* UploadedAtVariable =
			IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.UploadedAtFNVersion"));
		if (!Test.TestNotNull(TEXT("Verse.UploadedAtFNVersion exists"), UploadedAtVariable))
		{
			return false;
		}
		// A value set from the console outranks SetByCode and would keep the build at its version. Setting at the
		// current priority overrides it, and restoring at that priority leaves the variable as it was.
		const EConsoleVariableFlags SetBy = static_cast<EConsoleVariableFlags>(
			FMath::Max<uint32>(UploadedAtVariable->GetFlags() & ECVF_SetByMask, ECVF_SetByCode));
		TGuardConsoleVariable<int32> UploadedAtGuard(UploadedAtVariable, UploadedAt, SetBy);
		if (!Test.TestEqual(TEXT("The build runs at the upload version asked for"), UploadedAtVariable->GetInt(),
			UploadedAt))
		{
			return false;
		}
		const bool bBuilt = Ide->BuildAll(Settings, Diagnostics);
		for (const FSolDiagnosticInfo& Error : OutErrors)
		{
			Test.AddInfo(FString::Printf(TEXT("%d at %d: %s"), Error.ReferenceCode, UploadedAt, *Error.Message));
		}
		if (NumOtherErrors > 0)
		{
			Test.AddInfo(FString::Printf(
				TEXT("%d build errors at %d are outside %s"), NumOtherErrors, UploadedAt, *PackageName));
		}
		if (!OutErrors.IsEmpty())
		{
			Test.TestFalse(TEXT("Errors in the digest package fail the build"), bBuilt);
		}
		if (!bBuilt)
		{
			Test.TestTrue(TEXT("A failed build reports errors"), !OutErrors.IsEmpty() || NumOtherErrors > 0);
		}
		if (OutNumOtherErrors)
		{
			*OutNumOtherErrors = NumOtherErrors;
		}
		return true;
	}

	/** Sets an int variable from the console for the guard's lifetime, then puts back its value and priority. */
	struct FScopedConsoleValue
	{
		FScopedConsoleValue(FAutomationTestBase& InTest, IConsoleVariable& InVariable, int32 Value)
			: Test(InTest)
			, Variable(InVariable)
			, ValueBefore(InVariable.GetInt())
			, SetByBefore(static_cast<EConsoleVariableFlags>(InVariable.GetFlags() & ECVF_SetByMask))
		{
			Variable.Set(Value, ECVF_SetByConsole);
		}

		~FScopedConsoleValue()
		{
			// Unsetting would also remove a console value that was there before, exposing a lower priority's value.
			if (SetByBefore == ECVF_SetByConsole)
			{
				Variable.Set(ValueBefore, ECVF_SetByConsole);
			}
			else
			{
				Variable.Unset(ECVF_SetByConsole);
			}
			Test.TestEqual(FString::Printf(TEXT("The variable set from the console is restored to %d"), ValueBefore),
				Variable.GetInt(), ValueBefore);
			Test.TestEqual(TEXT("The variable set from the console is restored at its priority"),
				static_cast<uint32>(Variable.GetFlags() & ECVF_SetByMask), static_cast<uint32>(SetByBefore));
		}

		FScopedConsoleValue(const FScopedConsoleValue&) = delete;
		FScopedConsoleValue& operator=(const FScopedConsoleValue&) = delete;

	private:
		FAutomationTestBase& Test;
		IConsoleVariable& Variable;
		const int32 ValueBefore;
		const EConsoleVariableFlags SetByBefore;
	};

	bool HasErrorCode(const TArray<FSolDiagnosticInfo>& Errors, uint16 Code)
	{
		return Errors.ContainsByPredicate(
			[Code](const FSolDiagnosticInfo& Error) { return Error.ReferenceCode == Code; });
	}

	/** The attribute and definition lines of the manifest's font_family value, unindented. */
	FString ExtractFontFamilyValue(const FString& Manifest)
	{
		TArray<FString> Lines;
		Manifest.ParseIntoArrayLines(Lines, /*bCullEmpty*/ false);
		TArray<FString> Value;
		for (const FString& Line : Lines)
		{
			const FString Trimmed = Line.TrimStartAndEnd();
			if (Trimmed.StartsWith(TEXT("@")))
			{
				Value.Add(Trimmed);
				continue;
			}
			if (Trimmed.Contains(TEXT(":(/Verse.org/Assets:)font_family = "), ESearchCase::CaseSensitive))
			{
				Value.Add(Trimmed);
				return FString::Join(Value, TEXT("\n"));
			}
			Value.Reset();
		}
		return FString();
	}
} // namespace UE::VerseAssets::Fonts::Tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyDigestCompilesTest,
	"System.Verse.Fonts.DigestCompiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyDigestCompilesTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;

	const TSharedPtr<IPlugin> HostPlugin = FindHostPluginOrSkip(*this, /*bInternal*/ true);
	const UFont* Roboto = LoadObject<UFont>(nullptr, *GetDefaultFontFamilyPath().ToString());
	if (!HostPlugin || !TestNotNull(TEXT("Roboto loads"), Roboto))
	{
		return true;
	}

	const FTestFont TestFont(*HostPlugin, *Roboto);
	FString Value;
	{
		TGuardConsoleVariable<int32> UploadedAt(TEXT("Verse.UploadedAtFNVersion"), 4500);
		Value = ExtractFontFamilyValue(GenerateManifest(*this, *TestFont.Font));
	}
	if (!TestFalse(TEXT("A 45.00 digest has a font_family value"), Value.IsEmpty()))
	{
		return false;
	}
	const FString Uses = TEXT("using { /Verse.org/Assets }\nusing { /Verse.org/Native }\n");

	TestTrue(TEXT("The value is gated at 45.00"),
		Value.StartsWith(TEXT("@available{MinUploadedAtFNVersion := 4500}\n"), ESearchCase::CaseSensitive));

	// The value as the digest writes it compiles against the real /Verse.org/Assets at 45.00.
	{
		TArray<FSolDiagnosticInfo> Errors;
		if (CompileWithVerseAssets(*this, Uses + Value + TEXT("\n"), 4500, Errors))
		{
			TestTrue(TEXT("The digest's font_family value compiles at 45.00"), Errors.IsEmpty());
		}
	}

	// A package elsewhere in the build that fails, as editor packages do when the build leaves out one they depend
	// on, leaves the value's own package without errors, and the value is still checked.
	{
		TArray<FSolDiagnosticInfo> Errors;
		int32 NumOtherErrors = 0;
		if (CompileWithVerseAssets(*this, Uses + Value + TEXT("\n"), 4500, Errors, /*bAddBrokenSibling*/ true,
			&NumOtherErrors))
		{
			TestTrue(TEXT("The sibling package fails the build"), NumOtherErrors > 0);
			TestTrue(TEXT("The value compiles at 45.00 next to a package that fails"), Errors.IsEmpty());
		}

		const FString MissingTypeface = Value.Replace(TEXT("TypefaceName := \"Regular\", "), TEXT(""));
		TArray<FSolDiagnosticInfo> MissingTypefaceErrors;
		if (CompileWithVerseAssets(*this, Uses + MissingTypeface + TEXT("\n"), 4500, MissingTypefaceErrors,
			/*bAddBrokenSibling*/ true))
		{
			TestTrue(TEXT("Next to a package that fails, a face without its TypefaceName still fails (3600)"),
				HasErrorCode(MissingTypefaceErrors, 3600));
		}
	}

	// Before 45.00 even the gated value names an unknown font_family, which is why such digests get no value.
	// The upload version is first set from the console, which outranks code. The outer console value stands for one
	// set before the test, which the inner guard must put back rather than remove.
	{
		IConsoleVariable* UploadedAtVariable =
			IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.UploadedAtFNVersion"));
		if (!TestNotNull(TEXT("Verse.UploadedAtFNVersion exists"), UploadedAtVariable))
		{
			return false;
		}
		const FScopedConsoleValue EarlierConsoleValue(*this, *UploadedAtVariable, 4501);
		const FScopedConsoleValue ConsoleValue(*this, *UploadedAtVariable, 4500);
		TArray<FSolDiagnosticInfo> Errors;
		if (CompileWithVerseAssets(*this, Uses + Value + TEXT("\n"), 4499, Errors))
		{
			TestTrue(TEXT("The value fails at 44.99 with an unknown identifier (3506)"), HasErrorCode(Errors, 3506));
		}
	}

	// The compile sees the fields: TypefaceName has no default, so a face without it is not a font_face_desc.
	{
		const FString MissingTypeface = Value.Replace(TEXT("TypefaceName := \"Regular\", "), TEXT(""));
		TestNotEqual(TEXT("The first face is Regular"), MissingTypeface, Value);
		TArray<FSolDiagnosticInfo> Errors;
		if (CompileWithVerseAssets(*this, Uses + MissingTypeface + TEXT("\n"), 4500, Errors))
		{
			TestTrue(TEXT("A face without its TypefaceName fails to compile (3600)"), HasErrorCode(Errors, 3600));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyRedirectorAliasCompilesTest,
	"System.Verse.Fonts.RedirectorAliasCompiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyRedirectorAliasCompilesTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;
	using namespace ::Verse::AssetReflection;

	const TSharedPtr<IPlugin> HostPlugin = FindHostPluginOrSkip(*this, /*bInternal*/ true);
	const UFont* Roboto = LoadObject<UFont>(nullptr, *GetDefaultFontFamilyPath().ToString());
	if (!HostPlugin || !TestNotNull(TEXT("Roboto loads"), Roboto))
	{
		return true;
	}
	UVerseClass* FontFamilyClass = Cast<UVerseClass>(verse::font_family::StaticClass());
	const FVniTypeDesc* ClassDesc = FontFamilyClass ? FontFamilyClass->GetNativeTypeDesc() : nullptr;
	if (!TestNotNull(TEXT("font_family type description"), ClassDesc))
	{
		return false;
	}

	// Unique names, as the alias and its target are compiled side by side at the root of one package.
	const FString Suffix = FGuid::NewGuid().ToString();
	const FString NewName = TEXT("NewSans_") + Suffix;
	const FString OldName = TEXT("OldSans_") + Suffix;

	// The target value as a 45.00 digest writes it.
	const FTestFont NewFont(*HostPlugin, *Roboto, *NewName);
	FString Value;
	{
		TGuardConsoleVariable<int32> UploadedAt(TEXT("Verse.UploadedAtFNVersion"), 4500);
		Value = ExtractFontFamilyValue(GenerateManifest(*this, *NewFont.Font));
	}
	if (!TestFalse(TEXT("A 45.00 digest has a font_family value"), Value.IsEmpty()))
	{
		return false;
	}

	// A font renamed from OldName to NewName in a package root, so the alias names the value above.
	UPackage* TargetPackage = CreatePackage(*(TEXT("/Temp/") + NewName));
	UPackage* RedirectorPackage = CreatePackage(*(TEXT("/Temp/") + OldName));
	TargetPackage->SetFlags(RF_Transient);
	RedirectorPackage->SetFlags(RF_Transient);
	UFont* Target = DuplicateObject<UFont>(Roboto, TargetPackage, *NewName);
	UObjectRedirector* Redirector =
		NewObject<UObjectRedirector>(RedirectorPackage, *OldName, RF_Public | RF_Transient);
	Redirector->DestinationObject = Target;
	ON_SCOPE_EXIT
	{
		for (UObject* Object : { static_cast<UObject*>(Redirector), static_cast<UObject*>(Target),
			static_cast<UObject*>(RedirectorPackage), static_cast<UObject*>(TargetPackage) })
		{
			Object->MarkAsGarbage();
		}
	};

	FVerseAssetConfig Listed;
	Listed.AssetType = TEXT("Assets_font_family");
	Listed.PublicVersion = 4500;
	Listed.MinUploadedAtFNVersion = 4500;
	const FAssetType Type{ .ClassDesc = *ClassDesc, .PublifiedClassDesc = *ClassDesc, .bIsInternal = true };
	const FAsset Asset{ .Data = FAssetData(Redirector), .Type = Type, .RedirectorTarget = FAssetData(Target),
		.AssetTypeConfig = &Listed };
	const verse::FontReflection::FFontFamilyReflection Reflector(verse::font_family::StaticClass()->GetName());
	int32 Fragments = 0;
	// The Verse path of the package CompileWithVerseAssets builds.
	const FString Alias =
		ReflectRedirectorAlias(Reflector, Asset, 4500, "/localhost/FontFamilyDigestCompileTest", "", Fragments);
	if (!TestEqual(TEXT("The redirector is reflected as one alias"), Fragments, 1))
	{
		return false;
	}
	const FString Uses = TEXT("using { /Verse.org/Assets }\nusing { /Verse.org/Native }\n");

	// The alias as the reflector writes it compiles next to its target at 45.00.
	{
		TArray<FSolDiagnosticInfo> Errors;
		if (CompileWithVerseAssets(*this, Uses + Value + TEXT("\n") + Alias, 4500, Errors))
		{
			TestTrue(TEXT("The typed alias and its target compile at 45.00"), Errors.IsEmpty());
		}
	}

	// Deduced with ":=", the alias is read as a type alias, and its target is a value, not a type.
	{
		const FString Untyped =
			Alias.Replace(TEXT(":(/Verse.org/Assets:)font_family= "), TEXT(":= "), ESearchCase::CaseSensitive);
		TestNotEqual(TEXT("The alias is typed"), Untyped, Alias);
		TArray<FSolDiagnosticInfo> Errors;
		if (CompileWithVerseAssets(*this, Uses + Value + TEXT("\n") + Untyped, 4500, Errors))
		{
			TestTrue(TEXT("The untyped alias fails at 45.00, expecting a type (3547)"), HasErrorCode(Errors, 3547));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyDigestReflectionTest,
	"System.Verse.Fonts.DigestReflection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyDigestReflectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;

	// font_family values are only reflected for packages that require the internal API (InternalUser plugins).
	const TSharedPtr<IPlugin> HostPlugin = FindHostPluginOrSkip(*this, /*bInternal*/ true);
	const UFont* Roboto = LoadObject<UFont>(nullptr, *GetDefaultFontFamilyPath().ToString());
	if (!HostPlugin || !TestNotNull(TEXT("Roboto loads"), Roboto))
	{
		return true;
	}

	const FTestFont Runtime(*HostPlugin, *Roboto);
	const FTestFont Offline(*HostPlugin, *Roboto, TEXT("TestOffline"), EFontCacheType::Offline);
	// The baked values below are what a 45.00 digest holds, whatever the editor's upload version.
	TGuardConsoleVariable<int32> UploadedAt(TEXT("Verse.UploadedAtFNVersion"), 4500);
	const FString Manifest = GenerateManifest(*this, *Runtime.Font);

	// Roboto Regular per its OS/2 and hhea tables: weight class 400, upright, normal width, 2048 units per em,
	// ascender 1900 and descender -500 (line height 2400), cap height 1456, x-height 1082, '0' advance 1153.
	const FString ExpectedCall = FString::Printf(
		TEXT(":(/Verse.org/Assets:)font_family = ")
		TEXT("(/Verse.org/Assets:)MakeFontFamilyAsset((/Verse.org/Assets:)font_family, \"%s\", array{")
		TEXT("(/Verse.org/Assets:)font_face_desc{TypefaceName := \"Regular\", ")
		TEXT("Weight := 400.0, Italic := false, Width := 1.0, %s}, "),
		*Runtime.Font->GetPathName(),
#if VERSEASSETS_WITH_FONT_PROBE
		TEXT("UnitsPerEm := 2048, LineHeight := 2400, CapHeight := 1456, ExHeight := 1082, ZeroAdvance := 1153")
#else
		// Without the probe the metrics are unknown; font matching uses the default family's.
		TEXT("UnitsPerEm := 0, LineHeight := 0, CapHeight := 0, ExHeight := 0, ZeroAdvance := 0")
#endif
		);
	TestTrue(TEXT("The runtime font is a font_family value whose first face is Roboto Regular"),
		Manifest.Contains(ExpectedCall, ESearchCase::CaseSensitive));
	TestTrue(TEXT("Roboto Bold Italic is baked as weight 700 italic"),
		Manifest.Contains(TEXT("font_face_desc{TypefaceName := \"Bold Italic\", Weight := 700.0, Italic := true, ")
			TEXT("Width := 1.0, UnitsPerEm := "),
			ESearchCase::CaseSensitive));
	TestEqual(TEXT("Roboto's five faces are baked"),
		FString(Manifest).ReplaceInline(TEXT("font_face_desc{"), TEXT("")), 5);
	TestEqual(TEXT("The value is gated at 45.00 and experimental"), CountFontFamilyValues(Manifest).Gated, 1);

	const FString OfflineManifest = GenerateManifest(*this, *Offline.Font);
	TestFalse(TEXT("Offline fonts get no font_family value"),
		OfflineManifest.Contains(TEXT("font_family ="), ESearchCase::CaseSensitive));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyManifestDDCFacesTest,
	"System.Verse.Fonts.ManifestDDCFaces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyManifestDDCFacesTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;

	const TSharedPtr<IPlugin> HostPlugin = FindHostPluginOrSkip(*this, /*bInternal*/ true);
	const UFont* Roboto = LoadObject<UFont>(nullptr, *GetDefaultFontFamilyPath().ToString());
	if (!HostPlugin || !TestNotNull(TEXT("Roboto loads"), Roboto))
	{
		return true;
	}
	IConsoleVariable* ManifestDDC =
		IConsoleManager::Get().FindConsoleVariable(TEXT("Valkyrie.EnableVerseAssetReflectionDDC"));
	if (!TestNotNull(TEXT("Valkyrie.EnableVerseAssetReflectionDDC exists"), ManifestDDC))
	{
		return false;
	}

	// The Regular face is a copy in a package of its own; the Bold face is a copy saved in the font's package.
	const FTestFont TestFont(*HostPlugin, *Roboto);
	TArray<FTypefaceEntry>& Entries = TestFont.Font->GetMutableInternalCompositeFont().DefaultTypeface.Fonts;
	if (!TestTrue(TEXT("Roboto starts with Regular and Bold"), Entries.Num() >= 2
		&& Entries[0].Name == FName(TEXT("Regular")) && Entries[1].Name == FName(TEXT("Bold"))))
	{
		return false;
	}
	const UFontFace* RegularSource = Cast<UFontFace>(Entries[0].Font.GetFontFaceAsset());
	const UFontFace* BoldSource = Cast<UFontFace>(Entries[1].Font.GetFontFaceAsset());
	if (!TestNotNull(TEXT("Roboto Regular is a font face asset"), RegularSource)
		|| !TestNotNull(TEXT("Roboto Bold is a font face asset"), BoldSource))
	{
		return false;
	}
	UPackage* FacePackage = CreatePackage(
		*(FPackageName::GetLongPackagePath(TestFont.Font->GetPackage()->GetName()) / TEXT("TestSansRegular")));
	FacePackage->SetFlags(RF_Transient);
	UFontFace* Regular = DuplicateObject<UFontFace>(RegularSource, FacePackage, TEXT("TestSansRegular"));
	UFontFace* Bold = DuplicateObject<UFontFace>(BoldSource, TestFont.Font->GetPackage(), TEXT("TestSansBold"));
	ON_SCOPE_EXIT
	{
		Regular->MarkAsGarbage();
		Bold->MarkAsGarbage();
		FacePackage->MarkAsGarbage();
	};
	Entries[0].Font = FFontData(Regular, Entries[0].Font.GetSubFaceIndex());
	Entries[1].Font = FFontData(Bold, Entries[1].Font.GetSubFaceIndex());

	TGuardConsoleVariable<int32> UploadedAt(TEXT("Verse.UploadedAtFNVersion"), 4500);
	// The layout method is saved in the face package and changes the line height the probe reads.
	auto GenerateValue = [&](bool bManifestDDC, EFontLayoutMethod RegularLayout, FString* OutDigestNotes = nullptr)
	{
		const TGuardConsoleVariable<bool> DDCGuard(ManifestDDC, bManifestDDC);
		Regular->LayoutMethod = RegularLayout;
		return ExtractFontFamilyValue(GenerateManifest(*this, *TestFont.Font, OutDigestNotes));
	};

	// The manifest DDC keys the value on the font's package alone, so with it on the value must not change when
	// only a face package does.
	FString DigestNotes;
	const FString CachedByMetrics = GenerateValue(true, EFontLayoutMethod::Metrics, &DigestNotes);
	const FString CachedByBoundingBox = GenerateValue(true, EFontLayoutMethod::BoundingBox);
	if (!TestFalse(TEXT("The font has a font_family value"), CachedByMetrics.IsEmpty()))
	{
		return false;
	}
	TestEqual(TEXT("With the manifest DDC on, changing only a face package leaves the value as it was"),
		CachedByBoundingBox, CachedByMetrics);
	TestTrue(TEXT("With the manifest DDC on, the face in its own package has no metrics"),
		CachedByMetrics.Contains(TEXT("TypefaceName := \"Regular\", Weight := 400.0, Italic := false, Width := 1.0, ")
			TEXT("UnitsPerEm := 0,"), ESearchCase::CaseSensitive));
#if VERSEASSETS_WITH_FONT_PROBE
	TestTrue(TEXT("The digest notes why the face has no metrics"),
		DigestNotes.Contains(TestFont.Font->GetPathName()) && DigestNotes.Contains(TEXT("manifest DDC")));
	TestTrue(TEXT("With the manifest DDC on, the face saved in the font's package is still read"),
		CachedByMetrics.Contains(TEXT("TypefaceName := \"Bold\", Weight := 700.0, Italic := false, Width := 1.0, ")
			TEXT("UnitsPerEm := 2048,"), ESearchCase::CaseSensitive));

	// Without the DDC the face is read, so the change above is one the value would otherwise show.
	TestNotEqual(TEXT("With the manifest DDC off, the face package's layout method changes the value"),
		GenerateValue(false, EFontLayoutMethod::BoundingBox), GenerateValue(false, EFontLayoutMethod::Metrics));
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyPublicDigestTest,
	"System.Verse.Fonts.PublicDigest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyPublicDigestTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;

	const TSharedPtr<IPlugin> HostPlugin = FindHostPluginOrSkip(*this, /*bInternal*/ false);
	const UFont* Roboto = LoadObject<UFont>(nullptr, *GetDefaultFontFamilyPath().ToString());
	if (!HostPlugin || !TestNotNull(TEXT("Roboto loads"), Roboto))
	{
		return true;
	}
	AddInfo(FString::Printf(TEXT("Public host plugin: %s"), *HostPlugin->GetName()));

	// A project without internal API access cannot name the <epic_internal> font types,
	// so its digest has no font values at any upload version.
	for (const int32 UploadedAt : { 4400, 4500 })
	{
		const FTestFont TestFont(*HostPlugin, *Roboto);
		TGuardConsoleVariable<int32> UploadedAtGuard(TEXT("Verse.UploadedAtFNVersion"), UploadedAt);
		const FString Manifest = GenerateManifest(*this, *TestFont.Font);
		TestFalse(FString::Printf(TEXT("A %d public digest names no font type"), UploadedAt),
			Manifest.Contains(TEXT("font_family"), ESearchCase::CaseSensitive)
				|| Manifest.Contains(TEXT(")font"), ESearchCase::CaseSensitive));
		TestFalse(FString::Printf(TEXT("A %d public digest makes no font value"), UploadedAt),
			Manifest.Contains(TEXT("MakeAsset"), ESearchCase::CaseSensitive)
				|| Manifest.Contains(TEXT("MakeFontFamilyAsset"), ESearchCase::CaseSensitive));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseFontFamilyDigestRegistersFacesTest,
	"System.Verse.Fonts.DigestRegistersFaces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVerseFontFamilyDigestRegistersFacesTest::RunTest(const FString& Parameters)
{
	using namespace UE::VerseAssets::Fonts;
	using namespace UE::VerseAssets::Fonts::Tests;

	const TSharedPtr<IPlugin> HostPlugin = FindHostPluginOrSkip(*this, /*bInternal*/ true);
	const UFont* Roboto = LoadObject<UFont>(nullptr, *GetDefaultFontFamilyPath().ToString());
	if (!HostPlugin || !TestNotNull(TEXT("Roboto loads"), Roboto))
	{
		return true;
	}

	const FTestFont TestFont(*HostPlugin, *Roboto);
	TGuardConsoleVariable<int32> UploadedAt(TEXT("Verse.UploadedAtFNVersion"), 4500);
	const FString Manifest = GenerateManifest(*this, *TestFont.Font);

	// Font matching looks a family's faces up by the path its value was made with, so the path the digest bakes must
	// register under the key of the font itself.
	const FString CallPrefix = TEXT("MakeFontFamilyAsset((/Verse.org/Assets:)font_family, \"");
	const int32 PathStart = Manifest.Find(CallPrefix, ESearchCase::CaseSensitive);
	if (!TestTrue(TEXT("The digest makes the runtime font with MakeFontFamilyAsset"), PathStart != INDEX_NONE))
	{
		return false;
	}
	const int32 PathEnd = Manifest.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromStart,
		PathStart + CallPrefix.Len());
	const FString BakedPath = Manifest.Mid(PathStart + CallPrefix.Len(), PathEnd - PathStart - CallPrefix.Len());
	TestEqual(TEXT("The baked path is the font's object path"), BakedPath, TestFont.Font->GetPathName());

	const FFontFamilyDesc Probed = DescribeFontFamily(*TestFont.Font, EFontProbe::FreeType);
	TArray<verse::font_face_desc> Faces;
	for (const FFontFaceDesc& Face : Probed.Faces)
	{
		Faces.Add(MakeVerseFace(TCHAR_TO_UTF8(*Face.TypefaceName.ToString()), Face.Weight,
			Face.Style == EVerseFontStyle::Italic, Face.Width, Face.Metrics.UnitsPerEm, Face.Metrics.LineHeight,
			Face.Metrics.CapHeight, Face.Metrics.ExHeight, Face.Metrics.ZeroAdvance));
	}
	verse::Assets::MakeFontFamilyAsset(verse::subtype<verse::font_family>(verse::font_family::StaticClass()),
		verse::string(TCHAR_TO_UTF8(*BakedPath)), Faces);

	const TSharedPtr<const FFontFamilyDesc> ByObjectPath =
		FindRegisteredFontFamily(FName(TestFont.Font->GetPathName()));
	TestTrue(TEXT("Making the baked value registers the font's faces under its object path"),
		ByObjectPath.IsValid() && *ByObjectPath == Probed);
	const TSharedPtr<const FFontFamilyDesc> ByPackagePath =
		FindRegisteredFontFamily(TestFont.Font->GetPackage()->GetFName());
	TestTrue(TEXT("The registered faces are found by the font's package path too"), ByPackagePath == ByObjectPath);

	// A font whose default typeface has no faces still gets a value, with an empty table.
	const uLang::CUTF8String EmptyCall =
		verse::FontReflection::FormatMakeFontFamilyAssetCall(TEXT("/Game/Fonts/Empty.Empty"), FFontFamilyDesc());
	TestEqual(TEXT("A family with no faces bakes an empty face array"), FString(UTF8_TO_TCHAR(EmptyCall.AsCString())),
		FString(TEXT("(/Verse.org/Assets:)MakeFontFamilyAsset((/Verse.org/Assets:)font_family, ")
			TEXT("\"/Game/Fonts/Empty.Empty\", array{})")));

	return true;
}
#endif // WITH_EDITOR && WITH_VERSE_COMPILER

#endif // WITH_DEV_AUTOMATION_TESTS
