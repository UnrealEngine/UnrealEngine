// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The update of the overrides of a material instance from its base material and its parent, in a process without Engine.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

#include "Async/Async.h"
#include "CoreGlobals.h"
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
#include "Materials/MaterialFunctionEditorOnlyData.h"
#include "Materials/MaterialFunctionMaterialLayer.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInterfaceEditorEvents.h"
#include "Materials/MaterialInterfaceEditorOnlyData.h"
#include "Misc/ScopeExit.h"
#include "StaticParameterSet.h"
#include "Templates/UnrealTemplate.h"
#include "TestHarness.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Package.h"
#include "UObject/PackageReload.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

namespace UE::MaterialBuild::Tests::MaterialInstanceEditorEvents
{

static const FName OldName(TEXT("OldName"));
static const FName NewName(TEXT("NewName"));

template <typename ExpressionType>
static ExpressionType* AddExpression(UMaterial& Material)
{
	ExpressionType* Expression = NewObject<ExpressionType>(&Material);
	Material.GetEditorOnlyData()->ExpressionCollection.Expressions.Add(Expression);
	Expression->Material = &Material;
	return Expression;
}

template <typename ExpressionType>
static ExpressionType* AddParameter(UMaterial& Material, FName Name)
{
	ExpressionType* Expression = AddExpression<ExpressionType>(Material);
	Expression->ParameterName = Name;
	Expression->ExpressionGUID = FGuid::NewGuid();
	return Expression;
}

static TStrongObjectPtr<UMaterial> CreateMaterial()
{
	return TStrongObjectPtr<UMaterial>(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
}

static TStrongObjectPtr<UMaterialInstanceConstant> CreateInstance(UMaterialInterface& Parent)
{
	TStrongObjectPtr<UMaterialInstanceConstant> Instance(NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient));
	Instance->Parent = &Parent;
	return Instance;
}

static bool UpdateParameters(UMaterialInstance& Instance)
{
	return Instance.GetPartial<FMaterialInterfaceEditorEvents>().UpdateParameters();
}

static void AddScalarOverride(UMaterialInstance& Instance, const FMaterialParameterInfo& Info, const FGuid& Guid = FGuid())
{
	FScalarParameterValue& Override = Instance.ScalarParameterValues.AddDefaulted_GetRef();
	Override.ParameterInfo = Info;
	Override.ExpressionGUID = Guid;
}

// The property is private.
static FStaticParameterSetRuntimeData& GetStaticParametersRuntime(UMaterialInstance& Instance)
{
	const FStructProperty* Property = FindFProperty<FStructProperty>(UMaterialInstance::StaticClass(), TEXT("StaticParametersRuntime"));
	check(Property && Property->Struct == FStaticParameterSetRuntimeData::StaticStruct());
	return *Property->ContainerPtrToValuePtr<FStaticParameterSetRuntimeData>(&Instance);
}

static void SetLayers(UMaterialInstance& Instance, const FMaterialLayersFunctions& Layers)
{
	FStaticParameterSetRuntimeData& Runtime = GetStaticParametersRuntime(Instance);
	Runtime.bHasMaterialLayers = true;
	Runtime.MaterialLayers = Layers.GetRuntime();
	Instance.GetEditorOnlyData()->StaticParameters.MaterialLayers = Layers.EditorOnly;
}

// Renames a parameter of ExpressionType in the base material. The override in the array GetOverrides returns follows it.
template <typename ExpressionType, typename GetOverridesType>
static void CheckRename(const char* Type, GetOverridesType&& GetOverrides)
{
	INFO(Type);
	const TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	const TStrongObjectPtr<UMaterialInstanceConstant> Parent = CreateInstance(*Material);
	const TStrongObjectPtr<UMaterialInstanceConstant> Instance = CreateInstance(*Parent);
	const ExpressionType* Expression = AddParameter<ExpressionType>(*Material, NewName);
	Material->UpdateCachedExpressionData();

	auto& Overrides = GetOverrides(*Instance);
	Overrides.SetNum(1);
	Overrides[0].ParameterInfo = FMaterialParameterInfo(OldName);
	Overrides[0].ExpressionGUID = Expression->ExpressionGUID;

	CHECK(UpdateParameters(*Instance));
	CHECK(Overrides[0].ParameterInfo.Name == NewName);
	CHECK_FALSE(UpdateParameters(*Instance));
}

// An override must follow its renamed parameter, or the instance uses the value of its parent.
TEST_CASE("MaterialBuild::MaterialInstanceEditorEvents::Overrides of every parameter type follow a renamed parameter", "[MaterialBuild][MaterialInstance]")
{
	CheckRename<UMaterialExpressionScalarParameter>("Scalar", [](UMaterialInstance& Instance) -> auto& { return Instance.ScalarParameterValues; });
	CheckRename<UMaterialExpressionVectorParameter>("Vector", [](UMaterialInstance& Instance) -> auto& { return Instance.VectorParameterValues; });
	CheckRename<UMaterialExpressionDoubleVectorParameter>("Double vector", [](UMaterialInstance& Instance) -> auto& { return Instance.DoubleVectorParameterValues; });
	CheckRename<UMaterialExpressionTextureSampleParameter2D>("Texture", [](UMaterialInstance& Instance) -> auto& { return Instance.TextureParameterValues; });
	CheckRename<UMaterialExpressionTextureCollectionParameter>("Texture collection", [](UMaterialInstance& Instance) -> auto& { return Instance.TextureCollectionParameterValues; });
	CheckRename<UMaterialExpressionCollectionParameter>("Parameter collection", [](UMaterialInstance& Instance) -> auto& { return Instance.ParameterCollectionParameterValues; });
	CheckRename<UMaterialExpressionRuntimeVirtualTextureSampleParameter>("Runtime virtual texture", [](UMaterialInstance& Instance) -> auto& { return Instance.RuntimeVirtualTextureParameterValues; });
	CheckRename<UMaterialExpressionSparseVolumeTextureSampleParameter>("Sparse volume texture", [](UMaterialInstance& Instance) -> auto& { return Instance.SparseVolumeTextureParameterValues; });
	CheckRename<UMaterialExpressionSubstrateToonProfileParameter>("Toon profile", [](UMaterialInstance& Instance) -> auto& { return Instance.ToonProfileParameterValues; });
	CheckRename<UMaterialExpressionMaterialCacheFieldParameter>("Material cache field", [](UMaterialInstance& Instance) -> auto& { return Instance.MaterialCacheFieldParameterValues; });
	CheckRename<UMaterialExpressionFontSampleParameter>("Font", [](UMaterialInstance& Instance) -> auto& { return Instance.FontParameterValues; });
	CheckRename<UMaterialExpressionStaticBoolParameter>("Static switch", [](UMaterialInstance& Instance) -> auto& { return GetStaticParametersRuntime(Instance).StaticSwitchParameters; });
	CheckRename<UMaterialExpressionStaticComponentMaskParameter>("Static component mask", [](UMaterialInstance& Instance) -> auto& { return Instance.GetEditorOnlyData()->StaticParameters.StaticComponentMaskParameters; });
}

TEST_CASE("MaterialBuild::MaterialInstanceEditorEvents::An override without a guid finds its parameter by name in the editor and in a cook", "[MaterialBuild][MaterialInstance]")
{
	const TStrongObjectPtr<UMaterialFunction> Function(NewObject<UMaterialFunction>(GetTransientPackage(), NAME_None, RF_Transient));
	UMaterialExpressionScalarParameter* InFunction = NewObject<UMaterialExpressionScalarParameter>(Function.Get());
	InFunction->Function = Function.Get();
	InFunction->ParameterName = TEXT("InFunction");
	InFunction->ExpressionGUID = FGuid::NewGuid();
	Function->GetEditorOnlyData()->ExpressionCollection.AddExpression(InFunction);

	const TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	// An expression whose class is missing. The parameters after it must still be found.
	Material->GetEditorOnlyData()->ExpressionCollection.Expressions.Add(nullptr);
	AddExpression<UMaterialExpressionMaterialFunctionCall>(*Material)->MaterialFunction = Function.Get();
	const UMaterialExpressionScalarParameter* InMaterial = AddParameter<UMaterialExpressionScalarParameter>(*Material, TEXT("InMaterial"));
	Material->UpdateCachedExpressionData();

	// The cached data has no such parameters of a layer, so these are searched for in the expressions, by name only.
	const TStrongObjectPtr<UMaterialInstanceConstant> Instance = CreateInstance(*Material);
	AddScalarOverride(*Instance, FMaterialParameterInfo(TEXT("InFunction"), LayerParameter, 0));
	AddScalarOverride(*Instance, FMaterialParameterInfo(TEXT("InMaterial"), LayerParameter, 0));
	AddScalarOverride(*Instance, FMaterialParameterInfo(TEXT("InNeither")));

	// A process that neither edits nor cooks leaves these overrides as they are.
	{
		TGuardValue<bool> EditorGuard(GIsEditor, false);
		TGuardValue<bool> CookGuard(PRIVATE_GIsRunningCookCommandlet, false);
		CHECK_FALSE(UpdateParameters(*Instance));
		CHECK_FALSE(Instance->ScalarParameterValues[1].ExpressionGUID.IsValid());
	}

	// A cooker without Engine is no editor, but must find the guids one with Engine finds.
	{
		TGuardValue<bool> EditorGuard(GIsEditor, false);
		TGuardValue<bool> CookGuard(PRIVATE_GIsRunningCookCommandlet, true);
		CHECK(UpdateParameters(*Instance));
		CHECK(Instance->ScalarParameterValues[0].ExpressionGUID == InFunction->ExpressionGUID);
		CHECK(Instance->ScalarParameterValues[1].ExpressionGUID == InMaterial->ExpressionGUID);
		CHECK_FALSE(Instance->ScalarParameterValues[2].ExpressionGUID.IsValid());
		Instance->ScalarParameterValues[0].ExpressionGUID.Invalidate();
		Instance->ScalarParameterValues[1].ExpressionGUID.Invalidate();
	}

	TGuardValue<bool> EditorGuard(GIsEditor, true);
	TGuardValue<bool> CookGuard(PRIVATE_GIsRunningCookCommandlet, false);
	CHECK(UpdateParameters(*Instance));
	CHECK(Instance->ScalarParameterValues[0].ExpressionGUID == InFunction->ExpressionGUID);
	CHECK(Instance->ScalarParameterValues[1].ExpressionGUID == InMaterial->ExpressionGUID);
	CHECK_FALSE(Instance->ScalarParameterValues[2].ExpressionGUID.IsValid());
}

// With cook.MICParameterLookupCache a cook searches the expressions of a base material once per type and keeps the answers until an
// expression changes. They must be those of the search without the cache.
TEST_CASE("MaterialBuild::MaterialInstanceEditorEvents::The lookup cache of a cook finds the same parameters", "[MaterialBuild][MaterialInstance]")
{
	IConsoleVariable* LookupCache = IConsoleManager::Get().FindConsoleVariable(TEXT("cook.MICParameterLookupCache"));
	REQUIRE(LookupCache);
	const bool bLookupCacheBefore = LookupCache->GetBool();
	ON_SCOPE_EXIT { LookupCache->Set(bLookupCacheBefore, ECVF_SetByCode); };
	TGuardValue<bool> EditorGuard(GIsEditor, true);
	TGuardValue<bool> CookGuard(PRIVATE_GIsRunningCookCommandlet, true);

	const auto AddFunctionParameter = [](UMaterialFunction& Function, FName Name)
	{
		UMaterialExpressionScalarParameter* Expression = NewObject<UMaterialExpressionScalarParameter>(&Function);
		Expression->ParameterName = Name;
		Expression->ExpressionGUID = FGuid::NewGuid();
		Function.GetEditorOnlyData()->ExpressionCollection.AddExpression(Expression);
		return Expression;
	};
	const TStrongObjectPtr<UMaterialFunction> Function(NewObject<UMaterialFunction>(GetTransientPackage(), NAME_None, RF_Transient));
	const UMaterialExpressionScalarParameter* InFunction = AddFunctionParameter(*Function, TEXT("InFunction"));
	const UMaterialExpressionScalarParameter* FirstInBoth = AddFunctionParameter(*Function, TEXT("InBoth"));
	const TStrongObjectPtr<UMaterialFunctionMaterialLayer> Layer(NewObject<UMaterialFunctionMaterialLayer>(GetTransientPackage(), NAME_None, RF_Transient));
	const UMaterialExpressionScalarParameter* InLayer = AddFunctionParameter(*Layer, TEXT("InLayer"));
	const TStrongObjectPtr<UMaterialFunctionMaterialLayer> OtherLayer(NewObject<UMaterialFunctionMaterialLayer>(GetTransientPackage(), NAME_None, RF_Transient));
	const UMaterialExpressionScalarParameter* InOtherLayer = AddFunctionParameter(*OtherLayer, TEXT("InLayer"));

	const TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	// Only the answers for a loaded material are kept.
	Material->SetFlags(RF_WasLoaded);
	Material->GetEditorOnlyData()->ExpressionCollection.Expressions.Add(nullptr);
	AddExpression<UMaterialExpressionMaterialFunctionCall>(*Material)->MaterialFunction = Function.Get();
	UMaterialExpressionMaterialAttributeLayers* Layers = AddExpression<UMaterialExpressionMaterialAttributeLayers>(*Material);
	Layers->DefaultLayers.AddDefaultBackgroundLayer();
	Layers->DefaultLayers.Layers[0] = Layer.Get();
	UMaterialExpressionScalarParameter* InMaterial = AddParameter<UMaterialExpressionScalarParameter>(*Material, TEXT("InMaterial"));
	AddParameter<UMaterialExpressionScalarParameter>(*Material, TEXT("InBoth"));

	const auto FindGuid = [&Material](FName Name)
	{
		// The cached data has no such parameter of a layer, so it is searched for in the expressions.
		const TStrongObjectPtr<UMaterialInstanceConstant> Instance = CreateInstance(*Material);
		AddScalarOverride(*Instance, FMaterialParameterInfo(Name, LayerParameter, 5));
		UpdateParameters(*Instance);
		return Instance->ScalarParameterValues[0].ExpressionGUID;
	};

	for (const bool bLookupCache : { false, true })
	{
		CAPTURE(bLookupCache);
		LookupCache->Set(bLookupCache, ECVF_SetByCode);
		CHECK(FindGuid(TEXT("InFunction")) == InFunction->ExpressionGUID);
		CHECK(FindGuid(TEXT("InBoth")) == FirstInBoth->ExpressionGUID);
		CHECK(FindGuid(TEXT("InLayer")) == InLayer->ExpressionGUID);
		CHECK(FindGuid(TEXT("InMaterial")) == InMaterial->ExpressionGUID);
		CHECK_FALSE(FindGuid(TEXT("InNeither")).IsValid());

		// A translation shows its own layers through the expression for as long as it runs.
		FMaterialLayersFunctions OtherLayers;
		OtherLayers.AddDefaultBackgroundLayer();
		OtherLayers.Layers[0] = OtherLayer.Get();
		Layers->OverrideLayerGraph(&OtherLayers);
		CHECK(FindGuid(TEXT("InLayer")) == InOtherLayer->ExpressionGUID);
		Layers->OverrideLayerGraph(nullptr);
		CHECK(FindGuid(TEXT("InLayer")) == InLayer->ExpressionGUID);
	}

	// Only the notification of a change makes a cook search again. Catches a notification that no longer drops the kept answers, with
	// which a cook would give overrides the guids of expressions that are gone, and one that drops them for objects of no material.
	const auto ChangeMaterial = [&FindGuid, InMaterial]
	{
		const FGuid GuidBefore = InMaterial->ExpressionGUID;
		CHECK(FindGuid(TEXT("InMaterial")) == GuidBefore);
		InMaterial->ExpressionGUID = FGuid::NewGuid();
		CHECK(FindGuid(TEXT("InMaterial")) == GuidBefore);
		return GuidBefore;
	};
	const auto NotifyPropertyChanged = [InMaterial]
	{
		FPropertyChangedEvent Event(nullptr);
		FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(InMaterial, Event);
	};
	ChangeMaterial();
	NotifyPropertyChanged();
	CHECK(FindGuid(TEXT("InMaterial")) == InMaterial->ExpressionGUID);

	ChangeMaterial();
	Async(EAsyncExecution::Thread, NotifyPropertyChanged).Wait();
	CHECK(FindGuid(TEXT("InMaterial")) == InMaterial->ExpressionGUID);

	const FGuid GuidBeforeReplacement = ChangeMaterial();
	FCoreUObjectDelegates::OnObjectsReplaced.Broadcast({ { GetTransientPackage(), GetTransientPackage() } });
	CHECK(FindGuid(TEXT("InMaterial")) == GuidBeforeReplacement);
	FCoreUObjectDelegates::OnObjectsReplaced.Broadcast({ { InMaterial, InMaterial } });
	CHECK(FindGuid(TEXT("InMaterial")) == InMaterial->ExpressionGUID);

	ChangeMaterial();
	FPackageReloadedEvent ReloadedEvent(GetTransientPackage(), GetTransientPackage(), {});
	FCoreUObjectDelegates::OnPackageReloaded.Broadcast(EPackageReloadPhase::PostPackageFixup, &ReloadedEvent);
	CHECK(FindGuid(TEXT("InMaterial")) == InMaterial->ExpressionGUID);
}

// The overrides of a layer must follow its index when the parent removes a layer below it, or another layer gets them.
TEST_CASE("MaterialBuild::MaterialInstanceEditorEvents::The overrides of a layer move with it when the parent removes a layer", "[MaterialBuild][MaterialInstance]")
{
	const TStrongObjectPtr<UMaterialFunctionMaterialLayer> Layer(NewObject<UMaterialFunctionMaterialLayer>(GetTransientPackage(), NAME_None, RF_Transient));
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
	SetLayers(*Parent, Stack);

	const TStrongObjectPtr<UMaterialInstanceConstant> Child = CreateInstance(*Parent);
	FMaterialLayersFunctions ChildStack = Stack;
	ChildStack.LinkAllLayersToParent();
	SetLayers(*Child, ChildStack);
	CHECK_FALSE(UpdateParameters(*Child));

	AddScalarOverride(*Child, FMaterialParameterInfo(NewName, LayerParameter, 2));
	AddScalarOverride(*Child, FMaterialParameterInfo(NewName));
	AddScalarOverride(*Child, FMaterialParameterInfo(NewName, LayerParameter, 1));
	Stack.RemoveBlendedLayerAt(1);
	SetLayers(*Parent, Stack);

	CHECK(UpdateParameters(*Child));
	CHECK(Child->GetEditorOnlyData()->StaticParameters.MaterialLayers.LayerGuids == Stack.EditorOnly.LayerGuids);
	REQUIRE(Child->ScalarParameterValues.Num() == 2);
	CHECK(Child->ScalarParameterValues[0].ParameterInfo == FMaterialParameterInfo(NewName, LayerParameter, 1));
	CHECK(Child->ScalarParameterValues[1].ParameterInfo == FMaterialParameterInfo(NewName));
	CHECK_FALSE(UpdateParameters(*Child));
}

} // namespace UE::MaterialBuild::Tests::MaterialInstanceEditorEvents

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR
