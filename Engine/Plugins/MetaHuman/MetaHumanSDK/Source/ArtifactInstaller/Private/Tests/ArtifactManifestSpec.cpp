// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "ArtifactManifest.h"
#include "Internationalization/TextChar.h"
#include "Misc/AutomationTest.h"

namespace
{
	FArtifactManifestEntry MakeEntry()
	{
		FArtifactManifestEntry File;
		File.ItemId = TEXT("example-item");
		File.Version = TEXT("1.0.0");
		File.DestinationPath = TEXT("/TestPlugin/Models/example.uasset");
		return File;
	}
}

BEGIN_DEFINE_SPEC(FArtifactManifestSpec, "ArtifactManifest", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FArtifactManifestSpec)

void FArtifactManifestSpec::Define()
{
	It(TEXT("accepts pending placeholders only in authoring mode"), [this]()
	{
		UArtifactManifest* Manifest = NewObject<UArtifactManifest>();
		FArtifactManifestEntry& File = Manifest->Entries.Add_GetRef(MakeEntry());
		TArray<FString> Errors;
		FString Error;
		TestTrue(TEXT("Published values accepted"), Manifest->Validate(Errors, true));
		File.ItemId = TEXT("<ITEM_ID_PENDING>");
		TestTrue(TEXT("Pending item accepted in authoring"), Manifest->Validate(Errors, false));
		TestFalse(TEXT("Pending item rejected in production"), Manifest->Validate(Errors, true));
		TestTrue(TEXT("Pending item file accepted in authoring"), UArtifactManifest::ValidateFile(File, Error, false));
		TestFalse(TEXT("Pending item file rejected in production"), UArtifactManifest::ValidateFile(File, Error, true));
		File.ItemId = TEXT("example-item");
		File.Version = TEXT("<VERSION_PENDING>");
		TestTrue(TEXT("Pending version accepted in authoring"), Manifest->Validate(Errors, false));
		TestFalse(TEXT("Pending version rejected in production"), Manifest->Validate(Errors, true));
		TestTrue(TEXT("Pending version file accepted in authoring"), UArtifactManifest::ValidateFile(File, Error, false));
		TestFalse(TEXT("Pending version file rejected in production"), UArtifactManifest::ValidateFile(File, Error, true));
	});

	It(TEXT("rejects embedded NUL in opaque identifiers and versions"), [this]()
	{
		UArtifactManifest* Manifest = NewObject<UArtifactManifest>();
		FString Error;
		TArray<FString> Errors;
		for (bool bProduction : { false, true })
		{
			for (bool bItemId : { false, true })
			{
				for (int32 Position : { 0, 3, 7 })
				{
					FArtifactManifestEntry File = MakeEntry();
					FString Value(TEXT("opaque12"));
					Value[Position] = 0;
					(bItemId ? File.ItemId : File.Version) = Value;
					TestFalse(TEXT("Field with embedded NUL rejected"), UArtifactManifest::ValidateFile(File, Error, bProduction));
					TestTrue(TEXT("NUL error identifies field"), Error.StartsWith(bItemId ? TEXT("ItemId") : TEXT("Version")) && Error.Contains(TEXT("NUL")));
					Manifest->Entries = { File };
					TestFalse(TEXT("Manifest rejects field with embedded NUL"), Manifest->Validate(Errors, bProduction));
				}
				FArtifactManifestEntry File = MakeEntry();
				const FString Pending = bItemId ? TEXT("<ITEM_ID_PENDING>") : TEXT("<VERSION_PENDING>");
				FString Value = Pending + TEXT("_suffix");
				Value[Pending.Len()] = 0;
				(bItemId ? File.ItemId : File.Version) = Value;
				TestFalse(TEXT("NUL after pending prefix rejected"), UArtifactManifest::ValidateFile(File, Error, bProduction));
				TestTrue(TEXT("NUL error takes precedence over pending prefix"), Error.Contains(TEXT("NUL")));
			}
			FArtifactManifestEntry File = MakeEntry();
			File.ItemId = TEXT("item with spaces+symbols");
			File.Version = TEXT("^1.2.3+opaque text");
			TestTrue(TEXT("Opaque non-NUL values accepted"), UArtifactManifest::ValidateFile(File, Error, bProduction));
		}
	});

	It(TEXT("rejects duplicate filenames case-insensitively and empty entries"), [this]()
	{
		UArtifactManifest* Manifest = NewObject<UArtifactManifest>();
		Manifest->Entries.Add(MakeEntry());
		TArray<FString> Errors;
		TestTrue(TEXT("Valid manifest"), Manifest->Validate(Errors));
		FArtifactManifestEntry Duplicate = Manifest->Entries[0];
		Duplicate.DestinationPath = TEXT("/TestPlugin/Models/EXAMPLE.uasset");
		Manifest->Entries.Add(Duplicate);
		TestFalse(TEXT("Case-insensitive duplicate rejected"), Manifest->Validate(Errors));
		Manifest->Entries.Reset();
		TestFalse(TEXT("Empty entries rejected"), Manifest->Validate(Errors));
	});

	It(TEXT("reserves the downloader record suffix in authoring and production"), [this]()
	{
		FArtifactManifestEntry File = MakeEntry();
		FString Error;
		for (bool bProduction : { false, true })
		{
			for (const FString& Path : { FString(TEXT("/Plugin/Data/model.onnx.artifact")), FString(TEXT("/Plugin/Data/model.onnx.ARTIFACT")),
				FString(TEXT("/Plugin/Data/model.bin.artifact/child.bin")), FString(TEXT("/Plugin/Data/model.bin.ARTIFACT/child.bin")) })
			{
				File.DestinationPath = Path;
				TestFalse(TEXT("Downloader record suffix rejected"), UArtifactManifest::ValidateFile(File, Error, bProduction));
				TestTrue(TEXT("Reserved suffix error identified"), Error.Contains(TEXT("reserved for downloader records")));
			}
			File.DestinationPath = TEXT("/Plugin/Data/model.onnx");
			TestTrue(TEXT("Other extension accepted"), UArtifactManifest::ValidateFile(File, Error, bProduction));
			File.DestinationPath = TEXT("/Plugin/Data.artifact-library/model.onnx");
			TestTrue(TEXT("Nonreserved substring in directory accepted"), UArtifactManifest::ValidateFile(File, Error, bProduction));
		}
		UArtifactManifest* Manifest = NewObject<UArtifactManifest>();
		File.DestinationPath = TEXT("/Plugin/Data/model.onnx.artifact");
		Manifest->Entries.Add(File);
		TArray<FString> Errors;
		TestFalse(TEXT("Manifest rejects a reserved destination without a matching payload"), Manifest->Validate(Errors));
	});

	It(TEXT("reserves only downloader staging suffixes"), [this]()
	{
		FArtifactManifestEntry File = MakeEntry();
		FString Error;
		for (bool bProduction : { false, true })
		{
			for (const FString& Path : { FString(TEXT("/Plugin/Data/model.bin.0123abcd.part")), FString(TEXT("/Plugin/Data/model.bin.ABcDEF09.PART")),
				FString(TEXT("/Plugin/Data/model.bin.01234567.part/child.bin")), FString(TEXT("/Plugin/Data/model.bin.ABcDEF09.PART/child.bin")) })
			{
				File.DestinationPath = Path;
				TestFalse(TEXT("Staging suffix rejected"), UArtifactManifest::ValidateFile(File, Error, bProduction));
				TestTrue(TEXT("Staging suffix error identified"), Error.Contains(TEXT("reserved for downloader staging files")));
			}
			for (const FString& Path : { FString(TEXT("/Plugin/Data/model.part")), FString(TEXT("/Plugin/Data/model.1234567.part")),
				FString(TEXT("/Plugin/Data/model.123456789.part")), FString(TEXT("/Plugin/Data/model.1234567g.part")),
				FString(TEXT("/Plugin/Data/model.12345678.part-library/file.bin")), FString(TEXT("/Plugin/Data/model.part/file.bin")) })
			{
				File.DestinationPath = Path;
				TestTrue(TEXT("Non-staging path accepted"), UArtifactManifest::ValidateFile(File, Error, bProduction));
			}
		}
	});

	It(TEXT("rejects file and ancestor overlaps regardless of order or case"), [this]()
	{
		UArtifactManifest* Manifest = NewObject<UArtifactManifest>();
		FArtifactManifestEntry Parent = MakeEntry();
		Parent.DestinationPath = TEXT("/Plugin/Data/Model.bin");
		FArtifactManifestEntry Child = Parent;
		Child.DestinationPath = TEXT("/plugin/data/MODEL.BIN/nested/file.bin");
		TArray<FString> Errors;
		for (bool bParentFirst : { false, true })
		{
			Manifest->Entries.Reset();
			Manifest->Entries.Add(bParentFirst ? Parent : Child);
			Manifest->Entries.Add(bParentFirst ? Child : Parent);
			for (bool bProduction : { false, true })
			{
				TestFalse(TEXT("File and ancestor overlap rejected"), Manifest->Validate(Errors, bProduction));
				TestTrue(TEXT("Overlap error identified"), !Errors.IsEmpty() && Errors[0].Contains(TEXT("ancestor")));
			}
		}
		Manifest->Entries.Reset();
		Manifest->Entries.Add(Parent);
		Child.DestinationPath = TEXT("/Plugin/Data/Model.bin-extra/file.bin");
		Manifest->Entries.Add(Child);
		TestTrue(TEXT("Component prefix without overlap accepted"), Manifest->Validate(Errors));
	});

	It(TEXT("validates package syntax only for asset and map files"), [this]()
	{
		FArtifactManifestEntry File = MakeEntry();
		FString Error;
		for (bool bProduction : { false, true })
		{
			for (const FString& Path : { FString(TEXT("/UnregisteredPlugin/Folder/Valid_Asset.uasset")), FString(TEXT("/UnregisteredPlugin/Folder/Valid_Map.umap")) })
			{
				File.DestinationPath = Path;
				TestTrue(TEXT("Valid package syntax accepted without a mounted root"), UArtifactManifest::ValidateFile(File, Error, bProduction));
			}
			for (const FString& Path : { FString(TEXT("/Plugin/Folder/invalid name.uasset")), FString(TEXT("/Plugin/invalid folder/Map.umap")),
				FString(TEXT("/Plugin/Folder/invalid.name.uasset")), FString(TEXT("/Plugin/Folder/invalid!name.umap")) })
			{
				File.DestinationPath = Path;
				TestFalse(TEXT("Invalid package syntax rejected"), UArtifactManifest::ValidateFile(File, Error, bProduction));
				TestTrue(TEXT("Package syntax error identified"), Error.Contains(TEXT("valid package name characters")));
			}
			File.DestinationPath = TEXT("/Plugin/raw folder/file name+v1.bin");
			TestTrue(TEXT("Raw paths retain internal spaces"), UArtifactManifest::ValidateFile(File, Error, bProduction));
			for (const FString& Path : { FString(TEXT("/Plugin/Folder/Asset.UASSET")), FString(TEXT("/Plugin/Folder/Asset.Uasset")),
				FString(TEXT("/Plugin/Folder/Map.UMAP")), FString(TEXT("/Plugin/Folder/Map.uMap")) })
			{
				File.DestinationPath = Path;
				TestFalse(TEXT("Noncanonical package extension rejected"), UArtifactManifest::ValidateFile(File, Error, bProduction));
				TestTrue(TEXT("Extension error identified"), Error.Contains(TEXT("lowercase")));
			}
			File.DestinationPath = TEXT("/Plugin/Folder/Asset.BIN");
			TestTrue(TEXT("Raw extension case is retained"), UArtifactManifest::ValidateFile(File, Error, bProduction));
			TestEqual(TEXT("Raw filename unchanged"), File.DestinationPath, FString(TEXT("/Plugin/Folder/Asset.BIN")));
		}
	});

	It(TEXT("rejects portable invalid characters and embedded controls in every component"), [this]()
	{
		FArtifactManifestEntry File = MakeEntry();
		FString Error;
		TArray<FString> Paths = { TEXT("/Plug?in/file.bin"), TEXT("/Plugin/folder*/file.bin"), TEXT("/Plugin/file<name>.bin"),
			TEXT("/Plugin/file|name.bin"), TEXT("/Plugin/file%name.bin"), TEXT("/Plugin/file#name.bin"),
			TEXT("/Plugin/file@name.bin"), TEXT("/Plugin/file&name.bin"), TEXT("/Plugin/file^name.bin"),
			TEXT("/Plugin/file\"name.bin"), TEXT("/Plugin/line\nbreak.bin"), TEXT("/Plugin/tab\tname.bin") };
		FString EmbeddedNull(TEXT("/Plugin/Data/file.bin"));
		EmbeddedNull[8] = 0;
		Paths.Add(EmbeddedNull);
		FString DeleteChar(TEXT("/Plugin/Data/file.bin"));
		DeleteChar[8] = 0x7f;
		Paths.Add(DeleteChar);
		UArtifactManifest* Manifest = NewObject<UArtifactManifest>();
		TArray<FString> Errors;
		for (bool bProduction : { false, true })
		{
			for (const FString& Path : Paths)
			{
				File.DestinationPath = Path;
				TestFalse(TEXT("Invalid component rejected"), UArtifactManifest::ValidateFile(File, Error, bProduction));
				Manifest->Entries = { File };
				TestFalse(TEXT("Manifest rejects invalid component without hanging"), Manifest->Validate(Errors, bProduction));
			}
			File.DestinationPath = EmbeddedNull;
			File.ItemId.Reset();
			Manifest->Entries = { File };
			TestFalse(TEXT("Invalid fields with embedded NUL do not hang"), Manifest->Validate(Errors, bProduction));
			File.ItemId = TEXT("example-item");
		}
	});

	It(TEXT("rejects reserved device stems in every destination component"), [this]()
	{
		FArtifactManifestEntry File = MakeEntry();
		UArtifactManifest* Manifest = NewObject<UArtifactManifest>();
		FString Error;
		TArray<FString> Errors;
		TArray<FString> Devices = { TEXT("CON"), TEXT("prn"), TEXT("AuX"), TEXT("nul"), TEXT("cLoCk$"),
			TEXT("cOm\u00b9"), TEXT("cOm\u00b2"), TEXT("cOm\u00b3"), TEXT("LpT\u00b9"), TEXT("LpT\u00b2"), TEXT("LpT\u00b3") };
		for (int32 Number = 1; Number <= 9; ++Number)
		{
			Devices.Add(FString::Printf(TEXT("cOm%d"), Number));
			Devices.Add(FString::Printf(TEXT("LpT%d"), Number));
		}
		for (bool bProduction : { false, true })
		{
			for (const FString& Device : Devices)
			{
				for (const FString& Path : { TEXT("/") + Device + TEXT("/file.bin"), TEXT("/Plugin/") + Device + TEXT(".extra/child.bin"),
					TEXT("/Plugin/Folder/") + Device + TEXT(".model.raw") })
				{
					File.DestinationPath = Path;
					TestFalse(TEXT("Device component rejected"), UArtifactManifest::ValidateFile(File, Error, bProduction));
					TestTrue(TEXT("Device error identified"), Error.Contains(TEXT("reserved device")));
					Manifest->Entries = { File };
					TestFalse(TEXT("Manifest rejects device component"), Manifest->Validate(Errors, bProduction));
				}
			}
			for (const FString& Path : { FString(TEXT("/Plugin/COM10/file.bin")), FString(TEXT("/Plugin/COM\u00b90/file.bin")), FString(TEXT("/Plugin/LPT0/file.bin")),
				FString(TEXT("/Plugin/auxiliary/console.bin")), FString(TEXT("/Plugin/my CON file.raw")),
				FString(TEXT("/Plugin/CONs.bin")), FString(TEXT("/Plugin/file.con")), FString(TEXT("/Plugin/\u03a3 model.bin")) })
			{
				File.DestinationPath = Path;
				TestTrue(TEXT("Non-device component accepted"), UArtifactManifest::ValidateFile(File, Error, bProduction));
			}
		}
	});

	It(TEXT("rejects unencodable Unicode and accepts valid supplementary characters"), [this]()
	{
		FArtifactManifestEntry File = MakeEntry();
		UArtifactManifest* Manifest = NewObject<UArtifactManifest>();
		FString Error;
		TArray<FString> Errors;
		FString High(TEXT("/Plugin/"));
		High.AppendChar(static_cast<TCHAR>(0xd801));
		FString Low(TEXT("/Plugin/"));
		Low.AppendChar(static_cast<TCHAR>(0xdc28));
		FString Pair = High;
		Pair.AppendChar(static_cast<TCHAR>(0xdc28));
		Pair += TEXT(".bin");
		FString HighBeforeFile = High + TEXT("/file.bin");
		FString LowBeforeFile = Low + TEXT(".bin");
		FString Noncharacter1(TEXT("/Plugin/file.bin"));
		FString Noncharacter2 = Noncharacter1;
		Noncharacter1[8] = static_cast<TCHAR>(0xfffe);
		Noncharacter2[8] = static_cast<TCHAR>(0xffff);
		for (bool bProduction : { false, true })
		{
			for (const FString& Path : { High, Low, HighBeforeFile, LowBeforeFile, Noncharacter1, Noncharacter2 })
			{
				File.DestinationPath = Path;
				TestFalse(TEXT("Unencodable Unicode rejected"), UArtifactManifest::ValidateFile(File, Error, bProduction));
				Manifest->Entries = { File };
				TestFalse(TEXT("Manifest rejects unencodable Unicode"), Manifest->Validate(Errors, bProduction));
			}
			File.DestinationPath = Pair;
			if (sizeof(TCHAR) == 2)
			{
				TestTrue(TEXT("Valid UTF-16 surrogate pair accepted"), UArtifactManifest::ValidateFile(File, Error, bProduction));
				Manifest->Entries = { File };
				TestTrue(TEXT("Manifest accepts UTF-16 surrogate pair"), Manifest->Validate(Errors, bProduction));
				Manifest->Entries.Add(File);
				TestFalse(TEXT("Duplicate surrogate-pair path rejected"), Manifest->Validate(Errors, bProduction));
				TestTrue(TEXT("Duplicate identified"), !Errors.IsEmpty() && Errors[0].Contains(TEXT("Duplicate destination")));
			}
			else
			{
				TestFalse(TEXT("Surrogates are invalid UTF-32"), UArtifactManifest::ValidateFile(File, Error, bProduction));
				FString Scalar(TEXT("/Plugin/"));
				Scalar.AppendChar(static_cast<TCHAR>(0x10428));
				Scalar += TEXT(".bin");
				File.DestinationPath = Scalar;
				TestTrue(TEXT("Native UTF-32 scalar accepted"), UArtifactManifest::ValidateFile(File, Error, bProduction));
				Manifest->Entries = { File };
				TestTrue(TEXT("Manifest accepts native UTF-32 scalar"), Manifest->Validate(Errors, bProduction));
			}
		}
	});

	It(TEXT("folds Unicode codepoints for duplicate and ancestor paths"), [this]()
	{
		UArtifactManifest* Manifest = NewObject<UArtifactManifest>();
		FArtifactManifestEntry First = MakeEntry();
		FArtifactManifestEntry Second = First;
		TArray<FString> Errors;
		First.DestinationPath = TEXT("/Plugin/\u03c2.bin");
		Second.DestinationPath = TEXT("/plugin/\u03a3.BIN");
#if UE_ENABLE_ICU
		for (bool bProduction : { false, true })
		{
			Manifest->Entries = { First, Second };
			TestFalse(TEXT("Final sigma and uppercase sigma collide"), Manifest->Validate(Errors, bProduction));
			TestTrue(TEXT("Duplicate identified"), !Errors.IsEmpty() && Errors[0].Contains(TEXT("Duplicate destination")));
			Second.DestinationPath = TEXT("/plugin/\u03a3.BIN/child.dat");
			Manifest->Entries = { Second, First };
			TestFalse(TEXT("Unicode ancestor overlap rejected"), Manifest->Validate(Errors, bProduction));
			TestTrue(TEXT("Ancestor identified"), !Errors.IsEmpty() && Errors[0].Contains(TEXT("ancestor")));
			Second.DestinationPath = TEXT("/plugin/\u03a3.BIN");
		}
		FString LowerSupplementary, UpperSupplementary;
		if (sizeof(TCHAR) == 2)
		{
			TestTrue(TEXT("Lower supplementary codepoint built"), FTextChar::AppendCodepointToString(0x10428, LowerSupplementary));
			TestTrue(TEXT("Upper supplementary codepoint built"), FTextChar::AppendCodepointToString(0x10400, UpperSupplementary));
		}
		else
		{
			LowerSupplementary.AppendChar(static_cast<TCHAR>(0x10428));
			UpperSupplementary.AppendChar(static_cast<TCHAR>(0x10400));
		}
		First.DestinationPath = TEXT("/Plugin/") + LowerSupplementary + TEXT(".bin");
		Second.DestinationPath = TEXT("/Plugin/") + UpperSupplementary + TEXT(".bin");
		Manifest->Entries = { First, Second };
		TestFalse(TEXT("Supplementary case pair collides"), Manifest->Validate(Errors));
		TestTrue(TEXT("Supplementary duplicate identified"), !Errors.IsEmpty() && Errors[0].Contains(TEXT("Duplicate destination")));
		First.DestinationPath = TEXT("/Plugin/\u03c2.uasset");
		Second.DestinationPath = TEXT("/plugin/\u03a3.umap");
		Manifest->Entries = { First, Second };
		TestFalse(TEXT("Unicode package names collide"), Manifest->Validate(Errors));
		TestTrue(TEXT("Unicode package collision identified"), !Errors.IsEmpty() && Errors[0].Contains(TEXT("Duplicate package")));
#endif
		Manifest->Entries = { First };
		TestTrue(TEXT("Valid Unicode destination accepted"), Manifest->Validate(Errors));
	});

	It(TEXT("rejects asset and map files sharing a folded package name"), [this]()
	{
		UArtifactManifest* Manifest = NewObject<UArtifactManifest>();
		FArtifactManifestEntry Asset = MakeEntry();
		Asset.DestinationPath = TEXT("/Plugin/Models/Example.uasset");
		FArtifactManifestEntry Other = Asset;
		Other.DestinationPath = TEXT("/plugin/models/example.umap");
		TArray<FString> Errors;
		for (bool bProduction : { false, true })
		{
			for (bool bAssetFirst : { false, true })
			{
				Manifest->Entries = { bAssetFirst ? Asset : Other, bAssetFirst ? Other : Asset };
				TestFalse(TEXT("Asset and map package collision rejected"), Manifest->Validate(Errors, bProduction));
				TestTrue(TEXT("Package collision identified"), !Errors.IsEmpty() && Errors[0].Contains(TEXT("Duplicate package")));
			}
			Other.DestinationPath = TEXT("/plugin/models/example.bin");
			Manifest->Entries = { Asset, Other };
			TestTrue(TEXT("Raw file with same stem accepted"), Manifest->Validate(Errors, bProduction));
			Other.DestinationPath = TEXT("/plugin/models/example.txt");
			FArtifactManifestEntry Raw = Other;
			Raw.DestinationPath = TEXT("/Plugin/Models/Example.bin");
			Manifest->Entries = { Raw, Other };
			TestTrue(TEXT("Different raw extensions with same stem accepted"), Manifest->Validate(Errors, bProduction));
			Other.DestinationPath = TEXT("/plugin/models/example.umap");
		}
	});

	It(TEXT("rejects traversal, malformed paths and empty fields while accepting other file types and opaque versions"), [this]()
	{
		FArtifactManifestEntry File = MakeEntry();
		FString Error;
		for (const FString& Path : { FString(), FString(TEXT("Models/x.uasset")), FString(TEXT("/OnlyMount")),
			FString(TEXT("/Mount//x")), FString(TEXT("/Mount/../x")), FString(TEXT("/Mount/./x")),
			FString(TEXT("back\\slash")), FString(TEXT("/C:/x")), FString(TEXT("/Mount/x/")),
			FString(TEXT("/Mount./file.bin")), FString(TEXT("/Mount /file.bin")), FString(TEXT("/Mount/Folder./file.bin")),
			FString(TEXT("/Mount/Folder /file.bin")), FString(TEXT("/Mount/file.bin.")), FString(TEXT("/Mount/file.bin ")) })
		{
			FArtifactManifestEntry Invalid = File;
			Invalid.DestinationPath = Path;
			TestFalse(TEXT("Invalid filename rejected"), UArtifactManifest::ValidateFile(Invalid, Error));
			TestTrue(TEXT("Destination error identified"), Error.StartsWith(TEXT("DestinationPath"), ESearchCase::CaseSensitive));
			TestFalse(TEXT("Invalid filename rejected in authoring"), UArtifactManifest::ValidateFile(Invalid, Error, false));
		}
		FArtifactManifestEntry Invalid = File;
		Invalid.ItemId.Reset();
		TestFalse(TEXT("Empty item rejected"), UArtifactManifest::ValidateFile(Invalid, Error));
		Invalid = File;
		Invalid.Version.Reset();
		TestFalse(TEXT("Empty version rejected"), UArtifactManifest::ValidateFile(Invalid, Error));
		File.DestinationPath = TEXT("/TestPlugin/Models/example.uasset");
		TestTrue(TEXT("Mounted asset accepted"), UArtifactManifest::ValidateFile(File, Error));
		File.DestinationPath = TEXT("/Plugin/Data/model.onnx");
		TestTrue(TEXT("Non-uasset file accepted"), UArtifactManifest::ValidateFile(File, Error));
		File.DestinationPath = TEXT("/Plugin/Data/file name+v1.bin");
		TestTrue(TEXT("Other filename characters accepted"), UArtifactManifest::ValidateFile(File, Error));
		for (const FString& Version : { FString(TEXT("1.0.0")), FString(TEXT("^1.2.3")), FString(TEXT("~1")),
			FString(TEXT("<2")), FString(TEXT("bogus-text")) })
		{
			File.Version = Version;
			TestTrue(TEXT("Opaque version accepted"), UArtifactManifest::ValidateFile(File, Error));
		}
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
