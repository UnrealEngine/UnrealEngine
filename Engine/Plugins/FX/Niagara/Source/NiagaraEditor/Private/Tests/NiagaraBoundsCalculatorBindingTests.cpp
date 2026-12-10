// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraCodeModuleAssetOperations.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "NiagaraComponent.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstanceController.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "NiagaraBoundsCalculator.h"
#include "NiagaraCommon.h"
#include "NiagaraDataSet.h"
#include "NiagaraDataSetCompiledData.h"
#include "NiagaraEmitterBase.h"
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraRibbonRendererProperties.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

/**
 * Dynamic bounds must be computed from the particle attributes the renderer is bound to, not from the default attribute names.
 * Each case fills a data set where the default and the custom attributes hold different values, so reading the wrong one shows
 * up as bounds in the wrong place or of the wrong size.
 */
namespace UE::Niagara::BoundsCalculatorBindingTests::Private
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
	constexpr float Tolerance = 1.0e-3f;

	struct FAttributeValues
	{
		FNiagaraVariableBase Variable;
		// Only as many components as the variable's type has are written
		TArray<FVector3f> Values;
	};

	FBox CalculateRendererBounds(UNiagaraRendererProperties* Renderer, TConstArrayView<FAttributeValues> Attributes, int32 NumInstances)
	{
		FNiagaraDataSetCompiledData CompiledData;
		for (const FAttributeValues& Attribute : Attributes)
		{
			CompiledData.Variables.Add(Attribute.Variable);
		}
		CompiledData.SimTarget = ENiagaraSimTarget::CPUSim;
		CompiledData.BuildLayout();

		FNiagaraDataSet DataSet;
		DataSet.Init(&CompiledData);
		DataSet.BeginSimulate();
		DataSet.Allocate(NumInstances);
		FNiagaraDataBuffer& Buffer = DataSet.GetDestinationDataChecked();
		Buffer.SetNumInstances(NumInstances);
		for (int32 AttributeIndex = 0; AttributeIndex < Attributes.Num(); ++AttributeIndex)
		{
			const FNiagaraVariableLayoutInfo& Layout = CompiledData.VariableLayouts[AttributeIndex];
			const int32 ComponentStart = int32(Layout.GetFloatComponentStart());
			const int32 NumComponents = int32(Layout.GetNumFloatComponents());
			for (int32 Instance = 0; Instance < NumInstances; ++Instance)
			{
				for (int32 Component = 0; Component < NumComponents; ++Component)
				{
					*Buffer.GetInstancePtrFloat(ComponentStart + Component, Instance) = Attributes[AttributeIndex].Values[Instance][Component];
				}
			}
		}
		DataSet.EndSimulate();

		TUniquePtr<FNiagaraBoundsCalculator> Calculator(Renderer->CreateBoundsCalculator());
		if (!Calculator.IsValid())
		{
			return FBox(ForceInit);
		}
		Calculator->InitAccessors(DataSet);
		return Calculator->CalculateBounds(FTransform::Identity, DataSet, NumInstances);
	}

	FBox BoxOf(TConstArrayView<FVector3f> Points)
	{
		FBox Box(ForceInit);
		for (const FVector3f& Point : Points)
		{
			Box += FVector(Point);
		}
		return Box;
	}

	void BindTo(FNiagaraVariableAttributeBinding& Binding, const TCHAR* ParameterName)
	{
		Binding.SetValue(FName(ParameterName), FVersionedNiagaraEmitterBase(), ENiagaraRendererSourceDataMode::Particles);
	}

	void TestBounds(FAutomationTestBase& Test, const TCHAR* What, const FBox& Actual, const FBox& Expected)
	{
		if (Test.TestTrue(FString::Printf(TEXT("%s: the bounds are valid"), What), bool(Actual.IsValid)))
		{
			Test.TestEqual(FString::Printf(TEXT("%s: bounds min"), What), Actual.Min, Expected.Min, Tolerance);
			Test.TestEqual(FString::Printf(TEXT("%s: bounds max"), What), Actual.Max, Expected.Max, Tolerance);
		}
	}

	const TArray<FVector3f> DefaultPositions = { FVector3f(1000.0f, 0.0f, 0.0f), FVector3f(1100.0f, 50.0f, 20.0f) };
	const TArray<FVector3f> CustomPositions = { FVector3f(-500.0f, -20.0f, 10.0f), FVector3f(-400.0f, 30.0f, 40.0f) };
	// Values named like the data set name of a User parameter binding; they must never be read as a particle attribute
	const TArray<FVector3f> UserNamedPositions = { FVector3f(0.0f, 5000.0f, 0.0f), FVector3f(0.0f, 5100.0f, 0.0f) };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraBoundsCalculatorSpriteBindingTest, "Niagara.Editor.Renderers.BoundsCalculatorBindings.Sprite", UE::Niagara::BoundsCalculatorBindingTests::Private::TestFlags)

bool FNiagaraBoundsCalculatorSpriteBindingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::BoundsCalculatorBindingTests::Private;

	const TArray<FAttributeValues> Attributes =
	{
		{ FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Position")), DefaultPositions },
		{ FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), TEXT("MyPosition")), CustomPositions },
		{ FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), TEXT("User.MyPosition")), UserNamedPositions },
		{ FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec2Def(), TEXT("SpriteSize")), { FVector3f(2.0f, 2.0f, 0.0f), FVector3f(3.0f, 1.0f, 0.0f) } },
		{ FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec2Def(), TEXT("MySize")), { FVector3f(10.0f, 20.0f, 0.0f), FVector3f(40.0f, 15.0f, 0.0f) } },
		{ FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec2Def(), TEXT("User.MySize")), { FVector3f(900.0f, 900.0f, 0.0f), FVector3f(900.0f, 900.0f, 0.0f) } },
	};
	constexpr int32 NumInstances = 2;

	{
		TStrongObjectPtr<UNiagaraSpriteRendererProperties> Renderer(NewObject<UNiagaraSpriteRendererProperties>(GetTransientPackage(), NAME_None, RF_Transient));
		TestBounds(*this, TEXT("default bindings"), CalculateRendererBounds(Renderer.Get(), Attributes, NumInstances), BoxOf(DefaultPositions).ExpandBy(3.0));
	}

	{
		TStrongObjectPtr<UNiagaraSpriteRendererProperties> Renderer(NewObject<UNiagaraSpriteRendererProperties>(GetTransientPackage(), NAME_None, RF_Transient));
		BindTo(Renderer->PositionBinding, TEXT("Particles.MyPosition"));
		BindTo(Renderer->SpriteSizeBinding, TEXT("Particles.MySize"));
		TestBounds(*this, TEXT("custom particle bindings"), CalculateRendererBounds(Renderer.Get(), Attributes, NumInstances), BoxOf(CustomPositions).ExpandBy(40.0));
	}

	{
		// The parameter value isn't visible to the data set, so the calculator keeps reading the default attributes
		TStrongObjectPtr<UNiagaraSpriteRendererProperties> Renderer(NewObject<UNiagaraSpriteRendererProperties>(GetTransientPackage(), NAME_None, RF_Transient));
		BindTo(Renderer->PositionBinding, TEXT("User.MyPosition"));
		BindTo(Renderer->SpriteSizeBinding, TEXT("User.MySize"));
		TestBounds(*this, TEXT("user parameter bindings"), CalculateRendererBounds(Renderer.Get(), Attributes, NumInstances), BoxOf(DefaultPositions).ExpandBy(3.0));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraBoundsCalculatorMeshBindingTest, "Niagara.Editor.Renderers.BoundsCalculatorBindings.Mesh", UE::Niagara::BoundsCalculatorBindingTests::Private::TestFlags)

bool FNiagaraBoundsCalculatorMeshBindingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::BoundsCalculatorBindingTests::Private;

	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("The engine cube mesh loads"), Mesh))
	{
		return false;
	}
	const FBox MeshBox = Mesh->GetBounds().GetBox();
	const FVector MeshExtents = MeshBox.Max.GetAbs().ComponentMax(MeshBox.Min.GetAbs());

	const FVector3f DefaultMaxScale(1.0f, 1.0f, 1.0f);
	const FVector3f CustomMaxScale(2.0f, 3.0f, 1.0f);
	const TArray<FAttributeValues> Attributes =
	{
		{ FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Position")), DefaultPositions },
		{ FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), TEXT("MyPosition")), CustomPositions },
		{ FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Scale")), { DefaultMaxScale, FVector3f(0.5f, 0.5f, 0.5f) } },
		{ FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), TEXT("MyScale")), { FVector3f(2.0f, 1.0f, 1.0f), FVector3f(1.0f, 3.0f, 0.5f) } },
	};
	constexpr int32 NumInstances = 2;

	auto MakeRenderer = [Mesh]()
	{
		TStrongObjectPtr<UNiagaraMeshRendererProperties> Renderer(NewObject<UNiagaraMeshRendererProperties>(GetTransientPackage(), NAME_None, RF_Transient));
		Renderer->Meshes.Reset();
		Renderer->Meshes.AddDefaulted_GetRef().Mesh = Mesh;
		return Renderer;
	};

	{
		TStrongObjectPtr<UNiagaraMeshRendererProperties> Renderer = MakeRenderer();
		const double ExpectedExpansion = (MeshExtents * FVector(DefaultMaxScale)).Size();
		TestBounds(*this, TEXT("default bindings"), CalculateRendererBounds(Renderer.Get(), Attributes, NumInstances), BoxOf(DefaultPositions).ExpandBy(ExpectedExpansion));
	}

	{
		TStrongObjectPtr<UNiagaraMeshRendererProperties> Renderer = MakeRenderer();
		BindTo(Renderer->PositionBinding, TEXT("Particles.MyPosition"));
		BindTo(Renderer->ScaleBinding, TEXT("Particles.MyScale"));
		const double ExpectedExpansion = (MeshExtents * FVector(CustomMaxScale)).Size();
		TestBounds(*this, TEXT("custom particle bindings"), CalculateRendererBounds(Renderer.Get(), Attributes, NumInstances), BoxOf(CustomPositions).ExpandBy(ExpectedExpansion));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraBoundsCalculatorRibbonBindingTest, "Niagara.Editor.Renderers.BoundsCalculatorBindings.Ribbon", UE::Niagara::BoundsCalculatorBindingTests::Private::TestFlags)

bool FNiagaraBoundsCalculatorRibbonBindingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Niagara::BoundsCalculatorBindingTests::Private;

	const TArray<FAttributeValues> Attributes =
	{
		{ FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Position")), DefaultPositions },
		{ FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), TEXT("MyPosition")), CustomPositions },
		{ FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("RibbonWidth")), { FVector3f(4.0f, 0.0f, 0.0f), FVector3f(2.0f, 0.0f, 0.0f) } },
		{ FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("MyWidth")), { FVector3f(25.0f, 0.0f, 0.0f), FVector3f(60.0f, 0.0f, 0.0f) } },
	};
	constexpr int32 NumInstances = 2;

	{
		TStrongObjectPtr<UNiagaraRibbonRendererProperties> Renderer(NewObject<UNiagaraRibbonRendererProperties>(GetTransientPackage(), NAME_None, RF_Transient));
		TestBounds(*this, TEXT("default bindings"), CalculateRendererBounds(Renderer.Get(), Attributes, NumInstances), BoxOf(DefaultPositions).ExpandBy(4.0));
	}

	{
		TStrongObjectPtr<UNiagaraRibbonRendererProperties> Renderer(NewObject<UNiagaraRibbonRendererProperties>(GetTransientPackage(), NAME_None, RF_Transient));
		BindTo(Renderer->PositionBinding, TEXT("Particles.MyPosition"));
		BindTo(Renderer->RibbonWidthBinding, TEXT("Particles.MyWidth"));
		TestBounds(*this, TEXT("custom particle bindings"), CalculateRendererBounds(Renderer.Get(), Attributes, NumInstances), BoxOf(CustomPositions).ExpandBy(60.0));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraBoundsCalculatorSimulatedBindingTest, "Niagara.Editor.Renderers.BoundsCalculatorBindings.Simulated", UE::Niagara::BoundsCalculatorBindingTests::Private::TestFlags)

// Runs a CPU emitter whose sprites are placed by an attribute far from Position, so dynamic bounds built from Position miss them.
bool FNiagaraBoundsCalculatorSimulatedBindingTest::RunTest(const FString& Parameters)
{
	const FVector3f Offset(10000.0f, 0.0f, 0.0f);

	UNiagaraEmitter* Template = LoadObject<UNiagaraEmitter>(nullptr, TEXT("/Niagara/DefaultAssets/Templates/Emitters/Fountain.Fountain"));
	UWorld* World = GEditor != nullptr ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!TestNotNull(TEXT("fountain template"), Template) || !TestNotNull(TEXT("editor world"), World))
	{
		return false;
	}

	TStrongObjectPtr<UNiagaraEmitter> Emitter(CastChecked<UNiagaraEmitter>(StaticDuplicateObject(Template, GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional)));
	FVersionedNiagaraEmitterData* EmitterData = Emitter->GetLatestEmitterData();
	EmitterData->SimTarget = ENiagaraSimTarget::CPUSim;
	EmitterData->CalculateBoundsMode = ENiagaraEmitterCalculateBoundMode::Dynamic;

	UE::Niagara::AssetOperations::FCodeModuleDefinition Definition;
	Definition.Inputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Particles.Position")), TEXT("Pos") });
	Definition.Outputs.Add({ FNiagaraVariableBase(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Particles.MyPosition")), TEXT("OutPos") });
	Definition.Code = FString::Printf(TEXT("OutPos = Pos + float3(%f, %f, %f);"), Offset.X, Offset.Y, Offset.Z);
	TStrongObjectPtr<UNiagaraScript> Module(NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional));
	Module->Usage = ENiagaraScriptUsage::Module;
	UNiagaraScriptSource* ModuleSource = NewObject<UNiagaraScriptSource>(Module.Get(), NAME_None, RF_Transactional);
	ModuleSource->NodeGraph = NewObject<UNiagaraGraph>(ModuleSource, NAME_None, RF_Transactional);
	Module->SetLatestSource(ModuleSource);
	UE::Niagara::AssetOperations::BuildCodeModuleGraph(*ModuleSource->NodeGraph, Definition);

	// Last in both stacks, so the attribute follows Position from the frame a particle spawns
	UNiagaraScriptSource* EmitterSource = Cast<UNiagaraScriptSource>(EmitterData->GraphSource);
	for (ENiagaraScriptUsage Usage : { ENiagaraScriptUsage::ParticleSpawnScript, ENiagaraScriptUsage::ParticleUpdateScript })
	{
		UNiagaraNodeOutput* OutputNode = EmitterSource != nullptr ? EmitterSource->NodeGraph->FindOutputNode(Usage, FGuid()) : nullptr;
		if (!TestNotNull(TEXT("particle stack"), OutputNode) || !TestNotNull(TEXT("module added"), FNiagaraStackGraphUtilities::AddScriptModuleToStack(Module.Get(), *OutputNode)))
		{
			return false;
		}
	}

	int32 NumSpriteRenderers = 0;
	for (UNiagaraRendererProperties* Renderer : EmitterData->GetRenderers())
	{
		if (UNiagaraSpriteRendererProperties* SpriteRenderer = Cast<UNiagaraSpriteRendererProperties>(Renderer))
		{
			UE::Niagara::BoundsCalculatorBindingTests::Private::BindTo(SpriteRenderer->PositionBinding, TEXT("Particles.MyPosition"));
			++NumSpriteRenderers;
		}
	}
	if (!TestTrue(TEXT("the template has a sprite renderer"), NumSpriteRenderers > 0))
	{
		return false;
	}

	TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Emitter.Get()));
	System->RequestCompile(true);
	System->WaitForCompilationComplete(true, false);
	const FName EmitterName = System->GetEmitterHandle(0).GetName();

	UNiagaraComponent* Component = UNiagaraFunctionLibrary::SpawnSystemAtLocation(World, System.Get(), FVector::ZeroVector, FRotator::ZeroRotator, FVector::OneVector, false, true, ENCPoolMethod::None, false);
	if (!TestNotNull(TEXT("component spawned"), Component))
	{
		return false;
	}

	TArray<FVector> BoundPositions;
	int32 NumChecked = 0;
	int32 NumOutside = 0;
	int32 NumFramesAwayFromAttribute = 0;
	FBox LastBounds(ForceInit);
	for (int32 Frame = 0; Frame < 30; ++Frame)
	{
		UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
		UNiagaraSimCache* CapturedCache = nullptr;
		if (!UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) || CapturedCache == nullptr)
		{
			continue;
		}

		// Each frame's particles are checked against the bounds computed from that same frame
		BoundPositions.Reset();
		CapturedCache->ReadPositionAttribute(BoundPositions, TEXT("MyPosition"), EmitterName);
		FNiagaraSystemInstanceControllerPtr Controller = Component->GetSystemInstanceController();
		const FBox Bounds = Controller.IsValid() ? Controller->GetLocalBounds() : FBox(ForceInit);
		if (BoundPositions.Num() == 0)
		{
			continue;
		}

		if (!Bounds.IsValid)
		{
			AddError(FString::Printf(TEXT("Frame %d has %d particles but no bounds"), Frame, BoundPositions.Num()));
			continue;
		}
		LastBounds = Bounds;
		NumChecked += BoundPositions.Num();
		// Bounds built from Position would sit around the origin, away from where the sprites are drawn
		if (Bounds.Min.X <= Offset.X * 0.5f && NumFramesAwayFromAttribute++ < 4)
		{
			AddError(FString::Printf(TEXT("Frame %d: the bounds %s do not follow the bound attribute"), Frame, *Bounds.ToString()));
		}
		for (const FVector& Position : BoundPositions)
		{
			if (!Bounds.IsInsideOrOn(Position) && NumOutside++ < 4)
			{
				AddError(FString::Printf(TEXT("Frame %d: a particle at %s is outside the bounds %s"), Frame, *Position.ToString(), *Bounds.ToString()));
			}
		}
	}
	Component->DestroyComponent();
	System->KillAllActiveCompilations();

	TestTrue(FString::Printf(TEXT("particles were captured (%d)"), NumChecked), NumChecked > 0);
	TestEqual(TEXT("every rendered particle is inside its frame's bounds"), NumOutside, 0);
	TestEqual(TEXT("every frame's bounds follow the bound attribute"), NumFramesAwayFromAttribute, 0);
	AddInfo(FString::Printf(TEXT("Checked %d particle samples; last bounds %s"), NumChecked, *LastBounds.ToString()));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
