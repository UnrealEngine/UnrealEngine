// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Algo/Find.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include <atomic>
#include "Misc/ScopeExit.h"
#include "TattooBuilder/SurfaceData/CharacterTattooBuilderSurfaceDataBuilder.h"
#include "TextureResource.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "VectorTypes.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

namespace UE::CharacterEditToolsEditor::Tattoo::SurfaceDataTests
{
	/** The canonical body pair and the assets imported or built from it. */
	const TCHAR* const ReferencePath = TEXT("/MetaHumanFortClass/TattooBuilderToolPack/Reference/SM_TattooBuilderBodyUVReference.SM_TattooBuilderBodyUVReference");
	const TCHAR* const BodyPath = TEXT("/MetaHumanFortClass/SkeletalMeshEditToolPack/Body/SKM_M_MED_Body.SKM_M_MED_Body");
	const TCHAR* const FortConfigPath = TEXT("/MetaHumanFortClass/TattooBuilderToolPack/DA_FortTattooBuilderConfig.DA_FortTattooBuilderConfig");

	/** Saved surface data of the Fort config: InSurface "Body" with a body id, or "Face" with NAME_None. Null when it isn't there. */
	const UCharacterTattooBuilderSurfaceData* FindSavedSurfaceData(FName InSurface, FName InBodyId)
	{
		const UCharacterTattooBuilderConfig* Config = LoadObject<UCharacterTattooBuilderConfig>(nullptr,
			TEXT("/MetaHumanFortClass/TattooBuilderToolPack/DA_FortTattooBuilderConfig.DA_FortTattooBuilderConfig"), nullptr, LOAD_NoWarn | LOAD_Quiet);
		const FCharacterTattooBuilderSurfaceConfig* Surface = Config ? Config->FindSurface(InSurface) : nullptr;
		return Surface ? Surface->SurfaceData.FindRef(InBodyId).Get() : nullptr;
	}

	/** guides.validate_preparation: the canonical TattooUV has 12570 triangles in 10 islands. */
	constexpr int32 CanonicalTriangles = 12570;
	constexpr int32 CanonicalIslands = 10;

	UTexture2D* MakeSolidTexture(const FColor& InColor, int32 InSize = 4)
	{
		UTexture2D* Texture = UTexture2D::CreateTransient(InSize, InSize, PF_B8G8R8A8, NAME_None);
		check(Texture);
		Texture->SRGB = true;
		Texture->Filter = TF_Bilinear;
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;

		TArray<FColor> Pixels;
		Pixels.Init(InColor, InSize * InSize);
		FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
		void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Data, Pixels.GetData(), Pixels.Num() * sizeof(FColor));
		Mip.BulkData.Unlock();
		// The source is set after UpdateResource on purpose: with a source present, UpdateResource starts an async texture build and the
		// GPU samples the default placeholder texture until it finishes. The CPU backend's default artwork reader needs the source.
		Texture->UpdateResource();
		Texture->GetPartial<FTextureBuildData>().Source.Init(InSize, InSize, /*NumSlices*/ 1, /*NumMips*/ 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
		return Texture;
	}

	/** Sees whether a log line containing Needle is written while it lives (the compositor reports skipped work this way). */
	class FTattooLogWatcher : public FOutputDevice
	{
	public:
		explicit FTattooLogWatcher(const TCHAR* InNeedle)
			: Needle(InNeedle)
		{
			GLog->AddOutputDevice(this);
		}
		virtual ~FTattooLogWatcher() override
		{
			GLog->RemoveOutputDevice(this);
		}
		virtual void Serialize(const TCHAR* InData, ELogVerbosity::Type InVerbosity, const FName& InCategory) override
		{
			if (InData && FCString::Strstr(InData, *Needle))
			{
				bSeen = true;
			}
		}
		virtual bool CanBeUsedOnAnyThread() const override
		{
			return true;
		}
		bool HasSeen() const
		{
			return bSeen;
		}
	private:
		FString Needle;
		std::atomic<bool> bSeen = false;
	};

	/** The compositors' warning when the tool's request carries no transfer buffers (an error, never a deferral). */
	const TCHAR* const MissingTransferBuffers = TEXT("asks for a UV transfer without transfer buffers");

	/** The compositor factory's log line when it falls back from the GPU backend (CharacterTattooBuilderCompositorFactory.cpp). */
	const TCHAR* const CpuFallbackLog = TEXT("the GPU compositor is not available on this RHI; using the CPU compositor");

}

/** Python-compatible float formatting (json.dumps / repr) used to compute the revision digest. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderSurfaceDataPythonFloatTest, "CharacterCreationTools.TattooBuilder.SurfaceData.PythonFloat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderSurfaceDataPythonFloatTest::RunTest(const FString& Parameters)
{
	using UE::CharacterEditToolsEditor::Tattoo::FCharacterTattooBuilderSurfaceDataBuilder;

	const TPair<double, const TCHAR*> Cases[] =
	{
		{ 0.0, TEXT("0.0") }, { -0.0, TEXT("-0.0") }, { 1.0, TEXT("1.0") }, { 0.5, TEXT("0.5") }, { 0.1, TEXT("0.1") },
		{ 0.0001, TEXT("0.0001") }, { 1e-05, TEXT("1e-05") }, { 1.5e-05, TEXT("1.5e-05") }, { -0.25, TEXT("-0.25") },
		{ 123.0, TEXT("123.0") }, { 1e16, TEXT("1e+16") }, { 1234567890123456.0, TEXT("1234567890123456.0") },
		{ double(0.3f), TEXT("0.30000001192092896") }, { double(0.123456f), TEXT("0.12345600128173828") },
	};
	for (const TPair<double, const TCHAR*>& Case : Cases)
	{
		TestEqual(FString::Printf(TEXT("repr(%.17g)"), Case.Key), FCharacterTattooBuilderSurfaceDataBuilder::FormatPythonFloat(Case.Key), FString(Case.Value));
	}

	// hashlib.sha256(json.dumps([[[0.5,0.25]],[[1.0,0.0]]], separators=(',',':')).encode()).hexdigest()
	const TArray<FVector2f> Source = { FVector2f(0.5f, 0.25f) };
	const TArray<FVector2f> Target = { FVector2f(1.f, 0.f) };
	TestEqual(TEXT("Revision of a one-corner layout"), FCharacterTattooBuilderSurfaceDataBuilder::ComputeRevision(Source, Target),
		FString(TEXT("dc54936bf6fc4eb7b8442090fa7f4023efb34965f1fc1c7f4fbe9e7298db4a35")));
	return true;
}

/** Guide edges and islands of a synthetic layout (two quads, one island each). */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderSurfaceDataGuideEdgesTest, "CharacterCreationTools.TattooBuilder.SurfaceData.GuideEdges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderSurfaceDataGuideEdgesTest::RunTest(const FString& Parameters)
{
	using UE::CharacterEditToolsEditor::Tattoo::FCharacterTattooBuilderSurfaceDataBuilder;

	const TArray<FVector2f> Triangles =
	{
		// Quad 1 (shared diagonal), quad 2 apart.
		FVector2f(0.f, 0.f), FVector2f(.4f, 0.f), FVector2f(.4f, .4f),
		FVector2f(0.f, 0.f), FVector2f(.4f, .4f), FVector2f(0.f, .4f),
		FVector2f(.6f, .6f), FVector2f(1.f, .6f), FVector2f(1.f, 1.f),
		FVector2f(.6f, .6f), FVector2f(1.f, 1.f), FVector2f(.6f, 1.f),
	};
	TArray<FVector2f> Edges;
	int32 Islands = 0;
	FText Error;
	TestTrue(TEXT("Guide edges build"), FCharacterTattooBuilderSurfaceDataBuilder::BuildGuideEdges(Triangles, Edges, Islands, Error));
	TestEqual(TEXT("Boundary edges (4 per quad, diagonals are interior)"), Edges.Num() / 2, 8);
	TestEqual(TEXT("Islands"), Islands, 2);

	const TArray<FVector2f> Outside = { FVector2f(0.f, 0.f), FVector2f(1.5f, 0.f), FVector2f(0.f, 1.f) };
	TestFalse(TEXT("Non-unit guide UVs are refused"), FCharacterTattooBuilderSurfaceDataBuilder::BuildGuideEdges(Outside, Edges, Islands, Error));

	// Two target triangles on the same spot whose source UVs differ: one ambiguous region, in source UV.
	const TArray<FVector2f> Target = { FVector2f(.1f, .1f), FVector2f(.3f, .1f), FVector2f(.1f, .3f), FVector2f(.1f, .1f), FVector2f(.3f, .1f), FVector2f(.1f, .3f) };
	const TArray<FVector2f> Source = { FVector2f(.5f, .5f), FVector2f(.6f, .5f), FVector2f(.5f, .6f), FVector2f(.7f, .7f), FVector2f(.8f, .7f), FVector2f(.7f, .8f) };
	TArray<FBox2f> Regions;
	int32 Overlaps = 0;
	FCharacterTattooBuilderSurfaceDataBuilder::FindAmbiguousRegions(Source, Target, Regions, Overlaps);
	TestEqual(TEXT("Overlaps"), Overlaps, 1);
	if (TestEqual(TEXT("Ambiguous regions"), Regions.Num(), 1))
	{
		TestTrue(TEXT("The region spans both source footprints"), Regions[0].Min.Equals(FVector2f(.5f, .5f), 1e-4f) && Regions[0].Max.Equals(FVector2f(.8f, .8f), 1e-4f));
	}
	return true;
}

/**
 * The builder on SM_TattooBuilderBodyUVReference + SKM_M_MED_Body reproduces the expected canonical pair: one transfer
 * triangle per reference triangle (12570), max position error < .002 cm, UV0 error < 1e-5, 10 guide islands, and a
 * revision that is stable across builds and equal to the Fort config's saved m_med body data.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderSurfaceDataCanonicalBodyTest, "CharacterCreationTools.TattooBuilder.SurfaceData.CanonicalBody",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderSurfaceDataCanonicalBodyTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo;
	using namespace UE::CharacterEditToolsEditor::Tattoo::SurfaceDataTests;

	const UStaticMesh* Reference = LoadObject<UStaticMesh>(nullptr, ReferencePath);
	const USkeletalMesh* Body = LoadObject<USkeletalMesh>(nullptr, BodyPath);
	if (!Reference || !Body)
	{
		AddInfo(FString::Printf(TEXT("Skipping canonical-pair coverage because %s or %s is not mounted."), ReferencePath, BodyPath));
		return true;
	}

	FCharacterTattooBuilderSurfaceDataBuildReport Report;
	FText Error;
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data(NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage()));
	const double StartSeconds = FPlatformTime::Seconds();
	const bool bBuilt = FCharacterTattooBuilderSurfaceDataBuilder::Build(Reference, Body, Data.Get(), Report, Error);
	AddInfo(FString::Printf(TEXT("Built in %.2f s: %s"), FPlatformTime::Seconds() - StartSeconds, *Report.ToString()));
	if (!TestTrue(FString::Printf(TEXT("The canonical pair builds (%s)"), *Error.ToString()), bBuilt))
	{
		return true;
	}

	TestEqual(TEXT("Reference triangles"), Report.Triangles, CanonicalTriangles);
	TestEqual(TEXT("Transfer corners"), Data->TransferSourceUVs.Num(), CanonicalTriangles * 3);
	TestEqual(TEXT("Source and target corners match"), Data->TransferTargetUVs.Num(), Data->TransferSourceUVs.Num());
	TestTrue(TEXT("Max position error < .002 cm"), Report.MaxPositionErrorCm < FCharacterTattooBuilderSurfaceDataBuilder::PositionToleranceCm);
	TestTrue(TEXT("Max UV0 error < 1e-5"), Report.MaxUV0Error < FCharacterTattooBuilderSurfaceDataBuilder::SourceUVTolerance);
	TestTrue(TEXT("Render UV0 packing difference <= .001"), Report.MaxRenderUV0PackingDifference <= FCharacterTattooBuilderSurfaceDataBuilder::RenderUVTolerance);
	TestEqual(TEXT("Guide islands"), Report.GuideIslands, CanonicalIslands);
	TestTrue(TEXT("Guide boundary edges exist"), Data->GuideEdges.Num() > 0 && Data->GuideEdges.Num() % 2 == 0);
	TestEqual(TEXT("Layout id"), Data->LayoutId, FCharacterTattooBuilderSurfaceDataBuilder::FortBodyLayoutId);
	TestEqual(TEXT("Revision is a sha256"), Data->Revision.Len(), 64);
	TestTrue(TEXT("The canonical path is taken"), Report.bCanonical);
	TestTrue(TEXT("LayoutRevision == MappingRevision == Revision"), Data->LayoutRevision == Data->Revision && Data->MappingRevision == Data->Revision);
	TestEqual(TEXT("Authoring triangles are the reference's"), Data->AuthoringTriangleUVs.Num(), CanonicalTriangles * 3);

	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Again(NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage()));
	FCharacterTattooBuilderSurfaceDataBuildReport AgainReport;
	if (TestTrue(TEXT("A second build succeeds"), FCharacterTattooBuilderSurfaceDataBuilder::Build(Reference, Body, Again.Get(), AgainReport, Error)))
	{
		TestEqual(TEXT("The revision is stable"), Again->Revision, Data->Revision);
		TestTrue(TEXT("The transfer corners are stable"), Again->TransferSourceUVs == Data->TransferSourceUVs && Again->TransferTargetUVs == Data->TransferTargetUVs);
	}

	if (const UCharacterTattooBuilderSurfaceData* Saved = FindSavedSurfaceData(TEXT("Body"), TEXT("m_med")))
	{
		TestEqual(TEXT("The saved m_med body data is up to date (same revision)"), Saved->Revision, Data->Revision);
		TestEqual(TEXT("The saved m_med body data has every transfer corner"), Saved->TransferSourceUVs.Num(), Data->TransferSourceUVs.Num());
		TestTrue(TEXT("The saved m_med body transfer UVs match the rebuild"), Saved->TransferSourceUVs == Data->TransferSourceUVs
			&& Saved->TransferTargetUVs == Data->TransferTargetUVs);
		TestTrue(TEXT("The saved m_med body transfer UVs match the rebuild"), Saved->TransferSourceUVs == Data->TransferSourceUVs
			&& Saved->TransferTargetUVs == Data->TransferTargetUVs);
	}
	else
	{
		AddInfo(TEXT("Skipping canonical-pair coverage because the saved m_med body surface data is not mounted."));
		return true;
	}
	return true;
}

namespace UE::CharacterEditToolsEditor::Tattoo::SurfaceDataTests
{
	/** The body_profiles catalog and the meshes validated by body_validation 'correspondence'. */
	struct FBodyEntry
	{
		const TCHAR* BodyId;
		const TCHAR* MeshPath;
	};
	const FBodyEntry Bodies[] =
	{
		{ TEXT("m_med"), TEXT("/MetaHumanFortClass/SkeletalMeshEditToolPack/Body/SKM_M_MED_Body.SKM_M_MED_Body") },
		{ TEXT("f_med"), TEXT("/MetaHumanFortClass/SkeletalMeshEditToolPack/Body/SKM_F_MED_Body.SKM_F_MED_Body") },
		{ TEXT("f_lrg"), TEXT("/MetaHumanFortClass/SkeletalMeshEditToolPack/Body/SKM_F_LRG_Body.SKM_F_LRG_Body") },
		{ TEXT("m_lrg"), TEXT("/MetaHumanFortClass/SkeletalMeshEditToolPack/Body/SKM_M_LRG_Body.SKM_M_LRG_Body") },
	};

	/**
	 * Offline reference constants from the commandlet's -DumpJson output for each
	 * body ({source, production, rendered} as reference.read_mesh returns them) fed to uv_correspondence.rendered_corners +
	 * transfer_layout and uv_audit.overlaps of the shelf-60918513 Python, with mapping_revision =
	 * sha256(json.dumps([source_uv, target_uv], separators=(',', ':'))) as reference.validate_pair computes it.
	 */
	struct FBodyReference
	{
		const TCHAR* BodyId;
		int32 TransferTriangles;
		const TCHAR* MappingRevision;
		int32 ReferenceSourceOverlaps;
		int32 BodySourceOverlaps;
		int32 TargetOverlaps;
		int32 AmbiguousRegions;
	};
	const FBodyReference BodyReferences[] =
	{
		// Python 3 run on 2026-11-23 (r805192 dumps); every value matched the native build bit for bit. Coverage error 9.2157e-19 on all three.
		{ TEXT("f_med"), 15098, TEXT("275d48ea79196aecd119f804647bc86e7f9dbdaa70269b28b59da6008bdaecd4"), 6, 6, 72, 54 },
		{ TEXT("f_lrg"), 15336, TEXT("ec40bf3f6880812d0ae725d1c86aacab053cc0b890cbfe59a1adf9fe9806ee35"), 6, 6, 72, 54 },
		{ TEXT("m_lrg"), 14482, TEXT("52a7032d62f85e82058e51d17f171c0a5a92a7f43cc18df1b55a8617975e51f5"), 6, 6, 72, 54 },
	};

	/** Coverage tolerance of transfer_layout, used as the bound on the reported error. */
	constexpr double MaxCoverageAreaError = 1e-11;
	/** The overlay must finish in < 60 s per body. */
	constexpr double MaxTransferSeconds = 60.0;

	/** Builds a body's surface data in memory with the commandlet's options (canonical = m_med). Null with OutError on failure. */
	UCharacterTattooBuilderSurfaceData* BuildBody(TNotNull<const UStaticMesh*> InReference, TNotNull<const USkeletalMesh*> InCanonical, const FBodyEntry& InBody,
		FCharacterTattooBuilderSurfaceDataBuildReport& OutReport, FText& OutError)
	{
		const USkeletalMesh* Body = LoadObject<USkeletalMesh>(nullptr, InBody.MeshPath);
		if (!Body)
		{
			OutError = FText::FromString(FString::Printf(TEXT("%s is not in this project."), InBody.MeshPath));
			return nullptr;
		}
		FCharacterTattooBuilderSurfaceDataBuildOptions Options;
		Options.Reference = InReference;
		Options.Body = Body;
		Options.Canonical = InCanonical;
		Options.BodyId = InBody.BodyId;
		const FName Name = MakeUniqueObjectName(GetTransientPackage(), UCharacterTattooBuilderSurfaceData::StaticClass(),
			FName(FString::Printf(TEXT("SD_TattooBodyTest_%s"), InBody.BodyId)));
		UCharacterTattooBuilderSurfaceData* Data = NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage(), Name, RF_Transient);
		if (!FCharacterTattooBuilderSurfaceDataBuilder::Build(Options, Data, OutReport, OutError))
		{
			return nullptr;
		}
		return Data;
	}

	/**
	 * body_validation.gpu golden through the tool API: red (u .35, v .4, w .6, h .55, op .25) + blue (u .55, v .45, w .3, h .4, op .5)
	 * authored in TattooUV give, on the body's UV0, overlap (.2, 0, .8, .5), red (1, 0, 0, .25), blue (0, 0, 1, .5) and clear 0 within
	 * .003, sampled at transfer-triangle centroids (TattooUV v > .9 skipped: foot ambiguity). InSurfaceData, when set, replaces the
	 * config's Body surface data of InBodyId (in-memory builds). Returns the max error, or a negative value when it could not sample.
	 */
	double RunBodyGolden(FAutomationTestBase& InTest, TNotNull<const UCharacterTattooBuilderConfig*> InFortConfig, FName InBodyId, TNotNull<const UCharacterTattooBuilderSurfaceData*> InSurfaceData,
		bool bInInjectSurfaceData, ECharacterTattooBuilderBackend InBackend, int32 InResolution = 1024)
	{
		const FString Context = FString::Printf(TEXT("[%s, %s] "), *InBodyId.ToString(), *UEnum::GetValueAsString(InBackend));
		const FName BodySurface = TEXT("Body");
		const TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(DuplicateObject<UCharacterTattooBuilderConfig>(InFortConfig, GetTransientPackage()));
		for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
		{
			ConfigSurface.OutputTextureResolution = UE::CharacterEditTools::Tattoo::MakeResolution(InResolution);
		}
		Config->Quality.bUseInteractiveResolution = false;
		Config->Quality.CompositorBackend = InBackend;
		if (bInInjectSurfaceData)
		{
			FCharacterTattooBuilderSurfaceConfig* Surface = Config->Surfaces.FindByPredicate([BodySurface](const FCharacterTattooBuilderSurfaceConfig& InSurface)
			{
				return InSurface.Name == BodySurface;
			});
			if (!Surface)
			{
				InTest.AddError(Context + TEXT("The Fort config has no Body surface."));
				return -1.0;
			}
			Surface->SurfaceData.Add(InBodyId, const_cast<UCharacterTattooBuilderSurfaceData*>(ImplicitConv<const UCharacterTattooBuilderSurfaceData*>(InSurfaceData)));
		}

		const TStrongObjectPtr<UTexture2D> Red(MakeSolidTexture(FColor(255, 0, 0, 255)));
		const TStrongObjectPtr<UTexture2D> Blue(MakeSolidTexture(FColor(0, 0, 255, 255)));
		const TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool(NewObject<UCharacterEditTattooBuilderTool>(GetTransientPackage()));
		ON_SCOPE_EXIT
		{
			Tool->Shutdown();
		};
		FCharacterTattooBuilderToolInitParams InitParams;
		InitParams.Config = Config.Get();
		InitParams.BodyId = InBodyId;
		InitParams.ToolName = TEXT("TattooBuilder");
		{
			// A GPU leg must run on the GPU: the factory only logs its CPU fallback (no SM5 compute).
			const FTattooLogWatcher FallbackWatcher(CpuFallbackLog);
			Tool->Initialize(InitParams);
			if (InBackend == ECharacterTattooBuilderBackend::GPU && FallbackWatcher.HasSeen())
			{
				InTest.AddError(Context + TEXT("The GPU leg fell back to the CPU compositor (the factory logged it); the golden would not test the GPU."));
				return -1.0;
			}
		}

		FText Error;
		const bool bBodySet = Tool->SetBody(InBodyId, Error);
		if (!InTest.TestTrue(Context + FString::Printf(TEXT("SetBody (%s)"), *Error.ToString()), bBodySet))
		{
			return -1.0;
		}

		const FTattooLogWatcher TransferWatcher(MissingTransferBuffers);
		FCharacterTattooBuilderUVPlacement RedPlacement;
		RedPlacement.Surface = BodySurface;
		RedPlacement.Center = FVector2D(.35, .4);
		RedPlacement.Size = FVector2D(.6, .55);
		FCharacterTattooBuilderUVPlacement BluePlacement = RedPlacement;
		BluePlacement.Center = FVector2D(.55, .45);
		BluePlacement.Size = FVector2D(.3, .4);
		const FGuid RedId = Tool->AddUVLayer(Red.Get(), RedPlacement, /*bInMatchTextureAspect*/ false, Error);
		const FGuid BlueId = RedId.IsValid() ? Tool->AddUVLayer(Blue.Get(), BluePlacement, /*bInMatchTextureAspect*/ false, Error) : FGuid();
		if (!InTest.TestTrue(Context + FString::Printf(TEXT("The two layers are added (%s)"), *Error.ToString()), RedId.IsValid() && BlueId.IsValid()))
		{
			return -1.0;
		}
		InTest.TestTrue(Context + TEXT("Red opacity"), Tool->SetLayerOpacity(RedId, .25f, Error));
		InTest.TestTrue(Context + TEXT("Blue opacity"), Tool->SetLayerOpacity(BlueId, .5f, Error));
		if (!InTest.TestTrue(Context + TEXT("The composite finishes"), Tool->WaitForIdle(60.f)))
		{
			return -1.0;
		}
		if (TransferWatcher.HasSeen())
		{
			// An error, never a deferral: the tool's BuildRequest must provide the transfer buffers.
			InTest.AddError(Context + TEXT("needs S3-E: the tool's request carries no UV transfer buffers, so the compositor cleared Body; BuildRequest must set ")
				TEXT("FCharacterTattooBuilderTransferGeometry::Buffers (FCharacterTattooBuilderUVTransferBuffers::FindOrCreate of the body's surface data)."));
			return -1.0;
		}

		const TArray<FCharacterTattooBuilderSurfaceOutput> Outputs = Tool->GetOutputs();
		const FCharacterTattooBuilderSurfaceOutput* Output = Outputs.FindByPredicate([BodySurface](const FCharacterTattooBuilderSurfaceOutput& InOutput)
			{
				return InOutput.Surface == BodySurface;
			});
		if (Output == nullptr || Output->Color == nullptr || Output->Alpha == nullptr)
		{
			InTest.AddError(Context + TEXT("The Body output exists"));
			return -1.0;
		}
		InTest.TestTrue(Context + TEXT("The Body output has content"), Output->bHasContent);
		InTest.TestEqual(Context + TEXT("The Body output size"), Output->Color->SizeX, InResolution);

		TArray<FLinearColor> ColorPixels;
		TArray<FLinearColor> AlphaPixels;
		FReadSurfaceDataFlags Flags(RCM_MinMax);
		Flags.SetLinearToGamma(false);
		const bool bRead = UE::CharacterEditTools::Tattoo::OutputReadback::ReadTattooOutputLinear(Output->Color->GameThread_GetRenderTargetResource(), ColorPixels, Flags)
			&& UE::CharacterEditTools::Tattoo::OutputReadback::ReadTattooOutputLinear(Output->Alpha->GameThread_GetRenderTargetResource(), AlphaPixels, Flags);
		if (!InTest.TestTrue(Context + TEXT("The maps read back"), bRead && ColorPixels.Num() == InResolution * InResolution && AlphaPixels.Num() == ColorPixels.Num()))
		{
			return -1.0;
		}

		// body_validation.gpu: sample transfer-triangle centroids away from artwork edges and the ambiguous feet.
		enum EGroup { Overlap, RedOnly, BlueOnly, Clear, NumGroups };
		const FVector4d Expected[NumGroups] = { FVector4d(.2, 0, .8, .5), FVector4d(1, 0, 0, .25), FVector4d(0, 0, 1, .5), FVector4d(0, 0, 0, 0) };
		const TCHAR* const GroupNames[NumGroups] = { TEXT("overlap"), TEXT("red"), TEXT("blue"), TEXT("clear") };
		int32 Counts[NumGroups] = {};
		double MaxError = 0.0;
		FString Worst;
		const TArray<FVector2f>& Source = InSurfaceData->TransferSourceUVs;
		const TArray<FVector2f>& Target = InSurfaceData->TransferTargetUVs;
		for (int32 Start = 0; Start + 2 < Target.Num(); Start += 3)
		{
			const FVector2D T0(Target[Start]);
			const FVector2D T1(Target[Start + 1]);
			const FVector2D T2(Target[Start + 2]);
			const double Area = UE::Geometry::Orient(T0, T1, T2);
			if (FMath::Abs(Area) * InResolution * InResolution / 2.0 < 12.0)
			{
				continue;
			}
			const int32 X = static_cast<int32>((T0.X + T1.X + T2.X) / 3.0 * InResolution);
			const int32 Y = static_cast<int32>((T0.Y + T1.Y + T2.Y) / 3.0 * InResolution);
			const FVector2D Point((X + .5) / InResolution, (Y + .5) / InResolution);
			const double W0 = UE::Geometry::Orient(Point, T1, T2) / Area;
			const double W1 = UE::Geometry::Orient(T0, Point, T2) / Area;
			const double W2 = UE::Geometry::Orient(T0, T1, Point) / Area;
			if (FMath::Min3(W0, W1, W2) < .1 || X < 0 || Y < 0 || X >= InResolution || Y >= InResolution)
			{
				continue;
			}
			const FVector2D S0(Source[Start]);
			const FVector2D S1(Source[Start + 1]);
			const FVector2D S2(Source[Start + 2]);
			const double U = W0 * S0.X + W1 * S1.X + (1.0 - W0 - W1) * S2.X;
			const double V = W0 * S0.Y + W1 * S1.Y + (1.0 - W0 - W1) * S2.Y;
			auto Near = [](double InValue, std::initializer_list<double> InBounds)
			{
				for (const double Bound : InBounds)
				{
					if (FMath::Abs(InValue - Bound) < .008)
					{
						return true;
					}
				}
				return false;
			};
			if (V > .9 || Near(U, { .05, .65, .4, .7 }) || Near(V, { .125, .675, .25, .65 }))
			{
				continue;
			}
			const bool bRed = U > .05 && U < .65 && V > .125 && V < .675;
			const bool bBlue = U > .4 && U < .7 && V > .25 && V < .65;
			const EGroup Group = bRed && bBlue ? Overlap : bRed ? RedOnly : bBlue ? BlueOnly : Clear;
			if (Counts[Group] >= 16)
			{
				continue;
			}
			++Counts[Group];
			const FLinearColor& Rgb = ColorPixels[Y * InResolution + X];
			const FLinearColor& Alpha = AlphaPixels[Y * InResolution + X];
			const FVector4d Actual(Rgb.R, Rgb.G, Rgb.B, Alpha.R);
			if (!FMath::IsFinite(Actual.X) || !FMath::IsFinite(Actual.Y) || !FMath::IsFinite(Actual.Z) || !FMath::IsFinite(Actual.W) || !FMath::IsFinite(Rgb.A))
			{
				MaxError = TNumericLimits<double>::Max();
				Worst = FString::Printf(TEXT("%s at pixel (%d, %d) contains a non-finite sample"), GroupNames[Group], X, Y);
				break;
			}
			const double SampleError = FMath::Max(FMath::Max(FMath::Abs(Actual.X - Expected[Group].X), FMath::Abs(Actual.Y - Expected[Group].Y)),
				FMath::Max(FMath::Abs(Actual.Z - Expected[Group].Z), FMath::Max(FMath::Abs(Actual.W - Expected[Group].W), FMath::Abs(double(Rgb.A) - Expected[Group].W))));
			if (SampleError > MaxError)
			{
				MaxError = SampleError;
				Worst = FString::Printf(TEXT("%s at pixel (%d, %d), TattooUV (%.4f, %.4f): (%.4f, %.4f, %.4f, %.4f)"),
					GroupNames[Group], X, Y, U, V, Actual.X, Actual.Y, Actual.Z, Actual.W);
			}
			if (Counts[Overlap] >= 16 && Counts[RedOnly] >= 16 && Counts[BlueOnly] >= 16 && Counts[Clear] >= 16)
			{
				break;
			}
		}

		bool bSampled = true;
		for (int32 Group = 0; Group < NumGroups; ++Group)
		{
			bSampled &= InTest.TestTrue(Context + FString::Printf(TEXT("At least 8 %s samples (%d)"), GroupNames[Group], Counts[Group]), Counts[Group] >= 8);
		}
		InTest.AddInfo(Context + FString::Printf(TEXT("Body golden max error %.5f over %d/%d/%d/%d samples (worst: %s)"), MaxError,
			Counts[Overlap], Counts[RedOnly], Counts[BlueOnly], Counts[Clear], *Worst));
		InTest.TestTrue(Context + FString::Printf(TEXT("Body golden within .003 (max %.5f, worst %s)"), MaxError, *Worst), MaxError <= .003);
		return bSampled ? MaxError : -1.0;
	}

	/** Appends one row to Saved/TattooBuilder/Benchmarks/<InFile> (header first) and copies it to -TSBaselineDir when given. */
	bool AppendCsvRow(const FString& InFile, const FString& InHeader, const FString& InRow)
	{
		TArray<FString> Directories = { FPaths::ProjectSavedDir() / TEXT("TattooBuilder/Benchmarks") };
		FString BaselineDir;
		if (FParse::Value(FCommandLine::Get(), TEXT("TSBaselineDir="), BaselineDir))
		{
			Directories.Add(BaselineDir);
		}
		for (const FString& Directory : Directories)
		{
			if (!IFileManager::Get().MakeDirectory(*Directory, /*Tree*/ true))
			{
				return false;
			}
			const FString Path = Directory / InFile;
			FString Text;
			if (!FFileHelper::LoadFileToString(Text, *Path))
			{
				Text = InHeader + TEXT("\n");
			}
			Text += InRow + TEXT("\n");
			if (!FFileHelper::SaveStringToFile(Text, *Path))
			{
				return false;
			}
		}
		return true;
	}
}

/**
 * body_validation.gpu on m_med through the tool API with DA_FortTattooBuilderConfig and its saved m_med body data.
 * NonNullRHI: the golden is the GPU compositor's output; -nullrhi runs skip the test.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUVTransferCanonicalBodyTest, "CharacterCreationTools.TattooBuilder.UVTransfer.CanonicalBody",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUVTransferCanonicalBodyTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::SurfaceDataTests;

	const UCharacterTattooBuilderConfig* FortConfig = LoadObject<UCharacterTattooBuilderConfig>(nullptr, FortConfigPath);
	const UCharacterTattooBuilderSurfaceData* SurfaceData = FindSavedSurfaceData(TEXT("Body"), TEXT("m_med"));
	if (!FortConfig || !SurfaceData)
	{
		AddInfo(FString::Printf(TEXT("Skipping saved m_med golden coverage because %s or its surface data is not mounted."), FortConfigPath));
		return true;
	}
	if (!TestTrue(TEXT("A renderer is available (the test is NonNullRHI)"), FApp::CanEverRender()))
	{
		return false;
	}
	return RunBodyGolden(*this, FortConfig, TEXT("m_med"), SurfaceData, /*bInInjectSurfaceData*/ false, ECharacterTattooBuilderBackend::GPU) >= 0.0;
}

/**
 * The overlay transfer of f_med, f_lrg and m_lrg against the canonical m_med pair. Every body shares the
 * canonical LayoutRevision; each has its own MappingRevision (== Revision) equal to the recorded digest and matching
 * transfer-triangle and overlap counts, a coverage error within tolerance, and two builds are identical.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderSurfaceDataBodiesTest, "CharacterCreationTools.TattooBuilder.SurfaceData.Bodies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderSurfaceDataBodiesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo;
	using namespace UE::CharacterEditToolsEditor::Tattoo::SurfaceDataTests;

	const UStaticMesh* Reference = LoadObject<UStaticMesh>(nullptr, ReferencePath);
	const USkeletalMesh* Canonical = LoadObject<USkeletalMesh>(nullptr, BodyPath);
	if (!Reference || !Canonical)
	{
		AddInfo(FString::Printf(TEXT("Skipping body-overlay coverage because %s or %s is not mounted."), ReferencePath, BodyPath));
		return true;
	}
	for (const FBodyEntry& Body : Bodies)
	{
		if (!LoadObject<USkeletalMesh>(nullptr, Body.MeshPath) || !FindSavedSurfaceData(TEXT("Body"), FName(Body.BodyId)))
		{
			AddInfo(FString::Printf(TEXT("Skipping body-overlay coverage because %s or its saved surface data is not mounted."), Body.MeshPath));
			return true;
		}
	}

	// The canonical body gives the layout revision every body must share.
	FCharacterTattooBuilderSurfaceDataBuildReport CanonicalReport;
	FText Error;
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> CanonicalData(BuildBody(Reference, Canonical, Bodies[0], CanonicalReport, Error));
	if (!TestTrue(FString::Printf(TEXT("m_med builds (%s)"), *Error.ToString()), CanonicalData.IsValid()))
	{
		return true;
	}
	TestTrue(TEXT("m_med is the canonical body"), CanonicalReport.bCanonical);
	TestEqual(TEXT("m_med LayoutRevision == Revision"), CanonicalData->LayoutRevision, CanonicalData->Revision);
	TestEqual(TEXT("m_med MappingRevision == Revision"), CanonicalData->MappingRevision, CanonicalData->Revision);
	TestEqual(TEXT("m_med BodyId"), CanonicalData->BodyId, FName(TEXT("m_med")));
	if (const UCharacterTattooBuilderSurfaceData* Saved = FindSavedSurfaceData(TEXT("Body"), TEXT("m_med")))
	{
		TestEqual(TEXT("The layout revision is the saved m_med body data's revision"), CanonicalData->LayoutRevision, Saved->Revision);
	}
	else
	{
		AddInfo(TEXT("Skipping body-overlay coverage because the saved m_med body surface data is not mounted."));
		return true;
	}

	const FString CsvHeader = TEXT("body,transfer_triangles,mapping_revision,layout_revision,max_coverage_area_error,reference_source_overlaps,body_source_overlaps,")
		TEXT("target_overlaps,ambiguous_regions,max_render_position_error_cm,max_render_uv_error,seconds");
	for (int32 BodyIndex = 1; BodyIndex < UE_ARRAY_COUNT(Bodies); ++BodyIndex)
	{
		const FBodyEntry& Body = Bodies[BodyIndex];
		const FString Name = Body.BodyId;
		FCharacterTattooBuilderSurfaceDataBuildReport Report;
		const double Start = FPlatformTime::Seconds();
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data(BuildBody(Reference, Canonical, Body, Report, Error));
		const double Seconds = FPlatformTime::Seconds() - Start;
		AddInfo(FString::Printf(TEXT("%s built in %.2f s: %s"), *Name, Seconds, *Report.ToString()));
		if (!TestTrue(FString::Printf(TEXT("%s builds (%s)"), *Name, *Error.ToString()), Data.IsValid()))
		{
			continue;
		}
		if (!AppendCsvRow(TEXT("surface_data_bodies.csv"), CsvHeader, FString::Printf(TEXT("%s,%d,%s,%s,%.6g,%d,%d,%d,%d,%.6g,%.6g,%.2f"), *Name, Report.TransferTriangles,
			*Report.MappingRevision, *Report.LayoutRevision, Report.MaxCoverageAreaError, Report.ReferenceSourceOverlapCount, Report.BodySourceOverlapCount,
			Report.TargetOverlaps, Report.AmbiguousRegions, Report.MaxRenderPositionError, Report.MaxRenderUVError, Seconds)))
		{
			AddError(TEXT("Could not write surface_data_bodies.csv."));
			return false;
		}

		// Shared layout, own mapping, data shape.
		TestFalse(Name + TEXT(" uses the overlay path"), Report.bCanonical);
		TestEqual(Name + TEXT(" shares the canonical LayoutRevision"), Data->LayoutRevision, CanonicalData->LayoutRevision);
		TestEqual(Name + TEXT(" MappingRevision == Revision"), Data->MappingRevision, Data->Revision);
		TestNotEqual(Name + TEXT(" has its own MappingRevision"), Data->MappingRevision, CanonicalData->MappingRevision);
		TestEqual(Name + TEXT(" layout id"), Data->LayoutId, FCharacterTattooBuilderSurfaceDataBuilder::FortBodyLayoutId);
		TestEqual(Name + TEXT(" BodyId"), Data->BodyId, FName(Body.BodyId));
		TestEqual(Name + TEXT(" transfer corners"), Data->TransferSourceUVs.Num(), Report.TransferTriangles * 3);
		TestEqual(Name + TEXT(" source and target corners match"), Data->TransferTargetUVs.Num(), Data->TransferSourceUVs.Num());
		TestTrue(Name + TEXT(" guide edges and authoring triangles are the canonical ones"),
			Data->GuideEdges == CanonicalData->GuideEdges && Data->AuthoringTriangleUVs == CanonicalData->AuthoringTriangleUVs);
		TestTrue(FString::Printf(TEXT("%s coverage error %g <= %g"), *Name, Report.MaxCoverageAreaError, MaxCoverageAreaError), Report.MaxCoverageAreaError <= MaxCoverageAreaError);
		TestTrue(FString::Printf(TEXT("%s render match within .002 cm / .001 (%g, %g)"), *Name, Report.MaxRenderPositionError, Report.MaxRenderUVError),
			Report.MaxRenderPositionError <= .002 && Report.MaxRenderUVError <= .001);
		TestTrue(FString::Printf(TEXT("%s transfer < %.0f s (%.2f s)"), *Name, MaxTransferSeconds, Report.TransferSeconds), Report.TransferSeconds < MaxTransferSeconds);

		// Compare against the recorded values for the same mesh data.
		const FBodyReference* Expected = Algo::FindByPredicate(BodyReferences, [&Name](const FBodyReference& InReference)
			{
				return Name == InReference.BodyId;
			});
		if (TestNotNull(Name + TEXT(" has reference constants"), Expected))
		{
			TestEqual(Name + TEXT(" transfer triangles == Python reference"), Report.TransferTriangles, Expected->TransferTriangles);
			TestEqual(Name + TEXT(" mapping_revision == Python reference"), Report.MappingRevision, FString(Expected->MappingRevision));
			TestEqual(Name + TEXT(" reference source overlaps == Python reference"), Report.ReferenceSourceOverlapCount, Expected->ReferenceSourceOverlaps);
			TestEqual(Name + TEXT(" body source overlaps == Python reference"), Report.BodySourceOverlapCount, Expected->BodySourceOverlaps);
			TestEqual(Name + TEXT(" target overlaps == Python reference"), Report.TargetOverlaps, Expected->TargetOverlaps);
			TestEqual(Name + TEXT(" ambiguous regions == Python reference"), Report.AmbiguousRegions, Expected->AmbiguousRegions);
		}

		// The saved data is the same build.
		if (const UCharacterTattooBuilderSurfaceData* Saved = FindSavedSurfaceData(TEXT("Body"), FName(*Name)))
		{
			TestEqual(Name + TEXT(": the saved data is up to date (same MappingRevision)"), Saved->MappingRevision, Data->MappingRevision);
		}
		else
		{
			AddInfo(FString::Printf(TEXT("Skipping body-overlay coverage because the saved %s body surface data is not mounted."), *Name));
			return true;
		}

		// Determinism.
		FCharacterTattooBuilderSurfaceDataBuildReport AgainReport;
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Again(BuildBody(Reference, Canonical, Body, AgainReport, Error));
		if (TestTrue(Name + TEXT(" builds again"), Again.IsValid()))
		{
			TestEqual(Name + TEXT(" revision is stable"), Again->Revision, Data->Revision);
			TestTrue(Name + TEXT(" arrays are stable"), Again->TransferSourceUVs == Data->TransferSourceUVs && Again->TransferTargetUVs == Data->TransferTargetUVs
				&& Again->AmbiguousTargetRegions == Data->AmbiguousTargetRegions);
		}
	}
	return true;
}

/**
 * body_validation.gpu_<body> on all 4 bodies through the tool API (the body golden values), in-memory builds (the saved assets are
 * built separately), on the CPU and the GPU backend. Writes Saved/TattooBuilder/Benchmarks/uvtransfer_perbody.csv.
 * NonNullRHI: both backends write render targets that are read back; -nullrhi runs skip the test.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUVTransferPerBodyTest, "CharacterCreationTools.TattooBuilder.UVTransfer.PerBody",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUVTransferPerBodyTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo;
	using namespace UE::CharacterEditToolsEditor::Tattoo::SurfaceDataTests;

	const UStaticMesh* Reference = LoadObject<UStaticMesh>(nullptr, ReferencePath);
	const USkeletalMesh* Canonical = LoadObject<USkeletalMesh>(nullptr, BodyPath);
	const UCharacterTattooBuilderConfig* FortConfig = LoadObject<UCharacterTattooBuilderConfig>(nullptr, FortConfigPath);
	if (!Reference || !Canonical || !FortConfig)
	{
		AddInfo(FString::Printf(TEXT("Skipping per-body golden coverage because %s, %s or %s is not mounted."), ReferencePath, BodyPath, FortConfigPath));
		return true;
	}
	for (const FBodyEntry& Body : Bodies)
	{
		if (!LoadObject<USkeletalMesh>(nullptr, Body.MeshPath))
		{
			AddInfo(FString::Printf(TEXT("Skipping per-body golden coverage because %s is not mounted."), Body.MeshPath));
			return true;
		}
	}
	if (!TestTrue(TEXT("A renderer is available (the test is NonNullRHI)"), FApp::CanEverRender()))
	{
		return false;
	}

	for (const FBodyEntry& Body : Bodies)
	{
		FCharacterTattooBuilderSurfaceDataBuildReport Report;
		FText Error;
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data(BuildBody(Reference, Canonical, Body, Report, Error));
		if (!TestTrue(FString::Printf(TEXT("%s builds (%s)"), Body.BodyId, *Error.ToString()), Data.IsValid()))
		{
			continue;
		}
		for (const ECharacterTattooBuilderBackend Backend : { ECharacterTattooBuilderBackend::CPU, ECharacterTattooBuilderBackend::GPU })
		{
			const double Start = FPlatformTime::Seconds();
			const double MaxError = RunBodyGolden(*this, FortConfig, Body.BodyId, Data.Get(), /*bInInjectSurfaceData*/ true, Backend);
			if (!AppendCsvRow(TEXT("uvtransfer_perbody.csv"), TEXT("body,backend,resolution,transfer_triangles,mapping_revision,max_error,seconds"),
				FString::Printf(TEXT("%s,%s,1024,%d,%s,%.6f,%.2f"), Body.BodyId, *UEnum::GetValueAsString(Backend), Report.TransferTriangles, *Report.MappingRevision, MaxError, FPlatformTime::Seconds() - Start)))
			{
				AddError(TEXT("Could not write uvtransfer_perbody.csv."));
				return false;
			}
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
