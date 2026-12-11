// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/RendererSettings.h"
#include "HAL/FileManager.h"
#include "InterchangeEditorUtilitiesBase.h"
#include "InterchangeGenericMaterialPipeline.h"
#include "InterchangeImportModule.h"
#include "InterchangeManager.h"
#include "InterchangeMaterialFactoryNode.h"
#include "InterchangeResultsContainer.h"
#include "InterchangeSourceData.h"
#include "InterchangeTranslatorBase.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Nodes/InterchangeFactoryBaseNode.h"
#include "Templates/Function.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Interchange::GenericMaterialPipelineTests
{

// Four materials: a masked metal/roughness one, an unlit one, a clear coat one, and a copy of the first
// so the duplicate material detection has something to find.
static const TCHAR* GltfSource = TEXT(R"({
	"asset": { "version": "2.0" },
	"extensionsUsed": [ "KHR_materials_unlit", "KHR_materials_clearcoat" ],
	"materials": [
		{
			"name": "M_Lit",
			"pbrMetallicRoughness": { "baseColorFactor": [ 0.8, 0.2, 0.1, 1.0 ], "metallicFactor": 0.25, "roughnessFactor": 0.6 },
			"emissiveFactor": [ 0.1, 0.0, 0.0 ],
			"alphaMode": "MASK",
			"alphaCutoff": 0.3,
			"doubleSided": true
		},
		{
			"name": "M_Unlit",
			"pbrMetallicRoughness": { "baseColorFactor": [ 0.0, 0.5, 1.0, 1.0 ] },
			"extensions": { "KHR_materials_unlit": {} }
		},
		{
			"name": "M_ClearCoat",
			"pbrMetallicRoughness": { "baseColorFactor": [ 1.0, 1.0, 1.0, 1.0 ] },
			"extensions": { "KHR_materials_clearcoat": { "clearcoatFactor": 0.7, "clearcoatRoughnessFactor": 0.2 } }
		},
		{
			"name": "M_LitCopy",
			"pbrMetallicRoughness": { "baseColorFactor": [ 0.8, 0.2, 0.1, 1.0 ], "metallicFactor": 0.25, "roughnessFactor": 0.6 },
			"emissiveFactor": [ 0.1, 0.0, 0.0 ],
			"alphaMode": "MASK",
			"alphaCutoff": 0.3,
			"doubleSided": true
		}
	]
})");

static constexpr int32 NumGltfMaterials = 4;

struct FPipelineOutput
{
	/** One line per material factory node, sorted by node uid: uid, node class, expression class, storage hash. */
	TArray<FString> Lines;
	int32 NumMaterials = 0;
	int32 NumMaterialFunctions = 0;
	int32 NumMaterialInstances = 0;
	int32 NumExpressions = 0;
};

// Translates the glTF file and runs a material pipeline set up by Configure on the result.
static bool RunPipeline(FAutomationTestBase& Test, const FString& GltfPath, TFunctionRef<void(UInterchangeGenericMaterialPipeline&)> Configure, FPipelineOutput& Output)
{
	TStrongObjectPtr<UInterchangeResultsContainer> Results(NewObject<UInterchangeResultsContainer>());
	TStrongObjectPtr<UInterchangeBaseNodeContainer> Container(NewObject<UInterchangeBaseNodeContainer>());
	TStrongObjectPtr<UInterchangeSourceData> SourceData(UInterchangeManager::CreateSourceData(GltfPath));

	// The glTF translator reads this project setting when it is created and builds a different clear coat graph with it on,
	// so the test pins it off to keep the expected nodes the same in every project.
	URendererSettings* RendererSettings = GetMutableDefault<URendererSettings>();
	const uint32 bProjectClearCoatEnableSecondNormal = RendererSettings->bClearCoatEnableSecondNormal;
	RendererSettings->bClearCoatEnableSecondNormal = 0;
	TStrongObjectPtr<UInterchangeTranslatorBase> Translator(UInterchangeManager::GetInterchangeManager().GetTranslatorForSourceData(SourceData.Get()));
	RendererSettings->bClearCoatEnableSecondNormal = bProjectClearCoatEnableSecondNormal;
	if (!Test.TestNotNull(TEXT("glTF translator"), Translator.Get()))
	{
		return false;
	}
	Translator->SetResultsContainer(Results.Get());
	const bool bTranslated = Translator->Translate(*Container);
	Translator->ImportFinish();
	if (!Test.TestTrue(TEXT("glTF translated"), bTranslated))
	{
		return false;
	}

	TStrongObjectPtr<UInterchangeGenericMaterialPipeline> Pipeline(NewObject<UInterchangeGenericMaterialPipeline>());
	Pipeline->bReuseExistingMaterials = false;
	Configure(*Pipeline);
	Pipeline->SetResultsContainer(Results.Get());
	Pipeline->ScriptedExecutePipeline(Container.Get(), { SourceData.Get() }, TEXT("/Game/InterchangeGenericMaterialPipelineTests"));

	Container->IterateNodesOfType<UInterchangeFactoryBaseNode>([&Output](const FString& NodeUid, UInterchangeFactoryBaseNode* Node)
		{
			FString ExpressionClassName;
			if (const UInterchangeMaterialExpressionFactoryNode* Expression = Cast<UInterchangeMaterialExpressionFactoryNode>(Node))
			{
				++Output.NumExpressions;
				Expression->GetCustomExpressionClassName(ExpressionClassName);
			}
			else if (Node->IsA<UInterchangeMaterialFactoryNode>())
			{
				++Output.NumMaterials;
			}
			else if (Node->IsA<UInterchangeMaterialFunctionFactoryNode>())
			{
				++Output.NumMaterialFunctions;
			}
			else if (Node->IsA<UInterchangeMaterialInstanceFactoryNode>())
			{
				++Output.NumMaterialInstances;
			}
			else
			{
				return;
			}
			Output.Lines.Add(FString::Printf(TEXT("%s %s %s %s"), *NodeUid, *Node->GetClass()->GetName(), *ExpressionClassName, *Node->GetHash().ToString()));
		});
	Output.Lines.Sort();
	return true;
}

#if WITH_EDITOR
static void TestLines(FAutomationTestBase& Test, const TCHAR* What, const TArray<FString>& Actual, TConstArrayView<const TCHAR*> Expected)
{
	bool bEqual = Actual.Num() == Expected.Num();
	for (int32 Index = 0; bEqual && Index < Actual.Num(); ++Index)
	{
		bEqual = Actual[Index] == Expected[Index];
	}
	if (!bEqual)
	{
		Test.AddError(FString::Printf(TEXT("%s: the factory nodes changed. Actual:\n%s"), What, *FString::Join(Actual, TEXT("\n"))));
	}
}

// The factory nodes the editor builds for GltfSource, one line per node (see FPipelineOutput::Lines). The hashes cover every
// attribute of a node, so any change to what the glTF translator or the pipeline writes fails here on purpose: check the
// new graph, then paste the "Actual" lines of the failure.
static const TCHAR* ExpectedGraph[] =
{
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_0\\MF_Default_Body InterchangeMaterialFunctionCallExpressionFactoryNode MaterialExpressionMaterialFunctionCall D4025DCE84C007F7733B476D80E1D74D"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_0\\MF_Default_Body\\AlphaMode InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant EA07F8FE844EC554E6EF10283CA1D3AB"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_0\\MF_Default_Body\\BaseColorFactor_RGB InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant3Vector 8E5413AC459E2BA048DA834BD4B0B0BB"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_0\\MF_Default_Body\\EmissiveFactor InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant3Vector 17FF9D4BB9CADEBCFAD0EDEF684361E7"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_0\\MF_Default_Body\\MetallicFactor InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant 15727A8DFA1B511422E2C48B7747AE0B"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_0\\MF_Default_Body\\RoughnessFactor InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant A2EFBA30117166C35EAC92ABC523FB21"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_1\\MF_Unlit_Body InterchangeMaterialFunctionCallExpressionFactoryNode MaterialExpressionMaterialFunctionCall A74EE116745E41E265EB53852F63A6DA"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_1\\MF_Unlit_Body\\BaseColorFactor_RGB InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant3Vector 1841411A8A8AF58576D17B957CABBCB9"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_2\\MF_ClearCoat_Body InterchangeMaterialFunctionCallExpressionFactoryNode MaterialExpressionMaterialFunctionCall F8FB02A7552E9F9194104D18014BED15"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_2\\MF_ClearCoat_Body\\ClearCoatFactor InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant EE5958557EFF37A3E94FE63132034A84"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_2\\MF_ClearCoat_Body\\ClearCoatRoughnessFactor InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant 83A267B7E89B4893C35F1D5DF7849568"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_3\\MF_Default_Body InterchangeMaterialFunctionCallExpressionFactoryNode MaterialExpressionMaterialFunctionCall CC031B4B42970FD01980418AFC81C2AF"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_3\\MF_Default_Body\\AlphaMode InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant DDC78A68AD80249349861119E0077EA5"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_3\\MF_Default_Body\\BaseColorFactor_RGB InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant3Vector 5EA376B6C5B11BDBC139A415BC75D6CC"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_3\\MF_Default_Body\\EmissiveFactor InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant3Vector C1A79EE1BD9B7290F722D6E3F5413E6A"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_3\\MF_Default_Body\\MetallicFactor InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant 921913B4E0E143B4E6CA3ACBB77711E3"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_3\\MF_Default_Body\\RoughnessFactor InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant EDC11DF35019FDC263BFC332BBAC1CA0"),
	TEXT("Factory_\\Shaders\\InterchangeGenericMaterialPipelineTests_material_0 InterchangeMaterialFactoryNode  95FF0FC396521445FAEDC8F703EE2854"),
	TEXT("Factory_\\Shaders\\InterchangeGenericMaterialPipelineTests_material_1 InterchangeMaterialFactoryNode  4ECD928A802E258470561BD3A40C6639"),
	TEXT("Factory_\\Shaders\\InterchangeGenericMaterialPipelineTests_material_2 InterchangeMaterialFactoryNode  401B0EE10292B808F38BF7D4079CAD38"),
	TEXT("Factory_\\Shaders\\InterchangeGenericMaterialPipelineTests_material_3 InterchangeMaterialFactoryNode  1933E65859405C34CBC04D2C0E9AA891"),
};

// The same with duplicate material detection on.
static const TCHAR* ExpectedGraphWithDuplicates[] =
{
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_0\\MF_Default_Body InterchangeMaterialFunctionCallExpressionFactoryNode MaterialExpressionMaterialFunctionCall D4025DCE84C007F7733B476D80E1D74D"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_0\\MF_Default_Body\\AlphaMode InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant EA07F8FE844EC554E6EF10283CA1D3AB"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_0\\MF_Default_Body\\BaseColorFactor_RGB InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant3Vector 8E5413AC459E2BA048DA834BD4B0B0BB"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_0\\MF_Default_Body\\EmissiveFactor InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant3Vector 17FF9D4BB9CADEBCFAD0EDEF684361E7"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_0\\MF_Default_Body\\MetallicFactor InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant 15727A8DFA1B511422E2C48B7747AE0B"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_0\\MF_Default_Body\\RoughnessFactor InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant A2EFBA30117166C35EAC92ABC523FB21"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_1\\MF_Unlit_Body InterchangeMaterialFunctionCallExpressionFactoryNode MaterialExpressionMaterialFunctionCall A74EE116745E41E265EB53852F63A6DA"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_1\\MF_Unlit_Body\\BaseColorFactor_RGB InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant3Vector 1841411A8A8AF58576D17B957CABBCB9"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_2\\MF_ClearCoat_Body InterchangeMaterialFunctionCallExpressionFactoryNode MaterialExpressionMaterialFunctionCall F8FB02A7552E9F9194104D18014BED15"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_2\\MF_ClearCoat_Body\\ClearCoatFactor InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant EE5958557EFF37A3E94FE63132034A84"),
	TEXT("Factory_\\Shaders\\\\Shaders\\InterchangeGenericMaterialPipelineTests_material_2\\MF_ClearCoat_Body\\ClearCoatRoughnessFactor InterchangeMaterialExpressionFactoryNode MaterialExpressionConstant 83A267B7E89B4893C35F1D5DF7849568"),
	TEXT("Factory_\\Shaders\\InterchangeGenericMaterialPipelineTests_material_0 InterchangeMaterialFactoryNode  95FF0FC396521445FAEDC8F703EE2854"),
	TEXT("Factory_\\Shaders\\InterchangeGenericMaterialPipelineTests_material_1 InterchangeMaterialFactoryNode  4ECD928A802E258470561BD3A40C6639"),
	TEXT("Factory_\\Shaders\\InterchangeGenericMaterialPipelineTests_material_2 InterchangeMaterialFactoryNode  401B0EE10292B808F38BF7D4079CAD38"),
	TEXT("Factory_\\Shaders\\InterchangeGenericMaterialPipelineTests_material_3 InterchangeMaterialInstanceFactoryNode  9900720B956DFF765CA189BFDABE44A8"),
};
#endif

} // namespace UE::Interchange::GenericMaterialPipelineTests

// The generic material pipeline builds expression graphs for glTF materials only in the editor outside PIE. Elsewhere it
// builds material instances, whatever the pipeline asks for, and names no material expression class.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInterchangeGenericMaterialPipelineGltfTest, "Interchange.Pipelines.GenericMaterial.Gltf",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FInterchangeGenericMaterialPipelineGltfTest::RunTest(const FString& Parameters)
{
	using namespace UE::Interchange::GenericMaterialPipelineTests;

	const FString GltfPath = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("InterchangeGenericMaterialPipelineTests.gltf"));
	if (!TestTrue(TEXT("Wrote the glTF file"), FFileHelper::SaveStringToFile(GltfSource, *GltfPath)))
	{
		return false;
	}

	// Material instances never need expression nodes.
	FPipelineOutput Instances;
	if (RunPipeline(*this, GltfPath, [](UInterchangeGenericMaterialPipeline& Pipeline) { Pipeline.MaterialImport = EInterchangeMaterialImportOption::ImportAsMaterialInstances; }, Instances))
	{
		TestEqual(TEXT("Instances: material instances"), Instances.NumMaterialInstances, NumGltfMaterials);
		TestEqual(TEXT("Instances: materials"), Instances.NumMaterials, 0);
		TestEqual(TEXT("Instances: expressions"), Instances.NumExpressions, 0);
	}

	// Expression graphs are built only by an editor that isn't running the game or PIE; everywhere else materials come in as instances.
	const UInterchangeEditorUtilitiesBase* EditorUtilities = UInterchangeManager::GetInterchangeManager().GetEditorUtilities();
	const bool bBuildsGraphs = WITH_EDITOR && !(EditorUtilities && EditorUtilities->IsRuntimeOrPIE());
#if WITH_EDITOR
	// With Substrate on, the translator and pipeline describe different graphs, so the expected nodes below only hold without it.
	const bool bMatchesExpectedGraphs = bBuildsGraphs && !IInterchangeImportModule::Get().IsSubstrateEnabled();
#endif

	FPipelineOutput Materials;
	if (RunPipeline(*this, GltfPath, [](UInterchangeGenericMaterialPipeline& Pipeline) { Pipeline.MaterialImport = EInterchangeMaterialImportOption::ImportAsMaterials; }, Materials))
	{
		if (bBuildsGraphs)
		{
#if WITH_EDITOR
			TestEqual(TEXT("Materials: materials"), Materials.NumMaterials, NumGltfMaterials);
			TestEqual(TEXT("Materials: material instances"), Materials.NumMaterialInstances, 0);
			TestTrue(TEXT("Materials: expressions"), Materials.NumExpressions > 0);
			if (bMatchesExpectedGraphs)
			{
				TestLines(*this, TEXT("Materials"), Materials.Lines, ExpectedGraph);
			}
#endif
		}
		else
		{
			TestEqual(TEXT("Materials as instances: expressions"), Materials.NumExpressions, 0);
			TestEqual(TEXT("Materials as instances: materials"), Materials.NumMaterials, 0);
			TestEqual(TEXT("Materials as instances: material functions"), Materials.NumMaterialFunctions, 0);
			TestTrue(TEXT("Materials as instances: the same nodes as instances"), Materials.Lines == Instances.Lines);
		}
	}

#if WITH_EDITOR
	// Duplicate detection makes one material for M_Lit and M_LitCopy, and an instance of it for the copy.
	FPipelineOutput Duplicates;
	if (bMatchesExpectedGraphs && RunPipeline(*this, GltfPath, [](UInterchangeGenericMaterialPipeline& Pipeline)
		{
			Pipeline.MaterialImport = EInterchangeMaterialImportOption::ImportAsMaterials;
			Pipeline.bIdentifyDuplicateMaterials = true;
		}, Duplicates))
	{
		TestLines(*this, TEXT("Duplicates"), Duplicates.Lines, ExpectedGraphWithDuplicates);
	}
#endif

	IFileManager::Get().Delete(*GltfPath);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
