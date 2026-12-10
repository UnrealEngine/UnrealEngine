// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "HAL/IConsoleManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "LocalVertexFactory.h"
#include "MaterialShaderType.h"
#include "Materials/MaterialBuildData.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionQualitySwitch.h"
#include "Materials/MaterialOnDemandShaders.h"
#include "Misc/ScopeExit.h"
#include "RHIStrings.h"
#include "RenderingThread.h"
#include "Serialization/ArchiveSavePackageData.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Shader.h"
#include "ShaderCompiler.h"
#include "ShaderCompilerCore.h"
#include "ShaderCompilerJobTypes.h"
#include "UObject/ArchiveCookContext.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UnrealEngine.h"

namespace MaterialCookedEditorOnDemandShadersTests
{
	static constexpr EMaterialQualityLevel::Type TestQualityLevel = EMaterialQualityLevel::High;

	static FShaderHash MakeTestHash(uint64 Value)
	{
		FShaderHash Hash;
		Hash.Hash = Value;
		return Hash;
	}

	/** Stands for another shader map's resource, which holds the code of the shaders imported from it. */
	class FTestShaderMapResource final : public FShaderMapResource
	{
	public:
		explicit FTestShaderMapResource(int32 NumShaders)
			: FShaderMapResource(GMaxRHIShaderPlatform, NumShaders)
		{
		}

		virtual FShaderHash GetShaderHash(int32 ShaderIndex) override
		{
			return MakeTestHash(1000 + ShaderIndex);
		}

		virtual uint32 GetSizeBytes() const override
		{
			return 0;
		}

		virtual uint32 GetShaderSizeBytes(int32 ShaderIndex) const override
		{
			return 0;
		}

	protected:
		virtual FRHIShader* CreateRHIShaderOrCrash(int32 ShaderIndex, bool bRequired) override
		{
			return nullptr;
		}
	};

	/** Adds code for a made-up shader the way a finished compile job does. */
	static void AddCompiledShader(FShaderMapResourceCode& Code, const FShaderType& ShaderType, const FShaderHash& Hash)
	{
		FShaderCompilerOutput Output;
		Output.Target = FShaderTarget(SF_Pixel, GMaxRHIShaderPlatform);
		Output.ShaderCode.GetWriteAccess().Append({ 1, 2, 3, 4 });
		Output.ShaderCode.FinalizeShaderCode();
		Output.OutputHash = Hash;
		Code.AddShaderCompilerOutput(Output, FShaderCompileJobKey(&ShaderType, GMaxRHIShaderPlatform));
	}

	/** A target without editor-only data that cooks the running shader platform, like the client cooks that a cooked editor loads. */
	static const ITargetPlatform* FindClientTargetPlatform()
	{
		ITargetPlatformManagerModule& TargetPlatformManager = GetTargetPlatformManagerRef();
		const FName ShaderFormat = LegacyShaderPlatformToShaderFormat(GMaxRHIShaderPlatform);
		const FString IniPlatformName = FPlatformProperties::IniPlatformName();
		for (const FString& PlatformName : { IniPlatformName + TEXT("Client"), IniPlatformName })
		{
			const ITargetPlatform* TargetPlatform = TargetPlatformManager.FindTargetPlatform(PlatformName);
			if (TargetPlatform && !TargetPlatform->HasEditorOnlyData())
			{
				TArray<FName> ShaderFormats;
				TargetPlatform->GetAllTargetedShaderFormats(ShaderFormats);
				if (ShaderFormats.Contains(ShaderFormat))
				{
					return TargetPlatform;
				}
			}
		}
		return nullptr;
	}

	/** BaseColor = a constant, on a transient material. */
	static TStrongObjectPtr<UMaterial> CreateTestMaterial()
	{
		TStrongObjectPtr<UMaterial> Material(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
		UMaterialExpressionConstant3Vector* Constant = NewObject<UMaterialExpressionConstant3Vector>(Material.Get());
		Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Constant);
		Constant->Material = Material.Get();
		Constant->Constant = FLinearColor(0.2f, 0.4f, 0.6f);
		Material->GetEditorOnlyData()->BaseColor.Connect(0, Constant);
		Material->UpdateCachedExpressionData();
		return Material;
	}

	static FMaterialResource* CreateResource(UMaterial& Material, EMaterialQualityLevel::Type QualityLevel = TestQualityLevel)
	{
		FMaterialResource* Resource = new FMaterialResource();
		Resource->SetMaterial(&Material, nullptr, GMaxRHIShaderPlatform, QualityLevel);
		return Resource;
	}

	/** Deletes a resource once the rendering thread no longer uses it. */
	static void DestroyResource(FMaterialResource*& Resource)
	{
		if (Resource)
		{
			FlushRenderingCommands();
			FMaterial::DeferredDelete(Resource);
			FlushRenderingCommands();
			Resource = nullptr;
		}
	}

	/** A shader map saved the way a cook writes it into a material package: compiled for the target, with its code inline. */
	struct FCookedShaderMap
	{
		TArray<uint8> Bytes;
		FCustomVersionContainer CustomVersions;
		FPackageFileVersion UEVersion;
		int32 LicenseeUEVersion = 0;
	};

	/**
	 * Compiles the material for TargetPlatform and saves its shader map the way a cook does. The permutations it holds follow this process's
	 * permutation flags, so an editor using the shader job cache also compiles the ODSC-only ones that a cook commandlet leaves out.
	 */
	static bool CookShaderMap(FAutomationTestBase& Test, UMaterial& Material, const ITargetPlatform& TargetPlatform, FCookedShaderMap& OutCooked,
		EMaterialQualityLevel::Type QualityLevel = TestQualityLevel)
	{
		FMaterialResource* CookResource = CreateResource(Material, QualityLevel);
		ON_SCOPE_EXIT
		{
			DestroyResource(CookResource);
		};

		CookResource->CacheShaders(EMaterialShaderPrecompileMode::Default, &TargetPlatform);
		CookResource->FinishCompilation();
		FMaterialShaderMap* ShaderMap = CookResource->GetGameThreadShaderMap();
		if (!ShaderMap || !CookResource->IsGameThreadShaderMapComplete())
		{
			const TArray<FString>& CompileErrors = CookResource->GetCompileErrors();
			Test.AddError(FString::Printf(TEXT("The material doesn't compile for %s (%s), %s: %s"),
				*TargetPlatform.PlatformName(),
				*LexToString(GMaxRHIShaderPlatform),
				ShaderMap ? TEXT("its shader map is incomplete") : TEXT("no shader map"),
				CompileErrors.IsEmpty() ? TEXT("no compile errors") : *FString::Join(CompileErrors, TEXT("; "))));
			return false;
		}
		// A cook, which uses the material map DDC, marks a complete map compiled successfully (ProcessCompiledShaderMaps), which saving it
		// requires. An editor using the shader job cache doesn't.
		ShaderMap->SetCompiledSuccessfully(true);

		UPackage* Package = GetTransientPackage();
		FObjectSaveContextData SaveContextData(Package, &TargetPlatform, TEXT(""), SAVE_None);
		FObjectSavePackageSerializeContext SerializeContext(SaveContextData);
		FArchiveCookContext CookContext(Package, UE::Cook::ECookType::ByTheBook, UE::Cook::ECookingDLC::No, &TargetPlatform, nullptr);
		FArchiveSavePackageData SavePackageData(SerializeContext, &TargetPlatform, &CookContext);

		FMemoryWriter Writer(OutCooked.Bytes, /*bIsPersistent*/ true);
		Writer.SetSavePackageData(&SavePackageData);
		CookResource->SerializeInlineShaderMap(Writer);
		OutCooked.CustomVersions = Writer.GetCustomVersions();
		OutCooked.UEVersion = Writer.UEVer();
		OutCooked.LicenseeUEVersion = Writer.LicenseeUEVer();
		return !OutCooked.Bytes.IsEmpty();
	}

	/** Loads a shader map saved by CookShaderMap into a resource, the way a cooked editor loads a cooked material. */
	static bool LoadCookedShaderMap(FMaterialResource& Resource, const FCookedShaderMap& Cooked)
	{
		FMemoryReader Reader(Cooked.Bytes, /*bIsPersistent*/ true);
		Reader.SetCustomVersions(Cooked.CustomVersions);
		Reader.SetUEVer(Cooked.UEVersion);
		Reader.SetLicenseeUEVer(Cooked.LicenseeUEVersion);
		TRefCountPtr<FMaterialShaderMap> PreviousShaderMap = Resource.GetGameThreadShaderMap();
		Resource.SerializeInlineShaderMap(Reader);

		FMaterialShaderMap* ShaderMap = Resource.GetGameThreadShaderMap();
		if (!ShaderMap || ShaderMap == PreviousShaderMap)
		{
			return false;
		}
		Resource.SetInlineShaderMap(ShaderMap);
		return true;
	}

	/** Loads a shader map saved by CookShaderMap into a new resource. */
	static FMaterialResource* LoadCookedResource(FAutomationTestBase& Test, UMaterial& Material, const FCookedShaderMap& Cooked)
	{
		FMaterialResource* Resource = CreateResource(Material);
		if (LoadCookedShaderMap(*Resource, Cooked))
		{
			return Resource;
		}

		Test.AddError(TEXT("The cooked shader map doesn't load."));
		DestroyResource(Resource);
		return nullptr;
	}

	/** A shader map's shaders by type, vertex factory, pipeline and permutation, which unlike FShaderId don't depend on the map's id. */
	static TMap<FString, const FShader*> GetShadersByKey(const FMaterialShaderMap& ShaderMap)
	{
		TMap<FShaderId, TShaderRef<FShader>> ShaderList;
		ShaderMap.GetShaderList(ShaderList);

		TMap<FString, const FShader*> Shaders;
		for (const TPair<FShaderId, TShaderRef<FShader>>& Entry : ShaderList)
		{
			const FShaderId& Id = Entry.Key;
			Shaders.Add(FString::Printf(TEXT("%s/%s/%llx/%d"), Id.Type->GetName(), Id.VFType ? Id.VFType->GetName() : TEXT("-"),
				Id.ShaderPipelineName.GetHash(), Id.PermutationId), Entry.Value.GetShader());
		}
		return Shaders;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookedEditorOnDemandShadersImportedShaderCodeTest,
	"System.Engine.Materials.CookedEditorOnDemandShaders.ImportedShaderCode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCookedEditorOnDemandShadersImportedShaderCodeTest::RunTest(const FString& Parameters)
{
	using namespace MaterialCookedEditorOnDemandShadersTests;

	const TArray<FShaderType*>& ShaderTypes = FShaderType::GetSortedTypes(FShaderType::EShaderTypeForDynamicCast::Global);
	UTEST_FALSE(TEXT("A global shader type is registered"), ShaderTypes.IsEmpty());
	const FShaderType& ShaderType = *ShaderTypes[0];

	const FShaderHash CompiledA = MakeTestHash(1);
	const FShaderHash ImportedB = MakeTestHash(2);
	const FShaderHash CompiledC = MakeTestHash(3);
	const FShaderHash ImportedD = MakeTestHash(4);

	const TRefCountPtr<FTestShaderMapResource> Source = new FTestShaderMapResource(4);
	const TRefCountPtr<FShaderMapResourceCode> Code = new FShaderMapResourceCode();

	AddCompiledShader(*Code, ShaderType, CompiledA);
	UTEST_TRUE(TEXT("Code without imported shaders has no import entries"), Code->ImportedShaders.IsEmpty());

	Code->AddImportedShader(ImportedB, *Source, 2);
	UTEST_EQUAL(TEXT("Importing adds a shader"), Code->ShaderHashes.Num(), 2);
	UTEST_EQUAL(TEXT("The import entries are parallel to the shaders"), Code->ImportedShaders.Num(), 2);
	UTEST_FALSE(TEXT("The compiled shader isn't imported"), Code->IsImportedShader(0));
	UTEST_TRUE(TEXT("The imported shader is imported"), Code->IsImportedShader(1));
	UTEST_EQUAL(TEXT("The imported shader keeps its index in the source resource"), Code->ImportedShaders[1].ShaderIndex, 2);
	UTEST_TRUE(TEXT("The imported shader has no code here"), Code->ShaderCodeResources[1].GetCodeBuffer().IsNull());
	UTEST_EQUAL(TEXT("The import holds a reference to the source resource"), Source->GetNumRefs(), 2);

	Code->AddImportedShader(ImportedB, *Source, 3);
	Code->AddImportedShader(CompiledA, *Source, 3);
	UTEST_EQUAL(TEXT("Importing a hash that is already here does nothing"), Code->ShaderHashes.Num(), 2);
	UTEST_FALSE(TEXT("Importing the hash of a compiled shader doesn't make it imported"), Code->IsImportedShader(0));
	UTEST_EQUAL(TEXT("Importing a hash that is already here takes no reference"), Source->GetNumRefs(), 2);

	AddCompiledShader(*Code, ShaderType, CompiledC);
	Code->AddImportedShader(ImportedD, *Source, 0);
	UTEST_EQUAL(TEXT("Shaders added after an import get import entries too"), Code->ImportedShaders.Num(), 4);
	UTEST_FALSE(TEXT("A compiled shader added after an import isn't imported"), Code->IsImportedShader(2));
	UTEST_TRUE(TEXT("A later imported shader is imported"), Code->IsImportedShader(3));

	{
		const TRefCountPtr<FShaderMapResourceCode> Copy = new FShaderMapResourceCode(*Code);
		UTEST_EQUAL(TEXT("A copy has the import entries"), Copy->ImportedShaders.Num(), 4);
		UTEST_TRUE(TEXT("A copy keeps which shaders are imported"),
			!Copy->IsImportedShader(0) && Copy->IsImportedShader(1) && !Copy->IsImportedShader(2) && Copy->IsImportedShader(3));
		UTEST_EQUAL(TEXT("A copy holds its own references to the source resource"), Source->GetNumRefs(), 5);
	}
	UTEST_EQUAL(TEXT("Releasing the copy releases its references"), Source->GetNumRefs(), 3);

	Code->RemoveShader(ImportedB);
	UTEST_EQUAL(TEXT("Removing a shader removes its import entry"), Code->ImportedShaders.Num(), 3);
	UTEST_TRUE(TEXT("The remaining import entries still match their shaders"),
		!Code->IsImportedShader(0) && !Code->IsImportedShader(1) && Code->IsImportedShader(2));
	UTEST_EQUAL(TEXT("Removing an imported shader releases its reference"), Source->GetNumRefs(), 2);

	// Finalizing sorts the shaders in the order their resource indices were assigned.
	Code->AssignShaderResourceIndex(ImportedD);
	Code->AssignShaderResourceIndex(CompiledC);
	Code->AssignShaderResourceIndex(CompiledA);
	Code->Finalize();
	UTEST_TRUE(TEXT("Finalizing sorts the shaders"), Code->ShaderHashes[0] == ImportedD && Code->ShaderHashes[1] == CompiledC && Code->ShaderHashes[2] == CompiledA);
	UTEST_TRUE(TEXT("Finalizing sorts the import entries with the shaders"), Code->IsImportedShader(0) && !Code->IsImportedShader(1) && !Code->IsImportedShader(2));
	UTEST_EQUAL(TEXT("A sorted import entry keeps its index in the source resource"), Code->ImportedShaders[0].ShaderIndex, 0);
	UTEST_TRUE(TEXT("Finalizing sorts the code with the shaders"),
		Code->ShaderCodeResources[0].GetCodeBuffer().IsNull() && !Code->ShaderCodeResources[1].GetCodeBuffer().IsNull());

	Code->Empty();
	UTEST_TRUE(TEXT("Emptying removes the import entries"), Code->ImportedShaders.IsEmpty());
	UTEST_EQUAL(TEXT("Emptying releases the references to the source resource"), Source->GetNumRefs(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookedEditorOnDemandShadersEquivalentFinishedShaderMapTest,
	"System.Engine.Materials.CookedEditorOnDemandShaders.EquivalentFinishedShaderMap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCookedEditorOnDemandShadersEquivalentFinishedShaderMapTest::RunTest(const FString& Parameters)
{
	using namespace MaterialCookedEditorOnDemandShadersTests;

	if (!AllowShaderCompiling())
	{
		AddInfo(TEXT("Skipped: shader compiling is disabled."));
		return true;
	}
	const ITargetPlatform* TargetPlatform = FindClientTargetPlatform();
	if (!TargetPlatform)
	{
		AddInfo(TEXT("Skipped: no target platform without editor-only data cooks the running shader platform."));
		return true;
	}

	const TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();

	FMaterialShaderMapId EditorId;
	{
		FMaterialResource Probe;
		Probe.SetMaterial(Material.Get(), nullptr, GMaxRHIShaderPlatform, TestQualityLevel);
		Probe.BuildShaderMapId(EditorId, nullptr);
	}
	UTEST_FALSE(TEXT("No shader map has the material's editor id yet"), FMaterialShaderMap::FindId(EditorId, GMaxRHIShaderPlatform).IsValid());

	FCookedShaderMap CookedShaderMap;
	UTEST_TRUE(TEXT("The material is cooked for the client target"), CookShaderMap(*this, *Material, *TargetPlatform, CookedShaderMap));

	FMaterialResource* FinishedResource = CreateResource(*Material);
	FMaterialResource* CookedResource = nullptr;
	ON_SCOPE_EXIT
	{
		DestroyResource(CookedResource);
		DestroyResource(FinishedResource);
	};

	// Another resource with the same id has a finished map registered for that id. That happens to maps loaded from the material map DDC,
	// which registers them (r.ShaderCompiler.JobCacheDDC=0), and to synchronous compiles; a map compiled in the background is no longer
	// registered once it's done. This editor uses the shader job cache, so the test compiles the map and registers it as the DDC would.
	FinishedResource->CacheShaders(EMaterialShaderPrecompileMode::Default);
	FinishedResource->FinishCompilation();
	FMaterialShaderMap* FinishedShaderMap = FinishedResource->GetGameThreadShaderMap();
	UTEST_TRUE(TEXT("The other resource's map is complete"), FinishedResource->IsGameThreadShaderMapComplete());
	UTEST_TRUE(TEXT("The other resource's map has the editor id"), FinishedShaderMap->GetShaderMapId() == EditorId);
	FinishedShaderMap->Register(GMaxRHIShaderPlatform);
	const TRefCountPtr<FMaterialShaderMap> RegisteredShaderMap = FMaterialShaderMap::FindId(EditorId, GMaxRHIShaderPlatform);
	UTEST_TRUE(TEXT("The finished map is registered for the editor id"), RegisteredShaderMap.GetReference() == FinishedShaderMap);
	UTEST_EQUAL(TEXT("The finished map isn't compiling"), RegisteredShaderMap->GetCompilingId(), 0u);

	CookedResource = LoadCookedResource(*this, *Material, CookedShaderMap);
	UTEST_NOT_NULL(TEXT("The cooked shader map loads"), CookedResource);
	UTEST_TRUE(TEXT("The loaded shader map has a cooked id"), CookedResource->GetGameThreadShaderMap()->GetShaderMapId().IsCookedId());

	FString FailureReason;
	const bool bMadeCompilable = CookedResource->TryMakeCookedShaderMapCompilable(FailureReason);
	UTEST_TRUE(FString::Printf(TEXT("The cooked shader map is made compilable when a finished map has the same id (%s)"), *FailureReason), bMadeCompilable);
	UTEST_FALSE(TEXT("The resource no longer has a cooked shader map"), CookedResource->GetGameThreadShaderMap()->GetShaderMapId().IsCookedId());
	UTEST_TRUE(TEXT("The resource uses the shader map with the editor id"), CookedResource->GetGameThreadShaderMap()->GetShaderMapId() == EditorId);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookedEditorOnDemandShadersEquivalentCompilingShaderMapTest,
	"System.Engine.Materials.CookedEditorOnDemandShaders.EquivalentCompilingShaderMap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCookedEditorOnDemandShadersEquivalentCompilingShaderMapTest::RunTest(const FString& Parameters)
{
	using namespace MaterialCookedEditorOnDemandShadersTests;

	if (!AllowShaderCompiling())
	{
		AddInfo(TEXT("Skipped: shader compiling is disabled."));
		return true;
	}
	const ITargetPlatform* TargetPlatform = FindClientTargetPlatform();
	if (!TargetPlatform)
	{
		AddInfo(TEXT("Skipped: no target platform without editor-only data cooks the running shader platform."));
		return true;
	}

	const TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();

	FMaterialShaderMapId EditorId;
	{
		FMaterialResource Probe;
		Probe.SetMaterial(Material.Get(), nullptr, GMaxRHIShaderPlatform, TestQualityLevel);
		Probe.BuildShaderMapId(EditorId, nullptr);
	}
	UTEST_FALSE(TEXT("No shader map has the material's editor id yet"), FMaterialShaderMap::FindId(EditorId, GMaxRHIShaderPlatform).IsValid());

	FCookedShaderMap CookedShaderMap;
	UTEST_TRUE(TEXT("The material is cooked for the client target"), CookShaderMap(*this, *Material, *TargetPlatform, CookedShaderMap));

	FMaterialResource* CompilingResource = CreateResource(*Material);
	FMaterialResource* CookedResource = nullptr;
	ON_SCOPE_EXIT
	{
		DestroyResource(CookedResource);
		DestroyResource(CompilingResource);
	};

	// An uncooked resource with the same id compiles all its shaders in the background. The test doesn't tick, so none of the results is
	// processed yet: its map still lacks the shaders that jobs in flight are about to deliver, which the cooked map has too.
	CompilingResource->CacheShaders(EMaterialShaderPrecompileMode::Default);
	const TRefCountPtr<FMaterialShaderMap> CompilingShaderMap = FMaterialShaderMap::FindId(EditorId, GMaxRHIShaderPlatform);
	UTEST_TRUE(TEXT("The uncooked resource's map has the editor id"), CompilingShaderMap.IsValid());
	UTEST_TRUE(TEXT("The uncooked resource's map has jobs in flight"),
		CompilingShaderMap->GetCompilingId() != 0u && GShaderCompilingManager->IsCompilingShaderMap(CompilingShaderMap->GetCompilingId()));

	CookedResource = LoadCookedResource(*this, *Material, CookedShaderMap);
	UTEST_NOT_NULL(TEXT("The cooked shader map loads"), CookedResource);

	FString FailureReason;
	const bool bMadeCompilable = CookedResource->TryMakeCookedShaderMapCompilable(FailureReason);
	UTEST_TRUE(FString::Printf(TEXT("The cooked shader map is made compilable when an equivalent map is compiling (%s)"), *FailureReason), bMadeCompilable);
	UTEST_FALSE(TEXT("The resource no longer has a cooked shader map"), CookedResource->GetGameThreadShaderMap()->GetShaderMapId().IsCookedId());
	UTEST_TRUE(TEXT("The resource uses the compiling map"), CookedResource->GetGameThreadShaderMap()->GetShaderMapId() == EditorId);
	UTEST_TRUE(TEXT("No cooked shader is imported into the compiling map"), CompilingShaderMap->GetResourceCode()->ImportedShaders.IsEmpty());

	// The results of the jobs in flight are added to the map, which finalizes them.
	CompilingResource->FinishCompilation();
	CookedResource->FinishCompilation();
	UTEST_TRUE(TEXT("The resource's map is complete once the jobs are done"), CookedResource->IsGameThreadShaderMapComplete());
	UTEST_TRUE(TEXT("The finalized map has no imported shader"), CookedResource->GetGameThreadShaderMap()->GetResourceCode()->ImportedShaders.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookedEditorOnDemandShadersImportCookedShadersTest,
	"System.Engine.Materials.CookedEditorOnDemandShaders.ImportCookedShaders",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCookedEditorOnDemandShadersImportCookedShadersTest::RunTest(const FString& Parameters)
{
	using namespace MaterialCookedEditorOnDemandShadersTests;

	if (!AllowShaderCompiling())
	{
		AddInfo(TEXT("Skipped: shader compiling is disabled."));
		return true;
	}
	const ITargetPlatform* TargetPlatform = FindClientTargetPlatform();
	if (!TargetPlatform)
	{
		AddInfo(TEXT("Skipped: no target platform without editor-only data cooks the running shader platform."));
		return true;
	}

	const TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();

	FMaterialShaderMapId EditorId;
	{
		FMaterialResource Probe;
		Probe.SetMaterial(Material.Get(), nullptr, GMaxRHIShaderPlatform, TestQualityLevel);
		Probe.BuildShaderMapId(EditorId, nullptr);
	}
	UTEST_FALSE(TEXT("No shader map has the material's editor id yet"), FMaterialShaderMap::FindId(EditorId, GMaxRHIShaderPlatform).IsValid());

	FCookedShaderMap CookedShaderMap;
	UTEST_TRUE(TEXT("The material is cooked for the client target"), CookShaderMap(*this, *Material, *TargetPlatform, CookedShaderMap));

	FMaterialResource* CookedResource = LoadCookedResource(*this, *Material, CookedShaderMap);
	ON_SCOPE_EXIT
	{
		DestroyResource(CookedResource);
	};
	UTEST_NOT_NULL(TEXT("The cooked shader map loads"), CookedResource);

	const TRefCountPtr<FMaterialShaderMap> CookedShaderMapObject = CookedResource->GetGameThreadShaderMap();
	FShaderMapResource* CookedShaderMapResource = CookedShaderMapObject->GetResource();
	const TMap<FString, const FShader*> CookedShaders = GetShadersByKey(*CookedShaderMapObject);
	UTEST_FALSE(TEXT("The cooked shader map has shaders"), CookedShaders.IsEmpty());
	UTEST_NOT_NULL(TEXT("The cooked shader map has a resource"), CookedShaderMapResource);

	FString FailureReason;
	const bool bMadeCompilable = CookedResource->TryMakeCookedShaderMapCompilable(FailureReason);
	UTEST_TRUE(FString::Printf(TEXT("The cooked shader map is made compilable (%s)"), *FailureReason), bMadeCompilable);

	FMaterialShaderMap* ShaderMap = CookedResource->GetGameThreadShaderMap();
	UTEST_FALSE(TEXT("The resource no longer has a cooked shader map"), ShaderMap->GetShaderMapId().IsCookedId());
	UTEST_TRUE(TEXT("The resource's shader map has the editor id"), ShaderMap->GetShaderMapId() == EditorId);
	const TRefCountPtr<FMaterialShaderMap> RegisteredShaderMap = FMaterialShaderMap::FindId(EditorId, GMaxRHIShaderPlatform);
	UTEST_TRUE(TEXT("The new map is compiling, for the shaders the cooked map lacks"), RegisteredShaderMap.IsValid() && RegisteredShaderMap->GetCompilingId() != 0u);

	// The new map started empty, so it has exactly the cooked map's shaders, each imported: its code is in the cooked resource.
	const TMap<FString, const FShader*> Shaders = GetShadersByKey(*ShaderMap);
	UTEST_EQUAL(TEXT("The new map has as many shaders as the cooked map"), Shaders.Num(), CookedShaders.Num());

	const FShaderMapResourceCode* Code = ShaderMap->GetResourceCode();
	for (const TPair<FString, const FShader*>& CookedShader : CookedShaders)
	{
		const FShader* const* Shader = Shaders.Find(CookedShader.Key);
		UTEST_NOT_NULL(FString::Printf(TEXT("The new map has %s"), *CookedShader.Key), Shader);

		const int32 CookedIndex = CookedShader.Value->GetResourceIndex();
		const int32 Index = (*Shader)->GetResourceIndex();
		UTEST_TRUE(FString::Printf(TEXT("%s is imported"), *CookedShader.Key), Code->IsImportedShader(Index));
		UTEST_TRUE(FString::Printf(TEXT("%s's code is the cooked shader's"), *CookedShader.Key),
			Code->ImportedShaders[Index].Resource.GetReference() == CookedShaderMapResource && Code->ImportedShaders[Index].ShaderIndex == CookedIndex);
		UTEST_TRUE(FString::Printf(TEXT("%s has the cooked shader's hash"), *CookedShader.Key), Code->ShaderHashes[Index] == CookedShaderMapResource->GetShaderHash(CookedIndex));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookedEditorOnDemandShadersImportSharedPipelineTest,
	"System.Engine.Materials.CookedEditorOnDemandShaders.ImportSharedPipeline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCookedEditorOnDemandShadersImportSharedPipelineTest::RunTest(const FString& Parameters)
{
	using namespace MaterialCookedEditorOnDemandShadersTests;

	if (!AllowShaderCompiling())
	{
		AddInfo(TEXT("Skipped: shader compiling is disabled."));
		return true;
	}
	const ITargetPlatform* TargetPlatform = FindClientTargetPlatform();
	if (!TargetPlatform)
	{
		AddInfo(TEXT("Skipped: no target platform without editor-only data cooks the running shader platform."));
		return true;
	}

	const TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();

	FMaterialShaderMapId EditorId;
	{
		FMaterialResource Probe;
		Probe.SetMaterial(Material.Get(), nullptr, GMaxRHIShaderPlatform, TestQualityLevel);
		Probe.BuildShaderMapId(EditorId, nullptr);
	}

	FCookedShaderMap CookedShaderMap;
	UTEST_TRUE(TEXT("The material is cooked for the client target"), CookShaderMap(*this, *Material, *TargetPlatform, CookedShaderMap));

	FMaterialResource* CookedResource = LoadCookedResource(*this, *Material, CookedShaderMap);
	FMaterialResource* CompilingResource = CreateResource(*Material);
	ON_SCOPE_EXIT
	{
		DestroyResource(CompilingResource);
		DestroyResource(CookedResource);
	};
	UTEST_NOT_NULL(TEXT("The cooked shader map loads"), CookedResource);
	const FMaterialShaderMap* CookedShaderMapObject = CookedResource->GetGameThreadShaderMap();

	// A standalone vertex shader of the cooked map, which the shared pipeline below has as its stage.
	const FVertexFactoryType* VertexFactoryType = &FLocalVertexFactory::StaticType;
	TMap<FShaderId, TShaderRef<FShader>> CookedShaderList;
	CookedShaderMapObject->GetShaderList(CookedShaderList);
	const FShaderType* StageType = nullptr;
	int32 StagePermutationId = 0;
	for (const TPair<FShaderId, TShaderRef<FShader>>& Entry : CookedShaderList)
	{
		if (Entry.Key.VFType == VertexFactoryType && Entry.Key.ShaderPipelineName == FHashedName() && Entry.Key.Type->GetFrequency() == SF_Vertex)
		{
			StageType = Entry.Key.Type;
			StagePermutationId = Entry.Key.PermutationId;
			break;
		}
	}
	UTEST_NOT_NULL(TEXT("The cooked shader map has a standalone vertex shader"), StageType);

	// Shared pipelines are compiled for platforms without shader pipeline support, which this one has, so the source map is made: a compiling
	// map that imports the cooked shaders gets a pipeline whose stage is one of its standalone shaders, as in compiled maps, and is frozen
	// like a loaded map.
	CompilingResource->CacheShaders(EMaterialShaderPrecompileMode::None);
	const TRefCountPtr<FMaterialShaderMap> CompilingShaderMap = FMaterialShaderMap::FindId(EditorId, GMaxRHIShaderPlatform);
	UTEST_TRUE(TEXT("The material has a compiling map"), CompilingShaderMap.IsValid() && CompilingShaderMap->GetCompilingId() != 0u);
	CompilingShaderMap->ImportShaders(*CookedShaderMapObject);
	FMeshMaterialShaderMap* CompilingMeshShaders = CompilingShaderMap->AcquireMeshShaderMap(VertexFactoryType);
	FShader* StageShader = CompilingMeshShaders->GetShader(StageType, StagePermutationId);
	UTEST_NOT_NULL(TEXT("The compiling map has the imported vertex shader"), StageShader);
	const FShaderPipelineType* PipelineType = nullptr;
	for (const FShaderPipelineType* Type : FShaderPipelineType::GetSortedTypes(FShaderType::EShaderTypeForDynamicCast::MeshMaterial))
	{
		if (!CompilingMeshShaders->HasShaderPipeline(Type->GetHashedName()))
		{
			PipelineType = Type;
			break;
		}
	}
	UTEST_NOT_NULL(TEXT("A mesh material shader pipeline type is registered"), PipelineType);
	FShaderPipeline* SharedPipeline = new FShaderPipeline(PipelineType);
	SharedPipeline->AddShader(StageShader, StagePermutationId);
	CompilingMeshShaders->AddShaderPipeline(SharedPipeline);
	const TRefCountPtr<FMaterialShaderMap> SourceShaderMap = CompilingShaderMap->AcquireFinalizedClone();
	const FMeshMaterialShaderMap* SourceMeshShaders = SourceShaderMap->GetMeshShaderMap(VertexFactoryType);
	UTEST_TRUE(TEXT("The source map has the shared pipeline"), SourceMeshShaders && SourceMeshShaders->HasShaderPipeline(PipelineType->GetHashedName()));

	// Importing the shared pipeline keeps its stage the standalone shader, which the map deletes, rather than a copy, which nothing would delete.
	FMeshMaterialShaderMap ImportedMeshShaders(GMaxRHIShaderPlatform, VertexFactoryType->GetHashedName());
	const TRefCountPtr<FShaderMapResourceCode> Code = new FShaderMapResourceCode();
	ImportedMeshShaders.ImportShaders(*SourceMeshShaders, *SourceShaderMap, *Code);
	const FShaderPipeline* ImportedPipeline = ImportedMeshShaders.GetShaderPipeline(PipelineType);
	const FShader* ImportedStageShader = ImportedMeshShaders.GetShader(StageType, StagePermutationId);
	UTEST_NOT_NULL(TEXT("The pipeline is imported"), ImportedPipeline);
	UTEST_NOT_NULL(TEXT("The standalone shader is imported"), ImportedStageShader);
	UTEST_TRUE(TEXT("The imported pipeline's stage is the imported standalone shader"), ImportedPipeline->GetShader(SF_Vertex) == ImportedStageShader);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookedEditorOnDemandShadersDefaultQualityRequestTest,
	"System.Engine.Materials.CookedEditorOnDemandShaders.DefaultQualityRequest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCookedEditorOnDemandShadersDefaultQualityRequestTest::RunTest(const FString& Parameters)
{
	using namespace MaterialCookedEditorOnDemandShadersTests;

	if (!AllowShaderCompiling())
	{
		AddInfo(TEXT("Skipped: shader compiling is disabled."));
		return true;
	}
	const ITargetPlatform* TargetPlatform = FindClientTargetPlatform();
	if (!TargetPlatform)
	{
		AddInfo(TEXT("Skipped: no target platform without editor-only data cooks the running shader platform."));
		return true;
	}
	IMaterialOnDemandShaderProvider* Provider = UE::MaterialOnDemandShaders::GetProvider();
	if (!Provider)
	{
		AddInfo(TEXT("Skipped: this editor has no on-demand shader provider."));
		return true;
	}
	const FShaderType* RequestedShaderType = FindShaderTypeByName(FHashedName(TEXT("FHitProxyPS")));
	UTEST_NOT_NULL(TEXT("The requested shader type exists"), RequestedShaderType);
	const FVertexFactoryType* VertexFactoryType = &FLocalVertexFactory::StaticType;

	IConsoleVariable* QualityLevelVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MaterialQualityLevel"));
	UTEST_NOT_NULL(TEXT("The material quality level is a console variable"), QualityLevelVariable);

	// The material has a resource of its own for a quality level other than the active one, which renders with the default quality resource.
	const EMaterialQualityLevel::Type ActiveQualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;
	const EMaterialQualityLevel::Type SwitchQualityLevel = ActiveQualityLevel == EMaterialQualityLevel::Low ? EMaterialQualityLevel::High : EMaterialQualityLevel::Low;
	const TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();
	UMaterialExpressionConstant3Vector* SwitchQualityConstant = NewObject<UMaterialExpressionConstant3Vector>(Material.Get());
	Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(SwitchQualityConstant);
	SwitchQualityConstant->Material = Material.Get();
	SwitchQualityConstant->Constant = FLinearColor(0.6f, 0.4f, 0.2f);
	UMaterialExpressionQualitySwitch* QualitySwitch = NewObject<UMaterialExpressionQualitySwitch>(Material.Get());
	Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(QualitySwitch);
	QualitySwitch->Material = Material.Get();
	QualitySwitch->Default.Connect(0, Material->GetEditorOnlyData()->BaseColor.Expression);
	QualitySwitch->Inputs[SwitchQualityLevel].Connect(0, SwitchQualityConstant);
	Material->GetEditorOnlyData()->BaseColor.Connect(0, QualitySwitch);
	Material->UpdateCachedExpressionData();

	Material->CacheShaders(EMaterialShaderPrecompileMode::None);
	FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
	UTEST_NOT_NULL(TEXT("The material has a resource for the active quality level"), Resource);
	UTEST_EQUAL(TEXT("The active quality level renders with the default quality resource"), Resource->GetQualityLevel(), EMaterialQualityLevel::Num);

	FCookedShaderMap CookedShaderMap;
	UTEST_TRUE(TEXT("The material is cooked for the client target"), CookShaderMap(*this, *Material, *TargetPlatform, CookedShaderMap, EMaterialQualityLevel::Num));
	UTEST_TRUE(TEXT("The cooked shader map loads into the material's resource"), LoadCookedShaderMap(*Resource, CookedShaderMap));
	const FMaterialShaderMap* CookedShaderMapObject = Resource->GetGameThreadShaderMap();
	const FMeshMaterialShaderMap* CookedMeshShaders = CookedShaderMapObject->GetMeshShaderMap(VertexFactoryType);
	UTEST_FALSE(TEXT("The cooked shader map lacks the requested shader"), CookedMeshShaders && CookedMeshShaders->HasShader(RequestedShaderType, 0));

	// Rendering with the default quality resource requests a shader that the cooked map lacks.
	const FShaderType* RequestedShaderTypes[] = { RequestedShaderType };
	Provider->RequestShaders(FMaterialOnDemandShaderRequest{ *Resource, *CookedShaderMapObject, VertexFactoryType, nullptr, RequestedShaderTypes, 0 });

	// Before the request is processed, the quality changes to the level that the material has a resource of its own for, which the recache
	// creates. The default quality resource stays the material's, for the other levels. Set with the variable's own priority, which restoring
	// it keeps.
	const int32 PreviousQualityLevel = QualityLevelVariable->GetInt();
	const EConsoleVariableFlags SetBy = static_cast<EConsoleVariableFlags>(QualityLevelVariable->GetFlags() & ECVF_SetByMask);
	const auto RestoreQualityLevel = [QualityLevelVariable, PreviousQualityLevel, SetBy]()
	{
		QualityLevelVariable->Set(PreviousQualityLevel, SetBy);
		IConsoleManager::Get().CallAllConsoleVariableSinks();
	};
	bool bRestoreQualityLevelLater = false;
	ON_SCOPE_EXIT
	{
		if (!bRestoreQualityLevelLater)
		{
			RestoreQualityLevel();
		}
	};
	QualityLevelVariable->Set(static_cast<int32>(SwitchQualityLevel), SetBy);
	IConsoleManager::Get().CallAllConsoleVariableSinks();
	UTEST_EQUAL(TEXT("The quality changes"), GetCachedScalabilityCVars().MaterialQualityLevel, SwitchQualityLevel);

	const FMaterialResource* SwitchQualityResource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
	UTEST_TRUE(TEXT("The new quality level renders with a resource of its own"),
		SwitchQualityResource && SwitchQualityResource != Resource && SwitchQualityResource->GetQualityLevel() == SwitchQualityLevel);
	bool bMaterialHasResource = false;
	for (int32 QualityLevel = 0; QualityLevel < EMaterialQualityLevel::Num; ++QualityLevel)
	{
		bMaterialHasResource |= Material->GetMaterialResource(GMaxRHIShaderPlatform, static_cast<EMaterialQualityLevel::Type>(QualityLevel)) == Resource;
	}
	UTEST_TRUE(TEXT("The default quality resource is still the material's"), bMaterialHasResource);
	UTEST_TRUE(TEXT("The default quality resource still has the cooked shader map"), Resource->GetGameThreadShaderMap()->GetShaderMapId().IsCookedId());

	// The provider processes its queue on the core ticker, between frames.
	bRestoreQualityLevelLater = true;
	const double StartSeconds = FPlatformTime::Seconds();
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Material, Resource, StartSeconds, RestoreQualityLevel]()
	{
		const bool bCooked = Resource->GetGameThreadShaderMap()->GetShaderMapId().IsCookedId();
		if (bCooked && FPlatformTime::Seconds() - StartSeconds < 5.0)
		{
			return false;
		}
		RestoreQualityLevel();
		TestFalse(TEXT("The request of the default quality resource is processed: its shader map is made compilable"), bCooked);
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookedEditorOnDemandShadersRecompileCookedShadersTest,
	"System.Engine.Materials.CookedEditorOnDemandShaders.RecompileCookedShaders",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCookedEditorOnDemandShadersRecompileCookedShadersTest::RunTest(const FString& Parameters)
{
	using namespace MaterialCookedEditorOnDemandShadersTests;

	if (!AllowShaderCompiling())
	{
		AddInfo(TEXT("Skipped: shader compiling is disabled."));
		return true;
	}
	const ITargetPlatform* TargetPlatform = FindClientTargetPlatform();
	if (!TargetPlatform)
	{
		AddInfo(TEXT("Skipped: no target platform without editor-only data cooks the running shader platform."));
		return true;
	}
	IMaterialOnDemandShaderProvider* Provider = UE::MaterialOnDemandShaders::GetProvider();
	if (!Provider)
	{
		AddInfo(TEXT("Skipped: this editor has no on-demand shader provider."));
		return true;
	}

	// The base pass shaders whose instruction counts shader complexity shows.
	const FShaderType* VertexShaderType = FindShaderTypeByName(FHashedName(TEXT("TBasePassVSFNoLightMapPolicy")));
	const FShaderType* PixelShaderType = FindShaderTypeByName(FHashedName(TEXT("TBasePassPSFNoLightMapPolicy")));
	UTEST_TRUE(TEXT("The base pass shader types exist"), VertexShaderType && PixelShaderType);
	const TArray<const FShaderType*> RequestedShaderTypes = { VertexShaderType, PixelShaderType };
	FMaterialShaderTypes ShaderTypes;
	ShaderTypes.AddShaderType(VertexShaderType);
	ShaderTypes.AddShaderType(PixelShaderType);
	const FVertexFactoryType* VertexFactoryType = &FLocalVertexFactory::StaticType;

	// The material's resource has a cooked shader map, as in a cooked editor. Caching the shaders to create the resource also creates the editor's
	// own compiling map for the material, which a cooked editor's materials don't have and which would be used instead of importing the cooked
	// shaders: give the material a new state, as an edit does, so that the map isn't for it.
	const TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();
	Material->CacheShaders(EMaterialShaderPrecompileMode::None);
	FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
	UTEST_NOT_NULL(TEXT("The material has a resource"), Resource);
	Material->StateId = FGuid::NewGuid();
	FCookedShaderMap CookedShaderMap;
	UTEST_TRUE(TEXT("The material is cooked for the client target"), CookShaderMap(*this, *Material, *TargetPlatform, CookedShaderMap, Resource->GetQualityLevel()));
	UTEST_TRUE(TEXT("The cooked shader map loads into the material's resource"), LoadCookedShaderMap(*Resource, CookedShaderMap));

	FMaterialShaders CookedShaders;
	UTEST_TRUE(TEXT("The cooked shader map has the base pass shaders"), Resource->TryGetShaders(ShaderTypes, VertexFactoryType, CookedShaders));
	UTEST_TRUE(TEXT("The cooked shaders have no instruction count"),
		CookedShaders.Shaders[SF_Vertex]->GetNumInstructions() == 0 && CookedShaders.Shaders[SF_Pixel]->GetNumInstructions() == 0);

	// Shader complexity requests them. The provider processes requests on the core ticker, between frames.
	Provider->RequestRecompile(*Resource, VertexFactoryType, RequestedShaderTypes);

	const TSharedRef<bool> bRequestedAgain = MakeShared<bool>(false);
	const double StartSeconds = FPlatformTime::Seconds();
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Material, Resource, Provider, RequestedShaderTypes, ShaderTypes, VertexFactoryType, StartSeconds, bRequestedAgain]()
	{
		FMaterialShaderMap* ShaderMap = Resource->GetGameThreadShaderMap();
		const FMeshMaterialShaderMap* MeshShaders = ShaderMap->GetMeshShaderMap(VertexFactoryType);
		const bool bRemoved = !ShaderMap->GetShaderMapId().IsCookedId()
			&& !(MeshShaders && (MeshShaders->HasShader(ShaderTypes.ShaderType[SF_Vertex], 0) || MeshShaders->HasShader(ShaderTypes.ShaderType[SF_Pixel], 0)));
		if (!bRemoved && FPlatformTime::Seconds() - StartSeconds < 5.0)
		{
			return false;
		}
		TestTrue(TEXT("The shader map is made compilable without the requested cooked shaders"), bRemoved);
		if (!bRemoved)
		{
			return true;
		}
		const FShaderMapResourceCode* Code = ShaderMap->GetResourceCode();
		bool bHasImportedShaders = false;
		for (int32 Index = 0; Index < Code->ShaderHashes.Num(); ++Index)
		{
			bHasImportedShaders |= Code->IsImportedShader(Index);
		}
		TestTrue(TEXT("The material's other cooked shaders are kept"), bHasImportedShaders);

		// Rendering with the material compiles them, as it does an uncooked material's missing shaders.
		FMaterialShaders Shaders;
		TestFalse(TEXT("The shaders are missing until they're compiled"), Resource->TryGetShaders(ShaderTypes, VertexFactoryType, Shaders));
		Resource->FinishCompilation();
		if (!TestTrue(TEXT("The shaders are compiled"), Resource->TryGetShaders(ShaderTypes, VertexFactoryType, Shaders)))
		{
			return true;
		}
		const FShaderMapResource* ShaderMapResource = Shaders.ShaderMap->GetResource();
		for (const EShaderFrequency Frequency : { SF_Vertex, SF_Pixel })
		{
			const FShader* Shader = Shaders.Shaders[Frequency];
			TestTrue(FString::Printf(TEXT("The compiled %s has an instruction count"), GetShaderFrequencyString(Frequency)), Shader->GetNumInstructions() > 0);
			TestFalse(FString::Printf(TEXT("The compiled %s isn't imported"), GetShaderFrequencyString(Frequency)), ShaderMapResource->IsImportedShader(Shader->GetResourceIndex()));
		}

		// Another request, e.g. from a frame that still rendered with the cooked shaders, doesn't remove the compiled ones.
		Provider->RequestRecompile(*Resource, VertexFactoryType, RequestedShaderTypes);
		*bRequestedAgain = true;
		return true;
	}));
	const TSharedRef<double> RequestedAgainSeconds = MakeShared<double>(0.0);
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Material, Resource, ShaderTypes, VertexFactoryType, bRequestedAgain, RequestedAgainSeconds]()
	{
		if (!*bRequestedAgain)
		{
			return true;
		}
		if (*RequestedAgainSeconds == 0.0)
		{
			*RequestedAgainSeconds = FPlatformTime::Seconds();
		}
		const bool bProcessed = !Resource->GetOnDemandRecompileRequested().load();
		if (!bProcessed && FPlatformTime::Seconds() - *RequestedAgainSeconds < 5.0)
		{
			return false;
		}
		TestTrue(TEXT("The other request is processed"), bProcessed);
		FMaterialShaders Shaders;
		TestTrue(TEXT("Another request keeps the compiled shaders"), Resource->TryGetShaders(ShaderTypes, VertexFactoryType, Shaders)
			&& Shaders.Shaders[SF_Vertex]->GetNumInstructions() > 0 && Shaders.Shaders[SF_Pixel]->GetNumInstructions() > 0);
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookedEditorOnDemandShadersRecompileSharedCookedCodeTest,
	"System.Engine.Materials.CookedEditorOnDemandShaders.RecompileSharedCookedCode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCookedEditorOnDemandShadersRecompileSharedCookedCodeTest::RunTest(const FString& Parameters)
{
	using namespace MaterialCookedEditorOnDemandShadersTests;

	if (!AllowShaderCompiling())
	{
		AddInfo(TEXT("Skipped: shader compiling is disabled."));
		return true;
	}
	const ITargetPlatform* TargetPlatform = FindClientTargetPlatform();
	if (!TargetPlatform)
	{
		AddInfo(TEXT("Skipped: no target platform without editor-only data cooks the running shader platform."));
		return true;
	}
	IMaterialOnDemandShaderProvider* Provider = UE::MaterialOnDemandShaders::GetProvider();
	if (!Provider)
	{
		AddInfo(TEXT("Skipped: this editor has no on-demand shader provider."));
		return true;
	}

	// The material's resource has a cooked shader map, as in RecompileCookedShaders. Used with more vertex factories, whose shaders can be the same.
	const TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();
	Material->SetUsageByFlag(MATUSAGE_SkeletalMesh, true);
	Material->SetUsageByFlag(MATUSAGE_SplineMesh, true);
	Material->SetUsageByFlag(MATUSAGE_GeometryCache, true);
	Material->CacheShaders(EMaterialShaderPrecompileMode::None);
	FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
	UTEST_NOT_NULL(TEXT("The material has a resource"), Resource);
	Material->StateId = FGuid::NewGuid();
	FCookedShaderMap CookedShaderMap;
	UTEST_TRUE(TEXT("The material is cooked for the client target"), CookShaderMap(*this, *Material, *TargetPlatform, CookedShaderMap, Resource->GetQualityLevel()));
	UTEST_TRUE(TEXT("The cooked shader map loads into the material's resource"), LoadCookedShaderMap(*Resource, CookedShaderMap));

	// A standalone cooked mesh shader whose code another shader has too: shaders with the same output share their code. Not a pipeline stage of
	// the same shader, which importing makes the standalone shader, nor another permutation of its type, which a request removes too.
	const FMaterialShaderMap* CookedShaderMapObject = Resource->GetGameThreadShaderMap();
	FShaderMapResource* CookedShaderMapResource = CookedShaderMapObject->GetResource();
	TMap<FShaderId, TShaderRef<FShader>> CookedShaderList;
	CookedShaderMapObject->GetShaderList(CookedShaderList);
	const auto ShaderKey = [](const FShaderId& Id)
	{
		return FString::Printf(TEXT("%s/%s"), Id.Type->GetName(), Id.VFType ? Id.VFType->GetName() : TEXT("-"));
	};
	TMap<int32, TSet<FString>> ShadersByCode;
	for (const TPair<FShaderId, TShaderRef<FShader>>& Entry : CookedShaderList)
	{
		ShadersByCode.FindOrAdd(Entry.Value->GetResourceIndex()).Add(ShaderKey(Entry.Key));
	}
	const FShaderType* SharedShaderType = nullptr;
	const FVertexFactoryType* VertexFactoryType = nullptr;
	int32 PermutationId = 0;
	FShaderHash SharedHash;
	for (const TPair<FShaderId, TShaderRef<FShader>>& Entry : CookedShaderList)
	{
		const FShaderId& Id = Entry.Key;
		const TSet<FString>& Sharers = ShadersByCode[Entry.Value->GetResourceIndex()];
		if (Id.VFType && Id.ShaderPipelineName == FHashedName() && Sharers.Num() > 1)
		{
			SharedShaderType = Id.Type;
			VertexFactoryType = Id.VFType;
			PermutationId = Id.PermutationId;
			SharedHash = CookedShaderMapResource->GetShaderHash(Entry.Value->GetResourceIndex());
			AddInfo(FString::Printf(TEXT("%s shares its cooked code with %s."), *ShaderKey(Id), *FString::JoinBy(Sharers.Difference({ ShaderKey(Id) }), TEXT(", "),
				[](const FString& Key) { return Key; })));
			break;
		}
	}
	UTEST_NOT_NULL(TEXT("A cooked mesh shader shares its code with another shader"), SharedShaderType);
	FMaterialShaderTypes ShaderTypes;
	ShaderTypes.AddShaderType(SharedShaderType, PermutationId);

	// Shader complexity requests it. The provider processes requests on the core ticker, between frames.
	const TArray<const FShaderType*> RequestedShaderTypes = { SharedShaderType };
	Provider->RequestRecompile(*Resource, VertexFactoryType, RequestedShaderTypes);

	const double StartSeconds = FPlatformTime::Seconds();
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Material, Resource, ShaderTypes, SharedShaderType, VertexFactoryType, PermutationId, SharedHash, StartSeconds]()
	{
		FMaterialShaderMap* ShaderMap = Resource->GetGameThreadShaderMap();
		const FMeshMaterialShaderMap* MeshShaders = ShaderMap->GetMeshShaderMap(VertexFactoryType);
		const bool bRemoved = !ShaderMap->GetShaderMapId().IsCookedId() && !(MeshShaders && MeshShaders->HasShader(SharedShaderType, PermutationId));
		if (!bRemoved && FPlatformTime::Seconds() - StartSeconds < 5.0)
		{
			return false;
		}
		TestTrue(TEXT("The shader map is made compilable without the requested cooked shader"), bRemoved);
		if (!bRemoved)
		{
			return true;
		}

		// The shaders that shared its code are removed with it, and so is the code, so the shader compiled again has code of its own.
		TMap<FShaderId, TShaderRef<FShader>> ShaderList;
		ShaderMap->GetShaderList(ShaderList);
		int32 NumShadersWithSharedCode = 0;
		for (const TPair<FShaderId, TShaderRef<FShader>>& Entry : ShaderList)
		{
			NumShadersWithSharedCode += Entry.Value->GetOutputHash() == SharedHash;
		}
		TestEqual(TEXT("No shader has the shared cooked code"), NumShadersWithSharedCode, 0);
		TestFalse(TEXT("The shared cooked code is removed"), ShaderMap->GetResourceCode()->ShaderHashes.Contains(SharedHash));

		FMaterialShaders Shaders;
		TestFalse(TEXT("The shader is missing until it's compiled"), Resource->TryGetShaders(ShaderTypes, VertexFactoryType, Shaders));
		Resource->FinishCompilation();
		if (!TestTrue(TEXT("The shader is compiled"), Resource->TryGetShaders(ShaderTypes, VertexFactoryType, Shaders)))
		{
			return true;
		}
		const FShader* Shader = Shaders.Shaders[SharedShaderType->GetFrequency()];
		TestFalse(TEXT("The compiled shader isn't imported"), Shaders.ShaderMap->GetResource()->IsImportedShader(Shader->GetResourceIndex()));

		// Shader complexity rendering with the compiled shader doesn't request it again.
		UE::MaterialOnDemandShaders::RequestRecompileOfCookedShaders(*Resource, VertexFactoryType, Shaders);
		TestFalse(TEXT("The compiled shader isn't requested again"), Resource->GetOnDemandRecompileRequested().load());
		return true;
	}));
	return true;
}

// Test that MakeRecompileRequestForCookedShaders gives a request for cooked shaders and none for compiled ones, and that RequestRecompile with that request removes the cooked shaders so they compile again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookedEditorOnDemandShadersRecordedRecompileRequestTest,
	"System.Engine.Materials.CookedEditorOnDemandShaders.RecordedRecompileRequest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCookedEditorOnDemandShadersRecordedRecompileRequestTest::RunTest(const FString& Parameters)
{
	using namespace MaterialCookedEditorOnDemandShadersTests;

	if (!AllowShaderCompiling())
	{
		AddInfo(TEXT("Skipped: shader compiling is disabled."));
		return true;
	}
	const ITargetPlatform* TargetPlatform = FindClientTargetPlatform();
	if (!TargetPlatform)
	{
		AddInfo(TEXT("Skipped: no target platform without editor-only data cooks the running shader platform."));
		return true;
	}
	IMaterialOnDemandShaderProvider* Provider = UE::MaterialOnDemandShaders::GetProvider();
	if (!Provider)
	{
		AddInfo(TEXT("Skipped: this editor has no on-demand shader provider."));
		return true;
	}

	const FShaderType* VertexShaderType = FindShaderTypeByName(FHashedName(TEXT("TBasePassVSFNoLightMapPolicy")));
	const FShaderType* PixelShaderType = FindShaderTypeByName(FHashedName(TEXT("TBasePassPSFNoLightMapPolicy")));
	UTEST_TRUE(TEXT("The base pass shader types exist"), VertexShaderType && PixelShaderType);
	FMaterialShaderTypes ShaderTypes;
	ShaderTypes.AddShaderType(VertexShaderType);
	ShaderTypes.AddShaderType(PixelShaderType);
	const FVertexFactoryType* VertexFactoryType = &FLocalVertexFactory::StaticType;

	// As in RecompileCookedShaders: the resource has a cooked shader map.
	const TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();
	Material->CacheShaders(EMaterialShaderPrecompileMode::None);
	FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
	UTEST_NOT_NULL(TEXT("The material has a resource"), Resource);
	Material->StateId = FGuid::NewGuid();
	FCookedShaderMap CookedShaderMap;
	UTEST_TRUE(TEXT("The material is cooked for the client target"), CookShaderMap(*this, *Material, *TargetPlatform, CookedShaderMap, Resource->GetQualityLevel()));
	UTEST_TRUE(TEXT("The cooked shader map loads into the material's resource"), LoadCookedShaderMap(*Resource, CookedShaderMap));
	FMaterialShaders CookedShaders;
	UTEST_TRUE(TEXT("The cooked shader map has the base pass shaders"), Resource->TryGetShaders(ShaderTypes, VertexFactoryType, CookedShaders));

	// A Nanite shading pipeline records the request when it's built, and makes it later, without the material, which may be gone by then.
	const TOptional<FMaterialRecompileRequest> Request = UE::MaterialOnDemandShaders::MakeRecompileRequestForCookedShaders(*Resource, VertexFactoryType, CookedShaders);
	UTEST_TRUE(TEXT("Cooked shaders give a request"), Request.IsSet());
	Provider->RequestRecompile(*Request);

	const double StartSeconds = FPlatformTime::Seconds();
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Material, Resource, ShaderTypes, VertexFactoryType, StartSeconds]()
	{
		FMaterialShaderMap* ShaderMap = Resource->GetGameThreadShaderMap();
		const FMeshMaterialShaderMap* MeshShaders = ShaderMap->GetMeshShaderMap(VertexFactoryType);
		const bool bRemoved = !ShaderMap->GetShaderMapId().IsCookedId()
			&& !(MeshShaders && (MeshShaders->HasShader(ShaderTypes.ShaderType[SF_Vertex], 0) || MeshShaders->HasShader(ShaderTypes.ShaderType[SF_Pixel], 0)));
		if (!bRemoved && FPlatformTime::Seconds() - StartSeconds < 5.0)
		{
			return false;
		}
		TestTrue(TEXT("The recorded request removes the cooked shaders"), bRemoved);
		if (!bRemoved)
		{
			return true;
		}

		// Compiled shaders give no request.
		FMaterialShaders Shaders;
		Resource->TryGetShaders(ShaderTypes, VertexFactoryType, Shaders);
		Resource->FinishCompilation();
		if (!TestTrue(TEXT("The shaders are compiled"), Resource->TryGetShaders(ShaderTypes, VertexFactoryType, Shaders)))
		{
			return true;
		}
		TestFalse(TEXT("Compiled shaders give no request"), UE::MaterialOnDemandShaders::MakeRecompileRequestForCookedShaders(*Resource, VertexFactoryType, Shaders).IsSet());
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookedEditorOnDemandShadersImportedShaderMapKeepsCompilingTest,
	"System.Engine.Materials.CookedEditorOnDemandShaders.ImportedShaderMapKeepsCompiling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCookedEditorOnDemandShadersImportedShaderMapKeepsCompilingTest::RunTest(const FString& Parameters)
{
	using namespace MaterialCookedEditorOnDemandShadersTests;

	if (!AllowShaderCompiling())
	{
		AddInfo(TEXT("Skipped: shader compiling is disabled."));
		return true;
	}
	const ITargetPlatform* TargetPlatform = FindClientTargetPlatform();
	if (!TargetPlatform)
	{
		AddInfo(TEXT("Skipped: no target platform without editor-only data cooks the running shader platform."));
		return true;
	}

	const TStrongObjectPtr<UMaterial> Material = CreateTestMaterial();

	FMaterialShaderMapId EditorId;
	{
		FMaterialResource Probe;
		Probe.SetMaterial(Material.Get(), nullptr, GMaxRHIShaderPlatform, TestQualityLevel);
		Probe.BuildShaderMapId(EditorId, nullptr);
	}
	UTEST_FALSE(TEXT("No shader map has the material's editor id yet"), FMaterialShaderMap::FindId(EditorId, GMaxRHIShaderPlatform).IsValid());

	FCookedShaderMap CookedShaderMap;
	UTEST_TRUE(TEXT("The material is cooked for the client target"), CookShaderMap(*this, *Material, *TargetPlatform, CookedShaderMap));

	FMaterialResource* CookedResource = LoadCookedResource(*this, *Material, CookedShaderMap);
	ON_SCOPE_EXIT
	{
		DestroyResource(CookedResource);
	};
	UTEST_NOT_NULL(TEXT("The cooked shader map loads"), CookedResource);
	FString FailureReason;
	UTEST_TRUE(FString::Printf(TEXT("The cooked shader map is made compilable (%s)"), *FailureReason), CookedResource->TryMakeCookedShaderMapCompilable(FailureReason));

	// The map compiles every shader it lacks, so that it has all its shaders, some of them imported.
	CookedResource->CacheShaders(EMaterialShaderPrecompileMode::Default);
	CookedResource->FinishCompilation();
	const FShaderMapResourceCode* Code = CookedResource->GetGameThreadShaderMap()->GetResourceCode();
	bool bHasImportedShaders = false;
	for (int32 Index = 0; Index < Code->ShaderHashes.Num(); ++Index)
	{
		bHasImportedShaders |= Code->IsImportedShader(Index);
	}
	UTEST_TRUE(TEXT("The map still has imported shaders"), bHasImportedShaders);

	// It isn't complete, so it keeps compiling: imported shaders can still be removed and compiled again, e.g. for shader complexity.
	UTEST_FALSE(TEXT("A map with imported shaders isn't complete"), CookedResource->IsGameThreadShaderMapComplete());
	const TRefCountPtr<FMaterialShaderMap> RegisteredShaderMap = FMaterialShaderMap::FindId(EditorId, GMaxRHIShaderPlatform);
	UTEST_TRUE(TEXT("The map is still compiling"), RegisteredShaderMap.IsValid() && RegisteredShaderMap->GetCompilingId() != 0u);
	const FShaderType* PixelShaderType = FindShaderTypeByName(FHashedName(TEXT("TBasePassPSFNoLightMapPolicy")));
	UTEST_TRUE(TEXT("Imported shaders can be removed to be compiled again"), CookedResource->RemoveImportedShaders(&FLocalVertexFactory::StaticType, { PixelShaderType }));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
