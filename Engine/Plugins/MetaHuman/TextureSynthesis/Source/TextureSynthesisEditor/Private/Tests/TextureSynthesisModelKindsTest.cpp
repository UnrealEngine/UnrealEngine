// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/TaskGraphInterfaces.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ResourceSource.h"
#include "StylizedTextureSynthesisConfig.h"
#include "TextureModel.h"
#include "TextureSynthesisConfig.h"
#include "TextureSynthesisModelKindsTestTypes.h"
#include "TextureSynthesisSettings.h"
#include "TextureSynthesisTestModel.h"
#include "TextureSynthesisTestUtils.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"

namespace UE::TextureSynthesis::Tests::ModelKinds
{
	const TCHAR* const DefaultConfigPath = TEXT("/TextureSynthesis/DA_StylizedTextureSynthesisConfig.DA_StylizedTextureSynthesisConfig");

	/** FinishRequest of a done round-trip request, compared with GetTexture of a blocking model for the same inputs. */
	void CheckRoundTripResult(FAutomationTestBase& Test, ITextureSynthesisModel& Model, FTextureRequestTask& Task, const FHeadMesh& Head,
		const FStylizedTextureSynthesisInputs& Inputs, FName Albedo)
	{
		FString Error;
		TMap<FName, FImage> Images;
		if (!TestTrueWithError(Test, TEXT("FinishRequest"), Model.FinishRequest(Task, Images, Error), Error))
		{
			return;
		}
		const FImage* Image = Images.Find(Albedo);
		if (!Test.TestTrue(TEXT("FinishRequest gives the Albedo only"), Images.Num() == 1 && Image != nullptr) || Image == nullptr)
		{
			return;
		}

		FTextureModel Blocking;
		FSynthesizeParams Params;
		if (!TestTrueWithError(Test, TEXT("FTextureModel::Load"), Blocking.Load(FString(), Error), Error)
			|| !TestTrueWithError(Test, TEXT("FTextureModel::SetHeadMesh"), Blocking.SetHeadMesh(Head.GetView(), EHeadLayout::Auto, Error), Error))
		{
			return;
		}
		// The interface passes the stored colors as they are.
		Params.SkinColor = Inputs.SkinColor;
		Params.LipColor = Inputs.LipColor;
		Params.HFIndex = Inputs.FaceTextureIndex;
		Params.Resolution = Blocking.GetTextureSize();
		TArray<FColor> Expected;
		Expected.SetNumUninitialized(Params.Resolution.X * Params.Resolution.Y);
		if (!TestTrueWithError(Test, TEXT("GetTexture"), Blocking.GetTexture(Expected, Params, Error), Error))
		{
			return;
		}
		Test.TestEqual(TEXT("The albedo has the texture size"), FIntPoint(Image->SizeX, Image->SizeY), Params.Resolution);
		Test.TestTrue(TEXT("The albedo is BGRA8 sRGB"), Image->Format == ERawImageFormat::BGRA8 && Image->GammaSpace == EGammaSpace::sRGB);
		const TConstArrayView<uint8> ExpectedBytes(reinterpret_cast<const uint8*>(Expected.GetData()), Expected.Num() * Expected.GetTypeSize());
		Test.TestTrue(TEXT("The Albedo of FinishRequest has the bytes of GetTexture"),
			Image->RawData.Num() == ExpectedBytes.Num() && FMemory::Memcmp(Image->RawData.GetData(), ExpectedBytes.GetData(), ExpectedBytes.Num()) == 0);
	}

	/** The default asset's model, loaded through the interface with Options. */
	TSharedPtr<ITextureSynthesisModel> LoadDefaultModel(FAutomationTestBase& Test, FConstStructView Options, FString& OutError)
	{
		const UTextureSynthesisConfig* Config = LoadObject<UTextureSynthesisConfig>(nullptr, DefaultConfigPath);
		if (!Test.TestNotNull(TEXT("The default TS config asset loads"), Config))
		{
			return nullptr;
		}
		const TSharedPtr<ITextureSynthesisModel> Model = Config->CreateModel();
		const TSharedPtr<const IResourceSource> Source = GetModelSource(Config, OutError);
		if (!Test.TestTrue(TEXT("CreateModel makes a model"), Model.IsValid())
			|| !TestTrueWithError(Test, TEXT("The model source resolves"), Source.IsValid(), OutError)
			|| !TestTrueWithError(Test, TEXT("ITextureSynthesisModel::Load"), Model->Load(Source, Options, OutError), OutError))
		{
			return nullptr;
		}
		return Model;
	}
}

/**
 * The config hierarchy: UTextureSynthesisConfig is abstract and the default asset is a UStylizedTextureSynthesisConfig,
 * whose inputs, options and outputs are the stylized types, whose outputs have the size of each layout in the imported
 * config, and whose model is an FTextureModel with the stylized extension. No GPU.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisModelKindsConfigHierarchyTest, "TextureSynthesis.ModelKinds.ConfigHierarchy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisModelKindsConfigHierarchyTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests::ModelKinds;

	TestTrue(TEXT("UTextureSynthesisConfig is abstract"), UTextureSynthesisConfig::StaticClass()->HasAnyClassFlags(CLASS_Abstract));
	TestFalse(TEXT("UStylizedTextureSynthesisConfig is not abstract"), UStylizedTextureSynthesisConfig::StaticClass()->HasAnyClassFlags(CLASS_Abstract));
	TestEqual(TEXT("The settings name the default asset"), GetDefault<UTextureSynthesisSettings>()->DefaultConfig.ToSoftObjectPath().ToString(), FString(DefaultConfigPath));

	const UStylizedTextureSynthesisConfig* Config = LoadObject<UStylizedTextureSynthesisConfig>(nullptr, DefaultConfigPath);
	if (!TestNotNull(TEXT("The default TS config asset is a UStylizedTextureSynthesisConfig"), Config))
	{
		return false;
	}
	TestTrue(TEXT("The inputs struct is FStylizedTextureSynthesisInputs"), Config->GetInputsStruct() == FStylizedTextureSynthesisInputs::StaticStruct());
	TestTrue(TEXT("The inputs struct derives from FTextureSynthesisInputsBase"), Config->GetInputsStruct()->IsChildOf(FTextureSynthesisInputsBase::StaticStruct()));
	TestTrue(TEXT("The options struct is FStylizedTextureSynthesisOptions"), Config->GetOptionsStruct() == FStylizedTextureSynthesisOptions::StaticStruct());
	TestTrue(TEXT("The outputs enum is EStylizedTextureType"), Config->GetOutputsEnum() == StaticEnum<EStylizedTextureType>());
	TestEqual(TEXT("The model version"), Config->GetModelVersion(), FString(TEXT("1.3-F")));
	TestEqual(TEXT("The model characters"), Config->GetNumCharacters(), 153);
	TestEqual(TEXT("The synthesis size"), Config->GetSynthesisSize(), 512);

	const TArray<FTextureSynthesisOutputInfo> DefaultOutputs = Config->GetOutputs();
	if (TestEqual(TEXT("One output for the default options"), DefaultOutputs.Num(), 1))
	{
		TestEqual(TEXT("The output is named after the enum entry"), DefaultOutputs[0].Name, FName(TEXT("Albedo")));
		TestEqual(TEXT("Auto: the size follows the head"), DefaultOutputs[0].Size, FIntPoint::ZeroValue);
		TestTrue(TEXT("The albedo is BGRA8 sRGB"), DefaultOutputs[0].Format == ERawImageFormat::BGRA8 && DefaultOutputs[0].GammaSpace == EGammaSpace::sRGB);
	}
	const TPair<EStylizedTextureSynthesisHeadLayout, FIntPoint> Layouts[] = {
		{EStylizedTextureSynthesisHeadLayout::FNv1, FIntPoint(2048, 1024)},
		{EStylizedTextureSynthesisHeadLayout::FNv2, FIntPoint(1024, 1024)}};
	for (const TPair<EStylizedTextureSynthesisHeadLayout, FIntPoint>& Layout : Layouts)
	{
		FStylizedTextureSynthesisOptions Options;
		Options.HeadLayout = Layout.Key;
		const TArray<FTextureSynthesisOutputInfo> Outputs = Config->GetOutputs(FConstStructView::Make(Options));
		TestTrue(FString::Printf(TEXT("The %s albedo has the size of the imported config"), *UEnum::GetValueAsString(Layout.Key)),
			Outputs.Num() == 1 && Outputs[0].Name == FName(TEXT("Albedo")) && Outputs[0].Size == Layout.Value);
	}

	const TSharedPtr<ITextureSynthesisModel> Model = Config->CreateModel();
	if (TestTrue(TEXT("CreateModel makes a model"), Model.IsValid()))
	{
		TestFalse(TEXT("The new model is not loaded"), Model->IsValid());
		TestNotNull(TEXT("The model has the stylized extension"), Model->GetExtension<IStylizedTextureSynthesisModel>());
	}
	return true;
}

/**
 * The default asset holds the reference model: every file of the plugin's Resources/ (the source it was imported from,
 * byte-equal to the reference run's export), and no other. No GPU.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisModelKindsAssetModelFilesTest, "TextureSynthesis.ModelKinds.AssetModelFiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisModelKindsAssetModelFilesTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests::ModelKinds;

	const FString Resources = Tests::GetLooseResourcesForParity(*this);
	if (Resources.IsEmpty())
	{
		return true;
	}
	const UStylizedTextureSynthesisConfig* Config = LoadObject<UStylizedTextureSynthesisConfig>(nullptr, DefaultConfigPath);
	if (!TestNotNull(TEXT("The default TS config asset is a UStylizedTextureSynthesisConfig"), Config))
	{
		return false;
	}
	FString Error;
	const TSharedPtr<const IResourceSource> Source = Config->GetResourceSource(Error);
	if (!Tests::TestTrueWithError(*this, TEXT("The asset's resource source"), Source.IsValid(), Error))
	{
		return false;
	}

	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *Resources, TEXT("*"), /*Files*/ true, /*Directories*/ false);
	TestEqual(TEXT("The asset holds as many files as Resources/"), Config->GetEntries().Num(), Files.Num());
	int32 NumEqual = 0;
	for (const FString& File : Files)
	{
		FString RelativePath = File;
		FPaths::MakePathRelativeTo(RelativePath, *(Resources / TEXT("")));
		TArray<uint8> Expected;
		TArray<uint8> Stored;
		if (!FFileHelper::LoadFileToArray(Expected, *File) || !Source->Read(RelativePath, Stored, Error))
		{
			AddError(FString::Printf(TEXT("%s: %s"), *RelativePath, *Error));
			continue;
		}
		if (Expected == Stored)
		{
			++NumEqual;
		}
		else
		{
			AddError(FString::Printf(TEXT("The asset's %s differs from Resources/ (%d and %d bytes)"), *RelativePath, Stored.Num(), Expected.Num()));
		}
	}
	TestEqual(TEXT("Every model file equals Resources/"), NumEqual, Files.Num());
	return true;
}

/**
 * ITextureSynthesisModel over the stylized model: StartTextureSynthesisRequestAsync and FinishRequest of Albedo give the bytes of GetTexture
 * for the same picker positions and face texture index; an output name the model does not make, an empty output list,
 * other inputs and other options fail with a message naming them. Needs a GPU and the FNv1 test head.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisModelKindsRequestRoundTripTest, "TextureSynthesis.ModelKinds.RequestRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisModelKindsRequestRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::ModelKinds;

	FString Error;
	const TSharedPtr<ITextureSynthesisModel> Model = LoadDefaultModel(*this, FConstStructView(), Error);
	if (!Model.IsValid())
	{
		return false;
	}
	TestEqual(TEXT("The interface reports the model version"), Model->GetModelVersion(), FString(TEXT("1.3-F")));

	// The checks before any GPU work.
	const FStylizedTextureSynthesisInputs Inputs = []()
	{
		FStylizedTextureSynthesisInputs Value;
		Value.SkinColor = FColor(186, 120, 98);
		Value.LipColor = FColor(160, 72, 84);
		Value.FaceTextureIndex = 94;
		return Value;
	}();
	const FName Albedo(TEXT("Albedo"));
	{
		const FName Unknown(TEXT("Normal"));
		TestFalse(TEXT("An unknown output does not start"), Model->StartTextureSynthesisRequestAsync(
			FConstStructView::Make(Inputs), MakeArrayView(&Unknown, 1), Error).IsValid());
		TestEqual(TEXT("The error names the output and the model's outputs"), Error, FString(TEXT("The stylized texture model has no output 'Normal'; its outputs are: Albedo.")));
		Error.Reset();
		TestFalse(TEXT("An empty output list does not start"), Model->StartTextureSynthesisRequestAsync(
			FConstStructView::Make(Inputs), TConstArrayView<FName>(), Error).IsValid());
		TestEqual(TEXT("The error names the model's outputs"), Error, FString(TEXT("The request names no output; the stylized texture model makes: Albedo.")));
		Error.Reset();
		const FStylizedTextureSynthesisOptions NotInputs;
		TestFalse(TEXT("Other inputs do not start"), Model->StartTextureSynthesisRequestAsync(
			FConstStructView::Make(NotInputs), MakeArrayView(&Albedo, 1), Error).IsValid());
		TestEqual(TEXT("The error names the inputs struct"), Error,
			FString(TEXT("The stylized texture model takes FStylizedTextureSynthesisInputs inputs, not StylizedTextureSynthesisOptions.")));
		Error.Reset();

		FTextureModel WrongOptions;
		TestFalse(TEXT("Other options do not load"), WrongOptions.Load(nullptr, FConstStructView::Make(Inputs), Error));
		TestEqual(TEXT("The error names the options struct"), Error,
			FString(TEXT("The stylized texture model takes FStylizedTextureSynthesisOptions options, not StylizedTextureSynthesisInputs.")));
		Error.Reset();
	}

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("The texture request needs a GPU; skipping the round trip."));
		return true;
	}
	FHeadMesh Head;
	const ETestHeadResult HeadResult = LoadTestHead(*this, Head);
	if (HeadResult != ETestHeadResult::Loaded)
	{
		return HeadResult == ETestHeadResult::Missing;
	}
	if (!TestTrueWithError(*this, TEXT("ITextureSynthesisModel::SetHeadMesh"), Model->SetHeadMesh(Head.GetView(), Error), Error))
	{
		return false;
	}
	const TSharedPtr<FTextureRequestTask> Task = Model->StartTextureSynthesisRequestAsync(
		FConstStructView::Make(Inputs), MakeArrayView(&Albedo, 1), Error);
	if (!TestTrueWithError(*this, TEXT("StartTextureSynthesisRequestAsync"), Task.IsValid(), Error))
	{
		return false;
	}
	// Waited for one frame at a time, so that the editor ticks while the GPU works.
	ADD_LATENT_AUTOMATION_COMMAND(FUntilCommand([this, Model, Task, Head, Inputs, Albedo]()
	{
		if (!Task->IsDone())
		{
			return false;
		}
		CheckRoundTripResult(*this, *Model, *Task, Head, Inputs, Albedo);
		return true;
	}, [this]()
	{
		AddError(TEXT("The request did not complete within 60 s."));
		return true;
	}, 60.0f));
	return true;
}

/**
 * The options' HeadLayout is the Expected layout of SetHeadMesh: FNv2 refuses the FNv1 test head with the error of an
 * explicit SetHeadMesh(Head, FNv2), FNv1 and Auto accept it as an explicit FNv1 and Auto do. Needs the FNv1 test head;
 * the layout's GPU data needs a GPU.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisModelKindsOptionsHeadLayoutTest, "TextureSynthesis.ModelKinds.OptionsHeadLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisModelKindsOptionsHeadLayoutTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::ModelKinds;

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("SetHeadMesh loads the layout's GPU data, which needs a GPU; skipping."));
		return true;
	}
	FHeadMesh Head;
	const ETestHeadResult HeadResult = LoadTestHead(*this, Head);
	if (HeadResult != ETestHeadResult::Loaded)
	{
		return HeadResult == ETestHeadResult::Missing;
	}

	const TPair<EStylizedTextureSynthesisHeadLayout, EHeadLayout> Cases[] = {
		{EStylizedTextureSynthesisHeadLayout::Auto, EHeadLayout::Auto},
		{EStylizedTextureSynthesisHeadLayout::FNv1, EHeadLayout::FNv1},
		{EStylizedTextureSynthesisHeadLayout::FNv2, EHeadLayout::FNv2}};
	for (const TPair<EStylizedTextureSynthesisHeadLayout, EHeadLayout>& Case : Cases)
	{
		const FString Name = UEnum::GetValueAsString(Case.Key);
		FStylizedTextureSynthesisOptions Options;
		Options.HeadLayout = Case.Key;
		FString Error;
		const UTextureSynthesisConfig* Config = LoadObject<UTextureSynthesisConfig>(nullptr, DefaultConfigPath);
		const TSharedPtr<const IResourceSource> Source = Config ? GetModelSource(Config, Error) : nullptr;
		// A known FTextureModel, driven through the interface, so that its head layout is read without a cast.
		const TSharedRef<FTextureModel> Stylized = MakeShared<FTextureModel>();
		ITextureSynthesisModel& Model = *Stylized;
		FTextureModel Explicit;
		if (!TestTrueWithError(*this, TEXT("The model source resolves"), Source.IsValid(), Error)
			|| !TestTrueWithError(*this, TEXT("ITextureSynthesisModel::Load"), Model.Load(Source, FConstStructView::Make(Options), Error), Error)
			|| !TestTrueWithError(*this, TEXT("FTextureModel::Load"), Explicit.Load(FString(), Error), Error))
		{
			return false;
		}
		FString OptionsError;
		FString ExplicitError;
		const bool bOptionsAccepted = Model.SetHeadMesh(Head.GetView(), OptionsError);
		const bool bExplicitAccepted = Explicit.SetHeadMesh(Head.GetView(), Case.Value, ExplicitError);
		TestEqual(FString::Printf(TEXT("%s: the options accept the FNv1 head as the explicit layout does"), *Name), bOptionsAccepted, bExplicitAccepted);
		TestEqual(FString::Printf(TEXT("%s: the FNv1 head is accepted unless FNv2 is expected"), *Name), bOptionsAccepted, Case.Value != EHeadLayout::FNv2);
		TestEqual(FString::Printf(TEXT("%s: the same error as the explicit layout"), *Name), OptionsError, ExplicitError);
		TestTrue(FString::Printf(TEXT("%s: the same head layout as the explicit layout"), *Name), Stylized->GetHeadLayout() == Explicit.GetHeadLayout());
	}
	return true;
}

namespace UE::TextureSynthesis::Tests::ModelKinds
{
	/**
	 * A request of no model kind of this plugin: FinishRequest of another kind must refuse it without reading it. Not const,
	 * as every kind tag (TextureSynthesisModel.h): equal read-only constants may share an address.
	 */
	uint8 ForeignRequestKind = 0;

	class FForeignRequestTask final : public FTextureRequestTask
	{
	public:
		FForeignRequestTask()
			: FTextureRequestTask(&ForeignRequestKind)
		{
		}

		virtual bool IsDone() const override
		{
			return true;
		}

		virtual void Wait() const override
		{
		}

		virtual double GetStartGameThreadSeconds() const override
		{
			return 0.0;
		}
	};

	/** A source that gives other bytes for one file of another source, as an edited copy of the model would. */
	class FEditedFileSource final : public IResourceSource
	{
	public:
		FEditedFileSource(TSharedRef<const IResourceSource> InInner, FString InPath, TArray<uint8> InBytes)
			: Inner(MoveTemp(InInner))
			, Path(MoveTemp(InPath))
			, Bytes(MoveTemp(InBytes))
		{
		}

		virtual bool Exists(const FString& RelativePath) const override
		{
			return RelativePath == Path || Inner->Exists(RelativePath);
		}

		virtual bool Read(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError) const override
		{
			if (RelativePath == Path)
			{
				OutBytes = Bytes;
				return true;
			}
			return Inner->Read(RelativePath, OutBytes, OutError);
		}

		virtual FString GetDescription() const override
		{
			return FString::Printf(TEXT("%s with an edited %s"), *Inner->GetDescription(), *Path);
		}

		virtual FString DescribeFile(const FString& RelativePath) const override
		{
			return Inner->DescribeFile(RelativePath);
		}

		virtual bool GetFilePaths(TArray<FString>& OutPaths, FString& OutError) const override
		{
			return Inner->GetFilePaths(OutPaths, OutError);
		}

	private:
		TSharedRef<const IResourceSource> Inner;
		FString Path;
		TArray<uint8> Bytes;
	};

	/** InSource's file InPath with a space appended: the same meaning for a JSON reader, other bytes. */
	TSharedRef<const IResourceSource> WithEditedFile(const TSharedRef<const IResourceSource>& InSource, const FString& InPath)
	{
		TArray<uint8> Bytes;
		FString Error;
		InSource->Read(InPath, Bytes, Error);
		Bytes.Add(' ');
		return MakeShared<FEditedFileSource>(InSource, InPath, MoveTemp(Bytes));
	}
}

/**
 * The outputs of a config are listed by one helper: every entry of the outputs enum but the _MAX that UHT adds, hidden
 * entries and a Count; for every model kind of the process, the names of GetOutputs are those of GetOutputNames, in order.
 * No GPU.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisModelKindsOutputNamesTest, "TextureSynthesis.ModelKinds.OutputNames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisModelKindsOutputNamesTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Hidden entries, Count and _MAX are no outputs"), UTextureSynthesisConfig::GetOutputNames(StaticEnum<ETextureSynthesisModelKindsTestOutput>()),
		TArray<FName>({ FName(TEXT("Basecolor")), FName(TEXT("Normal")) }));
	TestTrue(TEXT("No enum gives no outputs"), UTextureSynthesisConfig::GetOutputNames(nullptr).IsEmpty());
	TestEqual(TEXT("The stylized outputs"), UE::TextureSynthesis::FTextureModel::GetOutputNames(), TArray<FName>({ FName(TEXT("Albedo")) }));

	TArray<UClass*> ConfigClasses;
	GetDerivedClasses(UTextureSynthesisConfig::StaticClass(), ConfigClasses);
	int32 NumKinds = 0;
	for (const UClass* ConfigClass : ConfigClasses)
	{
		if (ConfigClass->HasAnyClassFlags(CLASS_Abstract))
		{
			continue;
		}
		++NumKinds;
		const UTextureSynthesisConfig* Config = ConfigClass->GetDefaultObject<UTextureSynthesisConfig>();
		TArray<FName> InfoNames;
		for (const FTextureSynthesisOutputInfo& Info : Config->GetOutputs())
		{
			InfoNames.Add(Info.Name);
		}
		TestEqual(FString::Printf(TEXT("%s: GetOutputs names the outputs of GetOutputNames"), *ConfigClass->GetName()), InfoNames, Config->GetOutputNames());
		TestFalse(FString::Printf(TEXT("%s: the kind makes an output"), *ConfigClass->GetName()), InfoNames.IsEmpty());
	}
	TestTrue(TEXT("The stylized kind is among the kinds"), NumKinds >= 1);
	return true;
}

/**
 * The stylized config's outputs for options of another struct are none, with a warning, as Load refuses them; the
 * albedo is an sRGB color. No GPU.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisModelKindsOutputInfoTest, "TextureSynthesis.ModelKinds.OutputInfo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisModelKindsOutputInfoTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis::Tests::ModelKinds;

	const UStylizedTextureSynthesisConfig* Config = LoadObject<UStylizedTextureSynthesisConfig>(nullptr, DefaultConfigPath);
	if (!TestNotNull(TEXT("The default TS config asset loads"), Config))
	{
		return false;
	}
	const TArray<FTextureSynthesisOutputInfo> Outputs = Config->GetOutputs();
	TestTrue(TEXT("The albedo is a color, BGRA8 sRGB"), Outputs.Num() == 1 && Outputs[0].Usage == ETextureSynthesisOutputUsage::Color
		&& Outputs[0].Format == ERawImageFormat::BGRA8 && Outputs[0].GammaSpace == EGammaSpace::sRGB);

	AddExpectedMessagePlain(FString::Printf(TEXT("TS config asset %s: GetOutputs takes FStylizedTextureSynthesisOptions options, not StylizedTextureSynthesisInputs; no outputs"),
		*Config->GetPathName()), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FStylizedTextureSynthesisInputs NotOptions;
	TestTrue(TEXT("Options of another struct give no outputs"), Config->GetOutputs(FConstStructView::Make(NotOptions)).IsEmpty());
	return true;
}

/**
 * The model info of the stylized kind follows the content: an import into a new asset sets the version with the files
 * and the characters, synthesis size and layout sizes of the imported config; Clear sets them back to none. An import of
 * a model of a version this build does not read is refused with the reason and changes nothing. No GPU.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisModelKindsModelInfoTest, "TextureSynthesis.ModelKinds.ModelInfo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisModelKindsModelInfoTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	UStylizedTextureSynthesisConfig* Config = NewObject<UStylizedTextureSynthesisConfig>(GetTransientPackage(), NAME_None, RF_Transient);
	const TStrongObjectPtr<UStylizedTextureSynthesisConfig> Keep(Config);
	const auto TestCleared = [this, Config](const TCHAR* InWhen)
	{
		TestTrue(FString::Printf(TEXT("%s: no model version"), InWhen), Config->GetModelVersion().IsEmpty());
		TestEqual(FString::Printf(TEXT("%s: no characters"), InWhen), Config->GetNumCharacters(), 0);
		TestEqual(FString::Printf(TEXT("%s: no synthesis size"), InWhen), Config->GetSynthesisSize(), 0);
		TestEqual(FString::Printf(TEXT("%s: no FNv1 size"), InWhen), Config->GetTextureSize(EStylizedTextureSynthesisHeadLayout::FNv1), FIntPoint::ZeroValue);
		TestEqual(FString::Printf(TEXT("%s: no FNv2 size"), InWhen), Config->GetTextureSize(EStylizedTextureSynthesisHeadLayout::FNv2), FIntPoint::ZeroValue);
	};
	TestCleared(TEXT("A new asset"));

	const FString Exported = ExportDefaultModelToTemp(*this);
	if (Exported.IsEmpty())
	{
		return false;
	}
	FString Error;
	if (!TestTrueWithError(*this, TEXT("The exported model imports"), Config->ImportModel(Exported, Error), Error))
	{
		return false;
	}
	TestEqual(TEXT("The import sets the model version"), Config->GetModelVersion(), FString(TEXT("1.3-F")));
	TestEqual(TEXT("The import sets the characters"), Config->GetNumCharacters(), 153);
	TestEqual(TEXT("The import sets the synthesis size"), Config->GetSynthesisSize(), 512);
	TestEqual(TEXT("The import sets the FNv1 size"), Config->GetTextureSize(EStylizedTextureSynthesisHeadLayout::FNv1), FIntPoint(2048, 1024));
	TestEqual(TEXT("The import sets the FNv2 size"), Config->GetTextureSize(EStylizedTextureSynthesisHeadLayout::FNv2), FIntPoint(1024, 1024));
	TestEqual(TEXT("Auto has no size of its own"), Config->GetTextureSize(EStylizedTextureSynthesisHeadLayout::Auto), FIntPoint::ZeroValue);
	const TSharedPtr<const IResourceSource> Source = Config->GetResourceSource(Error);
	TestTrue(TEXT("The source describes the imported version"), Source.IsValid() && Source->GetDescription().Contains(TEXT("model 1.3-F,")));

	// A copy of the model whose linear model has a version of another major.
	const FString Unsupported = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation") / TEXT("TextureSynthesisModelKinds") / FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Unsupported, /*RequireExists*/ false, /*Tree*/ true);
	};
	if (!TestTrueWithError(*this, TEXT("Every model file copies"), CopyModelFolder(Exported, Unsupported, Error), Error))
	{
		return false;
	}
	const FString ParamsPath = Unsupported / TEXT("LinearModel/HT_F_512/ts_params.json");
	FString Params;
	if (!TestTrue(TEXT("The copy's ts_params.json reads"), FFileHelper::LoadFileToString(Params, *ParamsPath))
		|| !TestEqual(TEXT("The copy's version is replaced"), Params.ReplaceInline(TEXT("\"ts_version\": \"1.3-F\""), TEXT("\"ts_version\": \"7.0-F\"")), 1)
		|| !TestTrue(TEXT("The copy's ts_params.json writes"), FFileHelper::SaveStringToFile(Params, *ParamsPath)))
	{
		return false;
	}
	FString RefusedError;
	TestFalse(TEXT("A model of another version is refused"), Config->ImportModel(Unsupported, RefusedError));
	FString Root = FPaths::ConvertRelativePathToFull(Unsupported);
	FPaths::NormalizeDirectoryName(Root);
	// The linear model's reader refuses the version before the config's own version check.
	const FString ExpectedStart = FString::Printf(TEXT("The model in %s is not valid: Linear model %s/LinearModel/HT_F_512: "), *Root, *Root);
	TestTrue(FString::Printf(TEXT("The refusal names the model, its version and the version this build reads (%s)"), *RefusedError),
		RefusedError.StartsWith(ExpectedStart) && RefusedError.Contains(TEXT("model.ts_version \"7.0-F\" is not \"1.3-<suffix>\"")));
	TestEqual(TEXT("A refused import keeps the version"), Config->GetModelVersion(), FString(TEXT("1.3-F")));
	TestEqual(TEXT("A refused import keeps the model info"), Config->GetNumCharacters(), 153);

	Config->Clear();
	TestCleared(TEXT("After Clear"));
	return true;
}

/**
 * The content version of the stylized model: "<ts_version>-<config hash>-<files hash>", the same for the folder and the
 * asset; a change of the config or of any other
 * file that the stylization reads (picker spaces, a lighting preset) gives another version, with the files hash; a
 * README does not. It equals the version of a provider's source. No GPU.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisModelKindsContentVersionTest, "TextureSynthesis.ModelKinds.ContentVersion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisModelKindsContentVersionTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::ModelKinds;

	const UTextureSynthesisConfig* Config = LoadObject<UTextureSynthesisConfig>(nullptr, DefaultConfigPath);
	if (!TestNotNull(TEXT("The default TS config asset loads"), Config))
	{
		return false;
	}
	FString Error;
	const TSharedPtr<const IResourceSource> AssetSource = Config->GetResourceSource(Error);
	if (!TestTrueWithError(*this, TEXT("The default asset's source"), AssetSource.IsValid(), Error))
	{
		return false;
	}
	const TSharedPtr<ITextureSynthesisModel> Model = Config->CreateModel();
	if (!TestTrue(TEXT("CreateModel makes a model"), Model.IsValid()))
	{
		return false;
	}

	FString AssetVersion;
	if (!TestTrueWithError(*this, TEXT("The asset's content version reads"), Model->ReadContentVersion(AssetSource.ToSharedRef(), AssetVersion, Error), Error))
	{
		return false;
	}
	AddInfo(FString::Printf(TEXT("Content version of the reference model: %s"), *AssetVersion));
	const auto HasVersionForm = [](const FString& InVersion)
	{
		TArray<FString> Parts;
		InVersion.ParseIntoArray(Parts, TEXT("-"));
		return Parts.Num() == 4 && Parts[0] == TEXT("1.3") && Parts[1] == TEXT("F") && Parts[2].Len() == 16 && Parts[3].Len() == 16;
	};
	TestTrue(FString::Printf(TEXT("The reference model's version is <ts_version>-<config hash>-<files hash> (%s)"), *AssetVersion), HasVersionForm(AssetVersion));
	const FString Resources = GetLooseResourcesForParity(*this);
	if (!Resources.IsEmpty())
	{
		FString FolderVersion;
		TestTrueWithError(*this, TEXT("The folder's content version reads"), Model->ReadContentVersion(MakeFolderResourceSource(Resources), FolderVersion, Error), Error);
		TestEqual(TEXT("The folder and the asset of the same files have the same version"), FolderVersion, AssetVersion);
	}

	const TPair<const TCHAR*, bool> Edits[] = {
		{TEXT("Config/texture_synthesis.json"), true},
		{TEXT("Config/picker_spaces.json"), true},
		{TEXT("LightingPresets/Retro/preset.json"), true},
		{TEXT("HeadLayouts/README.md"), false}};
	TSet<FString> Versions = {AssetVersion};
	for (const TPair<const TCHAR*, bool>& Edit : Edits)
	{
		FString EditedVersion;
		if (!TestTrueWithError(*this, FString::Printf(TEXT("%s edited: the version reads"), Edit.Key), Model->ReadContentVersion(WithEditedFile(AssetSource.ToSharedRef(), Edit.Key), EditedVersion, Error), Error))
		{
			continue;
		}
		if (Edit.Value)
		{
			TestFalse(FString::Printf(TEXT("%s edited: another version (%s)"), Edit.Key, *EditedVersion), Versions.Contains(EditedVersion));
			TestTrue(FString::Printf(TEXT("%s edited: <ts_version>-<config hash>-<files hash> (%s)"), Edit.Key, *EditedVersion), HasVersionForm(EditedVersion));
			Versions.Add(EditedVersion);
		}
		else
		{
			TestEqual(FString::Printf(TEXT("%s edited: the same version"), Edit.Key), EditedVersion, AssetVersion);
		}
	}

	const TSharedPtr<ITextureSynthesisModel> Loaded = Config->CreateModel();
	if (TestTrueWithError(*this, TEXT("The model loads from the asset"), Loaded->Load(AssetSource, FConstStructView(), Error), Error))
	{
		FString LoadedVersion;
		TestTrue(TEXT("A loaded model reads the same content version of its source"), Loaded->ReadContentVersion(AssetSource.ToSharedRef(), LoadedVersion, Error)
			&& LoadedVersion == AssetVersion);
	}
	return true;
}

/**
 * FinishRequest refuses a request of another kind, even one that is done, with a message and without images, so that no
 * kind reads another kind's request as its own. No GPU.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisModelKindsForeignRequestTest, "TextureSynthesis.ModelKinds.ForeignRequest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisModelKindsForeignRequestTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests::ModelKinds;

	FTextureModel Model;
	FForeignRequestTask Foreign;
	TMap<FName, FImage> Images;
	Images.Add(FName(TEXT("Albedo")), FImage(1, 1, ERawImageFormat::BGRA8));
	FString Error;
	ITextureSynthesisModel& Interface = Model;
	TestFalse(TEXT("A request of another kind is refused"), Interface.FinishRequest(Foreign, Images, Error));
	TestEqual(TEXT("The refusal says why"), Error, FString(TEXT("The texture request was made by another kind of texture model.")));
	TestTrue(TEXT("No image is given"), Images.IsEmpty());
	TestFalse(TEXT("The foreign request is not of the stylized kind"), Foreign.IsOfKind(nullptr));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
