// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionDoubleVectorParameter.h"
#include "Materials/MaterialExpressionFontSampleParameter.h"
#include "Materials/MaterialExpressionMaterialAttributeLayers.h"
#include "Materials/MaterialExpressionMaterialCacheFieldParameter.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionRuntimeVirtualTextureSampleParameter.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSparseVolumeTextureSample.h"
#include "Materials/MaterialExpressionStaticBoolParameter.h"
#include "Materials/MaterialExpressionStaticComponentMaskParameter.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialExpressionTextureCollectionParameter.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionBuildData.h"
#include "Materials/MaterialFunctionMaterialLayer.h"
#include "Materials/MaterialInstanceBuildData.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#include "Materials/MaterialInterfaceEditorEvents.h"
#include "Materials/MaterialInterfaceEditorOnlyData.h"
#include "Misc/ScopeExit.h"
#include "StaticParameterSet.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

/**
 * UMaterialInstance::UpdateParameters keeps the overrides of an instance matched to the parameters of its base material: by the
 * guid of the parameter's expression, which follows a rename, or by name for an override that has no guid yet. It also moves the
 * overrides of layers when the parent adds or removes one below them.
 */
namespace MaterialInstanceParameterUpdateTests
{
	static const FName OldName(TEXT("ParameterUpdateTest_Old"));
	static const FName NewName(TEXT("ParameterUpdateTest_New"));
	static const FName UnknownName(TEXT("ParameterUpdateTest_Unknown"));

	template <typename ExpressionType>
	static ExpressionType* AddExpression(UMaterial& Material)
	{
		ExpressionType* Expression = NewObject<ExpressionType>(&Material);
		Material.GetEditorOnlyData()->ExpressionCollection.Expressions.Add(Expression);
		Expression->Material = &Material;
		return Expression;
	}

	static UMaterialExpressionScalarParameter* AddScalarParameter(UMaterialFunction& Function, FName Name)
	{
		UMaterialExpressionScalarParameter* Expression = NewObject<UMaterialExpressionScalarParameter>(&Function);
		Function.GetPartial<FMaterialFunctionBuildData>().GetExpressionCollection().AddExpression(Expression);
		Expression->Function = &Function;
		Expression->ParameterName = Name;
		Expression->ExpressionGUID = FGuid::NewGuid();
		return Expression;
	}

	static UMaterialExpressionScalarParameter* AddScalarParameter(UMaterial& Material, FName Name, const FGuid& Guid)
	{
		UMaterialExpressionScalarParameter* Expression = AddExpression<UMaterialExpressionScalarParameter>(Material);
		Expression->ParameterName = Name;
		Expression->ExpressionGUID = Guid;
		return Expression;
	}

	static TStrongObjectPtr<UMaterial> CreateMaterial()
	{
		return TStrongObjectPtr<UMaterial>(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
	}

	static TStrongObjectPtr<UMaterialInstanceConstant> CreateInstance(UMaterialInterface& Parent)
	{
		TStrongObjectPtr<UMaterialInstanceConstant> Instance(NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient));
		Instance->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(&Parent);
		return Instance;
	}

	// UMaterialInstance::UpdateParameters is protected. This is what it calls.
	static bool UpdateParameters(UMaterialInstance& Instance)
	{
		return Instance.GetPartial<FMaterialInterfaceEditorEvents>().UpdateParameters();
	}

	// The cached data has no parameter with this name in a layer when the parameter is in the material or in a function it calls, so
	// the override is searched for in the expressions, by name only.
	static FMaterialParameterInfo ByNameSearchKey(FName Name)
	{
		return FMaterialParameterInfo(Name, LayerParameter, 0);
	}

	static FScalarParameterValue& AddScalarOverride(UMaterialInstance& Instance, const FMaterialParameterInfo& Info, const FGuid& Guid)
	{
		FScalarParameterValue& Override = Instance.ScalarParameterValues.AddDefaulted_GetRef();
		Override.ParameterInfo = Info;
		Override.ExpressionGUID = Guid;
		return Override;
	}

	// The property is private, and the public setters check the overrides against the base material.
	static FStaticParameterSetRuntimeData& GetStaticParametersRuntime(UMaterialInstance& Instance)
	{
		const FStructProperty* Property = FindFProperty<FStructProperty>(UMaterialInstance::StaticClass(), TEXT("StaticParametersRuntime"));
		check(Property && Property->Struct == FStaticParameterSetRuntimeData::StaticStruct());
		return *Property->ContainerPtrToValuePtr<FStaticParameterSetRuntimeData>(&Instance);
	}

	/**
	 * Renames a parameter of ExpressionType in the base material and expects its override in the array GetOverrides returns to follow,
	 * through a parent instance. Overrides without a guid get the one of the parameter with their name, and one that matches nothing stays.
	 */
	template <typename ExpressionType, typename GetOverridesType>
	static void CheckParameterType(FAutomationTestBase& Test, const TCHAR* Type, GetOverridesType&& GetOverrides)
	{
		const TStrongObjectPtr<UMaterial> Material = CreateMaterial();
		const TStrongObjectPtr<UMaterialInstanceConstant> Parent = CreateInstance(*Material);
		const TStrongObjectPtr<UMaterialInstanceConstant> Instance = CreateInstance(*Parent);

		ExpressionType* Expression = AddExpression<ExpressionType>(*Material);
		Expression->ParameterName = NewName;
		Expression->ExpressionGUID = FGuid::NewGuid();
		Material->UpdateCachedExpressionData();

		auto& Overrides = GetOverrides(*Instance);
		Overrides.SetNum(4);
		Overrides[0].ParameterInfo = FMaterialParameterInfo(OldName);
		Overrides[0].ExpressionGUID = Expression->ExpressionGUID;
		Overrides[1].ParameterInfo = FMaterialParameterInfo(NewName);
		Overrides[1].ExpressionGUID = FGuid();
		Overrides[2].ParameterInfo = ByNameSearchKey(NewName);
		Overrides[2].ExpressionGUID = FGuid();
		const FGuid UnknownGuid = FGuid::NewGuid();
		Overrides[3].ParameterInfo = FMaterialParameterInfo(UnknownName);
		Overrides[3].ExpressionGUID = UnknownGuid;

		Test.TestTrue(FString::Printf(TEXT("%s: the overrides are updated"), Type), UpdateParameters(*Instance));
		Test.TestEqual(FString::Printf(TEXT("%s: an override follows a renamed parameter"), Type), Overrides[0].ParameterInfo.Name, NewName);
		Test.TestEqual(FString::Printf(TEXT("%s: a renamed override keeps its guid"), Type), Overrides[0].ExpressionGUID, Expression->ExpressionGUID);
		Test.TestEqual(FString::Printf(TEXT("%s: an override without a guid gets the one in the cached data"), Type), Overrides[1].ExpressionGUID, Expression->ExpressionGUID);
		Test.TestEqual(FString::Printf(TEXT("%s: an override without a guid gets the one of the expression with its name"), Type), Overrides[2].ExpressionGUID, Expression->ExpressionGUID);
		Test.TestEqual(FString::Printf(TEXT("%s: an override that matches no parameter keeps its name"), Type), Overrides[3].ParameterInfo.Name, UnknownName);
		Test.TestEqual(FString::Printf(TEXT("%s: an override that matches no parameter keeps its guid"), Type), Overrides[3].ExpressionGUID, UnknownGuid);
		Test.TestFalse(FString::Printf(TEXT("%s: updated overrides have nothing more to update"), Type), UpdateParameters(*Instance));
	}

	static void CheckAllParameterTypes(FAutomationTestBase& Test)
	{
		CheckParameterType<UMaterialExpressionScalarParameter>(Test, TEXT("Scalar"), [](UMaterialInstance& Instance) -> auto& { return Instance.ScalarParameterValues; });
		CheckParameterType<UMaterialExpressionVectorParameter>(Test, TEXT("Vector"), [](UMaterialInstance& Instance) -> auto& { return Instance.VectorParameterValues; });
		CheckParameterType<UMaterialExpressionDoubleVectorParameter>(Test, TEXT("Double vector"), [](UMaterialInstance& Instance) -> auto& { return Instance.DoubleVectorParameterValues; });
		CheckParameterType<UMaterialExpressionTextureSampleParameter2D>(Test, TEXT("Texture"), [](UMaterialInstance& Instance) -> auto& { return Instance.TextureParameterValues; });
		CheckParameterType<UMaterialExpressionTextureCollectionParameter>(Test, TEXT("Texture collection"), [](UMaterialInstance& Instance) -> auto& { return Instance.TextureCollectionParameterValues; });
		CheckParameterType<UMaterialExpressionCollectionParameter>(Test, TEXT("Parameter collection"), [](UMaterialInstance& Instance) -> auto& { return Instance.ParameterCollectionParameterValues; });
		CheckParameterType<UMaterialExpressionRuntimeVirtualTextureSampleParameter>(Test, TEXT("Runtime virtual texture"), [](UMaterialInstance& Instance) -> auto& { return Instance.RuntimeVirtualTextureParameterValues; });
		CheckParameterType<UMaterialExpressionSparseVolumeTextureSampleParameter>(Test, TEXT("Sparse volume texture"), [](UMaterialInstance& Instance) -> auto& { return Instance.SparseVolumeTextureParameterValues; });
		CheckParameterType<UMaterialExpressionSubstrateToonProfileParameter>(Test, TEXT("Toon profile"), [](UMaterialInstance& Instance) -> auto& { return Instance.ToonProfileParameterValues; });
		CheckParameterType<UMaterialExpressionMaterialCacheFieldParameter>(Test, TEXT("Material cache field"), [](UMaterialInstance& Instance) -> auto& { return Instance.MaterialCacheFieldParameterValues; });
		CheckParameterType<UMaterialExpressionFontSampleParameter>(Test, TEXT("Font"), [](UMaterialInstance& Instance) -> auto& { return Instance.FontParameterValues; });
		CheckParameterType<UMaterialExpressionStaticBoolParameter>(Test, TEXT("Static switch"), [](UMaterialInstance& Instance) -> auto& { return GetStaticParametersRuntime(Instance).StaticSwitchParameters; });
		CheckParameterType<UMaterialExpressionStaticComponentMaskParameter>(Test, TEXT("Static component mask"), [](UMaterialInstance& Instance) -> auto& { return Instance.GetEditorOnlyData()->StaticParameters.StaticComponentMaskParameters; });
	}

	// Two parameters with one guid, which copied expressions can have: the override keeps the one with its name, else takes the first.
	static void CheckDuplicatedGuid(FAutomationTestBase& Test)
	{
		const TStrongObjectPtr<UMaterial> Material = CreateMaterial();
		const TStrongObjectPtr<UMaterialInstanceConstant> Instance = CreateInstance(*Material);
		const FGuid Guid = FGuid::NewGuid();
		const FName First(TEXT("ParameterUpdateTest_First"));
		const FName Second(TEXT("ParameterUpdateTest_Second"));
		AddScalarParameter(*Material, First, Guid);
		AddScalarParameter(*Material, Second, Guid);
		Material->UpdateCachedExpressionData();

		AddScalarOverride(*Instance, FMaterialParameterInfo(Second), Guid);
		Test.TestFalse(TEXT("An override with the name of one of two parameters with its guid is not updated"), UpdateParameters(*Instance));
		Test.TestEqual(TEXT("It keeps its name"), Instance->ScalarParameterValues[0].ParameterInfo.Name, Second);

		AddScalarOverride(*Instance, FMaterialParameterInfo(OldName), Guid);
		Test.TestTrue(TEXT("An override with the name of neither is updated"), UpdateParameters(*Instance));
		Test.TestEqual(TEXT("It takes the name of the first"), Instance->ScalarParameterValues[1].ParameterInfo.Name, First);
	}

	static void CheckWithGuidIndex(FAutomationTestBase& Test, bool bEnabled)
	{
		IConsoleVariable* LookupCache = IConsoleManager::Get().FindConsoleVariable(TEXT("cook.MICParameterLookupCache"));
		IConsoleVariable* MinWork = IConsoleManager::Get().FindConsoleVariable(TEXT("cook.MICParameterLookupCache.MinWork"));
		if (!LookupCache || !MinWork)
		{
			Test.AddError(TEXT("The console variables of the guid index are missing, which a cook can set."));
			return;
		}
		const bool bOldLookupCache = LookupCache->GetBool();
		const int32 OldMinWork = MinWork->GetInt();
		ON_SCOPE_EXIT
		{
			LookupCache->SetWithCurrentPriority(bOldLookupCache);
			MinWork->SetWithCurrentPriority(OldMinWork);
		};
		LookupCache->SetWithCurrentPriority(bEnabled);
		MinWork->SetWithCurrentPriority(1);

		CheckAllParameterTypes(Test);
		CheckDuplicatedGuid(Test);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialInstanceParameterUpdateTypesTest,
	"System.Engine.Materials.InstanceParameterUpdate.Types",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialInstanceParameterUpdateTypesTest::RunTest(const FString& Parameters)
{
	MaterialInstanceParameterUpdateTests::CheckWithGuidIndex(*this, false);
	return true;
}

// The guid index that a cook can enable must give the same results as the scan it replaces.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialInstanceParameterUpdateGuidIndexTest,
	"System.Engine.Materials.InstanceParameterUpdate.GuidIndex",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialInstanceParameterUpdateGuidIndexTest::RunTest(const FString& Parameters)
{
	MaterialInstanceParameterUpdateTests::CheckWithGuidIndex(*this, true);
	return true;
}

// An override without a guid finds the parameter with its name wherever the base material has it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialInstanceParameterUpdateByNameTest,
	"System.Engine.Materials.InstanceParameterUpdate.ByName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialInstanceParameterUpdateByNameTest::RunTest(const FString& Parameters)
{
	using namespace MaterialInstanceParameterUpdateTests;

	const FName InFunction(TEXT("ParameterUpdateTest_InFunction"));
	const FName InLayer(TEXT("ParameterUpdateTest_InLayer"));
	const FName InMaterial(TEXT("ParameterUpdateTest_InMaterial"));
	const FName InBoth(TEXT("ParameterUpdateTest_InMaterialAndLayer"));

	const TStrongObjectPtr<UMaterialFunction> Function(NewObject<UMaterialFunction>(GetTransientPackage(), NAME_None, RF_Transient));
	const UMaterialExpressionScalarParameter* FunctionParameter = AddScalarParameter(*Function, InFunction);
	const TStrongObjectPtr<UMaterialFunctionMaterialLayer> Layer(NewObject<UMaterialFunctionMaterialLayer>(GetTransientPackage(), NAME_None, RF_Transient));
	Layer->SetMaterialFunctionUsage(EMaterialFunctionUsage::MaterialLayer);
	const UMaterialExpressionScalarParameter* LayerParameterExpression = AddScalarParameter(*Layer, InLayer);
	const UMaterialExpressionScalarParameter* LayerParameterInBoth = AddScalarParameter(*Layer, InBoth);

	const TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	// The search of the expressions finds this one first.
	AddScalarParameter(*Material, InBoth, FGuid::NewGuid());
	// An expression whose class is missing. The parameters after it must still be found.
	Material->GetEditorOnlyData()->ExpressionCollection.Expressions.Add(nullptr);
	AddExpression<UMaterialExpressionMaterialFunctionCall>(*Material)->MaterialFunction = Function.Get();
	UMaterialExpressionMaterialAttributeLayers* Layers = AddExpression<UMaterialExpressionMaterialAttributeLayers>(*Material);
	Layers->DefaultLayers.Layers[0] = Layer.Get();
	const UMaterialExpressionScalarParameter* MaterialParameter = AddScalarParameter(*Material, InMaterial, FGuid::NewGuid());
	Material->UpdateCachedExpressionData();

	const TStrongObjectPtr<UMaterialInstanceConstant> Instance = CreateInstance(*Material);
	AddScalarOverride(*Instance, ByNameSearchKey(InFunction), FGuid());
	AddScalarOverride(*Instance, FMaterialParameterInfo(InLayer), FGuid());
	AddScalarOverride(*Instance, ByNameSearchKey(InMaterial), FGuid());
	AddScalarOverride(*Instance, FMaterialParameterInfo(UnknownName), FGuid());
	AddScalarOverride(*Instance, FMaterialParameterInfo(InBoth, LayerParameter, 0), FGuid());

	TestTrue(TEXT("The overrides are updated"), UpdateParameters(*Instance));
	TestEqual(TEXT("A parameter in a function is found"), Instance->ScalarParameterValues[0].ExpressionGUID, FunctionParameter->ExpressionGUID);
	TestEqual(TEXT("A parameter in a layer is found"), Instance->ScalarParameterValues[1].ExpressionGUID, LayerParameterExpression->ExpressionGUID);
	TestEqual(TEXT("A parameter after an expression whose class is missing is found"), Instance->ScalarParameterValues[2].ExpressionGUID, MaterialParameter->ExpressionGUID);
	TestFalse(TEXT("A name that no parameter has gives no guid"), Instance->ScalarParameterValues[3].ExpressionGUID.IsValid());
	TestEqual(TEXT("An override of a layer's parameter gets the one of the layer, not the one of the material with the same name"), Instance->ScalarParameterValues[4].ExpressionGUID, LayerParameterInBoth->ExpressionGUID);
	return true;
}

// The overrides of a layer move with it when the parent removes a layer below it, and the overrides of the removed layer go away.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialInstanceParameterUpdateLayersTest,
	"System.Engine.Materials.InstanceParameterUpdate.Layers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialInstanceParameterUpdateLayersTest::RunTest(const FString& Parameters)
{
	using namespace MaterialInstanceParameterUpdateTests;

	const TStrongObjectPtr<UMaterialFunctionMaterialLayer> Layer(NewObject<UMaterialFunctionMaterialLayer>(GetTransientPackage(), NAME_None, RF_Transient));
	Layer->SetMaterialFunctionUsage(EMaterialFunctionUsage::MaterialLayer);
	FMaterialLayersFunctions Stack;
	Stack.AddDefaultBackgroundLayer();
	Stack.AppendBlendedLayer();
	Stack.AppendBlendedLayer();
	for (TObjectPtr<UMaterialFunctionInterface>& LayerFunction : Stack.Layers)
	{
		LayerFunction = Layer.Get();
	}

	const TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	const TStrongObjectPtr<UMaterialInstanceConstant> Parent = CreateInstance(*Material);
	Parent->GetPartial<FMaterialInstanceBuildData>().SetMaterialLayers(Stack);
	Parent->UpdateCachedData();

	const TStrongObjectPtr<UMaterialInstanceConstant> Child = CreateInstance(*Parent);
	FMaterialLayersFunctions ChildStack = Stack;
	for (EMaterialLayerLinkState& LinkState : ChildStack.EditorOnly.LayerLinkStates)
	{
		LinkState = EMaterialLayerLinkState::LinkedToParent;
	}
	// An instance stores no layers when they match those of its parent, so the child has one of its own.
	ChildStack.Layers[ChildStack.AppendBlendedLayer()] = Layer.Get();
	Child->GetPartial<FMaterialInstanceBuildData>().SetMaterialLayers(ChildStack);
	Child->UpdateCachedData();
	TestFalse(TEXT("A child with every layer of its parent has nothing to update"), UpdateParameters(*Child));

	AddScalarOverride(*Child, FMaterialParameterInfo(NewName, LayerParameter, 2), FGuid()).ParameterValue = 0.25f;
	AddScalarOverride(*Child, FMaterialParameterInfo(NewName), FGuid());
	AddScalarOverride(*Child, FMaterialParameterInfo(NewName, LayerParameter, 1), FGuid());
	Stack.RemoveBlendedLayerAt(1);
	Parent->GetPartial<FMaterialInstanceBuildData>().SetMaterialLayers(Stack);
	Parent->UpdateCachedData();
	ChildStack.RemoveBlendedLayerAt(1);

	TestTrue(TEXT("A child follows its parent when that removes a layer"), UpdateParameters(*Child));
	TestEqual(TEXT("The child keeps its other layers"), Child->GetEditorOnlyData()->StaticParameters.MaterialLayers.LayerGuids, ChildStack.EditorOnly.LayerGuids);
	if (TestEqual(TEXT("Only the override of the removed layer is gone"), Child->ScalarParameterValues.Num(), 2))
	{
		TestEqual(TEXT("The override of a layer moves with it"), Child->ScalarParameterValues[0].ParameterInfo, FMaterialParameterInfo(NewName, LayerParameter, 1));
		TestEqual(TEXT("It keeps its value"), Child->ScalarParameterValues[0].ParameterValue, 0.25f);
		TestEqual(TEXT("An override that is not of a layer stays"), Child->ScalarParameterValues[1].ParameterInfo, FMaterialParameterInfo(NewName));
	}
	TestFalse(TEXT("A child that follows its parent has nothing more to update"), UpdateParameters(*Child));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
