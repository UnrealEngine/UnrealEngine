// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Assets/AssetTypes.h"
#include "Assets/VerseFontFamily.h"
#include "Assets/VerseFontTypes.h"
#include "AutoRTFM.h"
#include "Engine/Font.h"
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
#include "HAL/IConsoleManager.h"
#include "ISolarisModule.h"
#include "Interfaces/IPluginManager.h"
#include "UObject/ObjectRedirector.h"
#include "VerseAssetReflection.h"
#include "VerseAssetsConfig.h"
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
	TestTrue(TEXT("A face defaults to upright"), Face.Style == EVerseFontStyle::Normal);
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

	/** A transient copy of Roboto in a package of its own under Plugin's mount point. */
	struct FTestFont
	{
		UFont* Font = nullptr;

		FTestFont(const IPlugin& Plugin, const UFont& Roboto, const TCHAR* Name = TEXT("TestSans"))
		{
			UPackage* Package = CreatePackage(*FString::Printf(TEXT("/%s/FontFamilyReflectionTest_%s/%s"),
				*Plugin.GetName(), *FGuid::NewGuid().ToString(), Name));
			Package->SetFlags(RF_Transient);
			Font = DuplicateObject<UFont>(&Roboto, Package, Name);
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
	UObjectRedirector* Redirector = NewObject<UObjectRedirector>(OldPackage, TEXT("OldSans"), RF_Public | RF_Transient);
	Redirector->DestinationObject = Runtime;
	ON_SCOPE_EXIT
	{
		for (UObject* Object : { static_cast<UObject*>(Redirector), static_cast<UObject*>(Runtime),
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
#endif // WITH_EDITOR && WITH_VERSE_COMPILER

#endif // WITH_DEV_AUTOMATION_TESTS
