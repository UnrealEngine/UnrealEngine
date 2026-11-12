// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AssetRegistry/AssetData.h"
#include "Editor/IEditorEngineProvider.h"
#include "Misc/App.h"
#include "Misc/ScopeLock.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialFunctionInstance.h"
#include "Materials/MaterialFunctionMaterialLayer.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/DataValidation.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace MaterialFinalTests
{
	static TStrongObjectPtr<UMaterial> CreateMaterial()
	{
		return TStrongObjectPtr<UMaterial>(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
	}

	static TStrongObjectPtr<UMaterialInstanceConstant> CreateInstance(UMaterialInterface* InParent, bool bInFinal)
	{
		TStrongObjectPtr<UMaterialInstanceConstant> Instance(NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient));
		Instance->Parent = InParent;
		Instance->bFinal = bInFinal;
		return Instance;
	}

	template <typename ExpressionType>
	ExpressionType* AddFunctionExpression(UMaterialFunction& InOutFunction)
	{
		ExpressionType* Expression = NewObject<ExpressionType>(&InOutFunction);
		InOutFunction.GetExpressionCollection().AddExpression(Expression);
		Expression->Function = &InOutFunction;
		return Expression;
	}

	static UMaterialExpressionConstant3Vector* AddColor(UMaterialFunction& InOutFunction, FLinearColor const& InColor)
	{
		UMaterialExpressionConstant3Vector* Constant = AddFunctionExpression<UMaterialExpressionConstant3Vector>(InOutFunction);
		Constant->Constant = InColor;
		return Constant;
	}

	/** A layer function whose single output picks one of two colours with the static switch UseRed. */
	static TStrongObjectPtr<UMaterialFunctionMaterialLayer> CreateLayerWithStaticSwitch(FGuid& OutSwitchGuid)
	{
		TStrongObjectPtr<UMaterialFunctionMaterialLayer> Layer(NewObject<UMaterialFunctionMaterialLayer>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterialFunctionMaterialLayer::StaticClass(), TEXT("ML_FinalTest")), RF_Transient));
		Layer->SetMaterialFunctionUsage(EMaterialFunctionUsage::MaterialLayer);

		UMaterialExpressionStaticSwitchParameter* Switch = AddFunctionExpression<UMaterialExpressionStaticSwitchParameter>(*Layer);
		Switch->ParameterName = TEXT("UseRed");
		Switch->DefaultValue = false;
		Switch->UpdateParameterGuid(true, true);
		Switch->A.Connect(0, AddColor(*Layer, FLinearColor::Red));
		Switch->B.Connect(0, AddColor(*Layer, FLinearColor::Green));
		OutSwitchGuid = Switch->ExpressionGUID;

		UMaterialExpressionFunctionOutput* Output = AddFunctionExpression<UMaterialExpressionFunctionOutput>(*Layer);
		Output->OutputName = TEXT("Result");
		Output->A.Connect(0, Switch);
		Output->ConditionallyGenerateId(true);

		return Layer;
	}

	static TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> CreateLayerInstance(UMaterialFunctionInterface* InParent, FName InName, bool bInFinal)
	{
		TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> Instance(NewObject<UMaterialFunctionMaterialLayerInstance>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterialFunctionMaterialLayerInstance::StaticClass(), InName), RF_Transient));
		Instance->SetParent(InParent);
		Instance->bFinal = bInFinal;
		return Instance;
	}

	/** Sets bFinal the way the details panel does, so PostEditChangeProperty sees the property. */
	static void EditFinal(UMaterialInstance& InOutInstance, bool bInFinal)
	{
		FProperty* FinalProperty = FindFProperty<FProperty>(UMaterialInstance::StaticClass(), GET_MEMBER_NAME_CHECKED(UMaterialInstance, bFinal));
		InOutInstance.PreEditChange(FinalProperty);
		InOutInstance.bFinal = bInFinal;
		FPropertyChangedEvent Event(FinalProperty, EPropertyChangeType::ValueSet);
		InOutInstance.PostEditChangeProperty(Event);
	}

	/**
	 * Records the lines logged while it is registered with GLog, at any verbosity. The automation message filter
	 * downgrades expected warnings to Verbose before they reach GLog.
	 */
	class FWarningCapture : public FOutputDevice
	{
	public:
		FWarningCapture()
		{
			GLog->AddOutputDevice(this);
		}

		virtual ~FWarningCapture() override
		{
			GLog->RemoveOutputDevice(this);
		}

		virtual void Serialize(TCHAR const* InData, ELogVerbosity::Type InVerbosity, FName const& InCategory) override
		{
			// The redirector can call this from its logging thread
			FScopeLock Lock(&LinesLock);
			Lines.Add(InData);
		}

		bool AnyContains(TCHAR const* InFragment) const
		{
			GLog->Flush();
			FScopeLock Lock(&LinesLock);
			return Lines.ContainsByPredicate([InFragment](FString const& InLine) { return InLine.Contains(InFragment); });
		}

		/** True if one captured line contains both fragments, so a warning about another asset does not match. */
		bool AnyContainsBoth(TCHAR const* InFragment, TCHAR const* InOtherFragment) const
		{
			GLog->Flush();
			FScopeLock Lock(&LinesLock);
			return Lines.ContainsByPredicate([InFragment, InOtherFragment](FString const& InLine) { return InLine.Contains(InFragment) && InLine.Contains(InOtherFragment); });
		}

	private:
		mutable FCriticalSection LinesLock;
		TArray<FString> Lines;
	};

	/** SetMaterialUsage only sets usage flags in an editor that is not playing. */
	static bool CanAutoSetUsageFlags()
	{
		if (!GIsEditor || FApp::IsGame())
		{
			return false;
		}
		IEditorEngineProvider* EditorEngine = GetEditorEngineProvider();
		return !EditorEngine || !EditorEngine->IsPlayingSessionInEditor();
	}

	static TCHAR const* const FinalPermutationWarning = TEXT("so its overrides that generate shader permutations are ignored");
}

using namespace MaterialFinalTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalMICChildCannotPermuteTest,
	"Engine.Materials.Final.MICChildCannotPermute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalMICChildCannotPermuteTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	TStrongObjectPtr<UMaterialInstanceConstant> FinalParent = CreateInstance(Material.Get(), true);
	TStrongObjectPtr<UMaterialInstanceConstant> Child = CreateInstance(FinalParent.Get(), false);

	TestTrue(TEXT("The final parent reports itself final"), FinalParent->IsFinalOrHasFinalAncestor());
	TestTrue(TEXT("The final parent has no final ancestor"), FinalParent->FindFinalAncestor() == nullptr);
	TestTrue(TEXT("The child has a final ancestor"), Child->IsFinalOrHasFinalAncestor());
	TestTrue(TEXT("FindFinalAncestor returns the parent"), Child->FindFinalAncestor() == FinalParent.Get());
	TestFalse(TEXT("A child of a final instance cannot permute"), Child->IsStaticPermutationAllowedForCandidateParent(FinalParent.Get()));
	TestTrue(TEXT("The final instance itself may still permute against its material"), FinalParent->IsStaticPermutationAllowedForCandidateParent(Material.Get()));

	Child->ValidateStaticPermutationAllowed();
	TestTrue(TEXT("bDisallowStaticParameterPermutations is cached on the child"), Child->bDisallowStaticParameterPermutations);

	FinalParent->ValidateStaticPermutationAllowed();
	TestFalse(TEXT("bDisallowStaticParameterPermutations is clear on the final instance"), FinalParent->bDisallowStaticParameterPermutations);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalMICGrandchildCannotPermuteTest,
	"Engine.Materials.Final.MICGrandchildCannotPermute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalMICGrandchildCannotPermuteTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	TStrongObjectPtr<UMaterialInstanceConstant> FinalGrandparent = CreateInstance(Material.Get(), true);
	TStrongObjectPtr<UMaterialInstanceConstant> Middle = CreateInstance(FinalGrandparent.Get(), false);
	TStrongObjectPtr<UMaterialInstanceConstant> Grandchild = CreateInstance(Middle.Get(), false);

	TestFalse(TEXT("The middle instance is not final itself"), static_cast<bool>(Middle->bFinal));
	TestTrue(TEXT("The grandchild has a final ancestor"), Grandchild->IsFinalOrHasFinalAncestor());
	TestTrue(TEXT("FindFinalInstance returns the grandparent"), Grandchild->FindFinalInstance() == FinalGrandparent.Get());
	TestFalse(TEXT("A grandchild of a final instance cannot permute"), Grandchild->IsStaticPermutationAllowedForCandidateParent(Middle.Get()));

	Grandchild->ValidateStaticPermutationAllowed();
	TestTrue(TEXT("bDisallowStaticParameterPermutations is cached on the grandchild"), Grandchild->bDisallowStaticParameterPermutations);

	// Control: without a final ancestor a transient instance may permute
	FinalGrandparent->bFinal = false;
	Grandchild->ValidateStaticPermutationAllowed();
	TestFalse(TEXT("Clearing final lifts the restriction"), Grandchild->bDisallowStaticParameterPermutations);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalMICToggleRefreshesDescendantsTest,
	"Engine.Materials.Final.MICToggleRefreshesDescendants",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalMICToggleRefreshesDescendantsTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	TStrongObjectPtr<UMaterialInstanceConstant> Parent = CreateInstance(Material.Get(), false);
	TStrongObjectPtr<UMaterialInstanceConstant> Child = CreateInstance(Parent.Get(), false);
	TStrongObjectPtr<UMaterialInstanceConstant> Grandchild = CreateInstance(Child.Get(), false);
	Child->ValidateStaticPermutationAllowed();
	Grandchild->ValidateStaticPermutationAllowed();

	if (!TestFalse(TEXT("The child starts allowed to permute"), Child->bDisallowStaticParameterPermutations))
	{
		return false;
	}

	EditFinal(*Parent, true);
	TestTrue(TEXT("Finalising the parent disallows permutations on the loaded child"), Child->bDisallowStaticParameterPermutations);
	TestTrue(TEXT("Finalising the parent disallows permutations on the loaded grandchild"), Grandchild->bDisallowStaticParameterPermutations);

	EditFinal(*Parent, false);
	TestFalse(TEXT("Clearing final allows permutations on the child again"), Child->bDisallowStaticParameterPermutations);
	TestFalse(TEXT("Clearing final allows permutations on the grandchild again"), Grandchild->bDisallowStaticParameterPermutations);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalMICChildIgnoresPermutationOverridesTest,
	"Engine.Materials.Final.MICChildIgnoresPermutationOverrides",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalMICChildIgnoresPermutationOverridesTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	TStrongObjectPtr<UMaterialInstanceConstant> FinalParent = CreateInstance(Material.Get(), true);
	TStrongObjectPtr<UMaterialInstanceConstant> Child = CreateInstance(FinalParent.Get(), false);
	FinalParent->UpdateOverridableBaseProperties();

	// Permuting overrides plus one that does not change shader code
	Child->BasePropertyOverrides.bOverride_TwoSided = true;
	Child->BasePropertyOverrides.TwoSided = true;
	Child->BasePropertyOverrides.bOverride_BlendMode = true;
	Child->BasePropertyOverrides.BlendMode = BLEND_Translucent;
	Child->BasePropertyOverrides.bOverride_MaxWorldPositionOffsetDisplacement = true;
	Child->BasePropertyOverrides.MaxWorldPositionOffsetDisplacement = 5.0f;
	Child->UpdateOverridableBaseProperties();

	TestTrue(TEXT("The child is suppressed by its final parent"), Child->IsStaticPermutationSuppressedByFinal());
	TestFalse(TEXT("The final instance is not suppressed"), FinalParent->IsStaticPermutationSuppressedByFinal());
	TestTrue(TEXT("An instance of a material without landscape layers can be final"), Child->CanBeFinal());
	TestFalse(TEXT("Two sided falls back to the parent"), Child->IsTwoSided());
	TestEqual(TEXT("Blend mode falls back to the parent"), Child->GetBlendMode(), FinalParent->GetBlendMode());
	TestEqual(TEXT("An override that does not change shader code still applies"), Child->GetMaxWorldPositionOffsetDisplacement(), 5.0f);
	TestFalse(TEXT("No cached base property needs a permutation"), Child->HasOverridenBaseProperties());
	TestTrue(TEXT("The child reports the overrides it ignores"), Child->HasIgnoredStaticPermutationOverrides());
	TestTrue(TEXT("The authored two sided override is kept"), Child->BasePropertyOverrides.bOverride_TwoSided && Child->BasePropertyOverrides.TwoSided);
	TestTrue(TEXT("The authored blend mode override is kept"), Child->BasePropertyOverrides.bOverride_BlendMode && Child->BasePropertyOverrides.BlendMode != BLEND_Opaque);

	// Control: clearing final restores the authored overrides
	FinalParent->bFinal = false;
	Child->UpdateOverridableBaseProperties();
	TestTrue(TEXT("Without a final ancestor two sided is overridden"), Child->IsTwoSided());
	TestNotEqual(TEXT("Without a final ancestor blend mode is overridden"), Child->GetBlendMode(), FinalParent->GetBlendMode());
	TestFalse(TEXT("Without a final ancestor nothing is ignored"), Child->HasIgnoredStaticPermutationOverrides());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalPermutingOverridesClassifiedTest,
	"Engine.Materials.Final.PermutingOverridesClassified",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalPermutingOverridesClassifiedTest::RunTest(const FString& Parameters)
{
	// Walks the reflected flags, so an override added later fails here until ClearPermutingOverrides and IsPermutingOverride agree on it
	int32 NumOverrideFlags = 0;
	for (TFieldIterator<FBoolProperty> It(FMaterialInstanceBasePropertyOverrides::StaticStruct()); It; ++It)
	{
		FBoolProperty const* OverrideProperty = *It;
		FString const OverrideName = OverrideProperty->GetName();
		if (!OverrideName.StartsWith(TEXT("bOverride_")))
		{
			continue;
		}
		++NumOverrideFlags;

		const bool bPermuting = FMaterialInstanceBasePropertyOverrides::IsPermutingOverride(OverrideProperty->GetFName());
		FMaterialInstanceBasePropertyOverrides Overrides;
		OverrideProperty->SetPropertyValue_InContainer(&Overrides, true);
		TestEqual(FString::Printf(TEXT("HasPermutingOverrides agrees with IsPermutingOverride for %s"), *OverrideName), Overrides.HasPermutingOverrides(), bPermuting);

		Overrides.ClearPermutingOverrides();
		TestEqual(FString::Printf(TEXT("ClearPermutingOverrides clears %s exactly when it is permuting"), *OverrideName), !OverrideProperty->GetPropertyValue_InContainer(&Overrides), bPermuting);
	}
	TestTrue(TEXT("The override flags are found by reflection"), NumOverrideFlags > 0);

	// The usage flag overrides are a bitmask, not a bool
	TestTrue(TEXT("Usage flag overrides are permuting"), FMaterialInstanceBasePropertyOverrides::IsPermutingOverride(GET_MEMBER_NAME_CHECKED(FMaterialInstanceBasePropertyOverrides, bOverride_UsageFlags)));
	FMaterialInstanceBasePropertyOverrides UsageOverrides;
	UsageOverrides.bOverride_UsageFlags = (1u << MATUSAGE_StaticMesh);
	UsageOverrides.ClearPermutingOverrides();
	TestEqual(TEXT("ClearPermutingOverrides clears the usage flag overrides"), UsageOverrides.bOverride_UsageFlags, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalStaticMeshUsagePreviewTest,
	"Engine.Materials.Final.StaticMeshUsagePreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalStaticMeshUsagePreviewTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	TStrongObjectPtr<UMaterialInstanceConstant> FinalParent = CreateInstance(Material.Get(), true);
	FinalParent->UpdateOverridableBaseProperties();
	const uint32 StaticMeshBit = 1u << MATUSAGE_StaticMesh;
	if ((FinalParent->GetUsageFlags() & StaticMeshBit) != 0)
	{
		AddInfo(TEXT("The test material already has static mesh usage, nothing to check."));
		return true;
	}

	// Set up like the thumbnail renderer and the material instance editor preview
	TStrongObjectPtr<UMaterialInstanceConstant> Preview = CreateInstance(FinalParent.Get(), false);
	Preview->bIsStaticMeshUsagePreview = true;
	Preview->BasePropertyOverrides.bOverride_UsageFlags = StaticMeshBit;
	Preview->BasePropertyOverrides.UsageFlags = StaticMeshBit;
	Preview->BasePropertyOverrides.bOverride_TwoSided = true;
	Preview->BasePropertyOverrides.TwoSided = true;
	Preview->UpdateOverridableBaseProperties();

	TestTrue(TEXT("The preview is below a final ancestor"), Preview->IsStaticPermutationSuppressedByFinal());
	TestTrue(TEXT("The preview keeps its static mesh usage override"), (Preview->GetUsageFlags() & StaticMeshBit) != 0);
	TestFalse(TEXT("The preview's other permuting overrides are still ignored"), Preview->IsTwoSided());

	// Control: an ordinary instance below the final ancestor loses the same usage override
	TStrongObjectPtr<UMaterialInstanceConstant> Child = CreateInstance(FinalParent.Get(), false);
	Child->BasePropertyOverrides.bOverride_UsageFlags = StaticMeshBit;
	Child->BasePropertyOverrides.UsageFlags = StaticMeshBit;
	Child->UpdateOverridableBaseProperties();
	TestFalse(TEXT("An ordinary child's static mesh usage override is ignored"), (Child->GetUsageFlags() & StaticMeshBit) != 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalMICDataValidationTest,
	"Engine.Materials.Final.MICDataValidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalMICDataValidationTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	TStrongObjectPtr<UMaterialInstanceConstant> FinalParent = CreateInstance(Material.Get(), true);
	TStrongObjectPtr<UMaterialInstanceConstant> Child = CreateInstance(FinalParent.Get(), false);

	{
		FDataValidationContext Context;
		TestNotEqual(TEXT("A child without a permutation is not invalid"), Child->IsDataValid(Context), EDataValidationResult::Invalid);
		TestEqual(TEXT("A child without a permutation reports no error"), Context.GetNumErrors(), 0u);
	}

	// An override made before the parent was finalised
	Child->BasePropertyOverrides.bOverride_TwoSided = true;
	Child->BasePropertyOverrides.TwoSided = true;
	Child->UpdateOverridableBaseProperties();
	{
		FDataValidationContext Context;
		TestEqual(TEXT("A child with a permutation under a final parent is invalid"), Child->IsDataValid(Context), EDataValidationResult::Invalid);
		TestEqual(TEXT("A child with a permutation under a final parent reports one error"), Context.GetNumErrors(), 1u);
	}

	// Control: the final instance may have its own permutation
	FinalParent->BasePropertyOverrides.bOverride_TwoSided = true;
	FinalParent->BasePropertyOverrides.TwoSided = true;
	FinalParent->UpdateOverridableBaseProperties();
	{
		FDataValidationContext Context;
		TestNotEqual(TEXT("A final instance with a permutation is not invalid"), FinalParent->IsDataValid(Context), EDataValidationResult::Invalid);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalTransientMICDoesNotWarnTest,
	"Engine.Materials.Final.TransientMICDoesNotWarn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalTransientMICDoesNotWarnTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	TStrongObjectPtr<UMaterialInstanceConstant> FinalParent = CreateInstance(Material.Get(), true);

	// A transient instance with a permutation override, like the material instance editor preview with usage flag overrides
	TStrongObjectPtr<UMaterialInstanceConstant> Preview = CreateInstance(FinalParent.Get(), false);
	Preview->BasePropertyOverrides.bOverride_TwoSided = true;
	Preview->BasePropertyOverrides.TwoSided = true;
	Preview->UpdateOverridableBaseProperties();
	{
		FWarningCapture Capture;
		Preview->ValidateStaticPermutationAllowed();
		TestTrue(TEXT("A transient instance under a final parent is disallowed"), Preview->bDisallowStaticParameterPermutations);
		TestFalse(TEXT("A transient instance does not warn"), Capture.AnyContainsBoth(FinalPermutationWarning, *Preview->GetPathName()));
	}

	// Control: the same setup in a non-transient package takes the warning path
	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/MaterialFinalTest_%s"), *FGuid::NewGuid().ToString()));
	TStrongObjectPtr<UMaterialInstanceConstant> Saved(NewObject<UMaterialInstanceConstant>(Package, NAME_None, RF_Transient));
	Saved->Parent = FinalParent.Get();
	Saved->BasePropertyOverrides.bOverride_TwoSided = true;
	Saved->BasePropertyOverrides.TwoSided = true;
	Saved->UpdateOverridableBaseProperties();
	AddExpectedMessagePlain(FinalPermutationWarning, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	{
		FWarningCapture Capture;
		Saved->ValidateStaticPermutationAllowed();
		TestTrue(TEXT("A non-transient instance under a final parent is disallowed"), Saved->bDisallowStaticParameterPermutations);
		TestTrue(TEXT("A non-transient instance warns"), Capture.AnyContainsBoth(FinalPermutationWarning, *Saved->GetPathName()));
		TestTrue(TEXT("The warning names the final ancestor"), Capture.AnyContainsBoth(FinalPermutationWarning, *FinalParent->GetPathName()));
	}
	Saved.Reset();
	Package->MarkAsGarbage();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalMICRegistryTagsTest,
	"Engine.Materials.Final.MICRegistryTags",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalMICRegistryTagsTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	TStrongObjectPtr<UMaterialInstanceConstant> FinalInstance = CreateInstance(Material.Get(), true);
	TStrongObjectPtr<UMaterialInstanceConstant> Child = CreateInstance(FinalInstance.Get(), false);

	FAssetData const FinalData(FinalInstance.Get());
	FAssetData const ChildData(Child.Get());

	FString Value;
	TestTrue(TEXT("Final instance has the bFinal tag"), FinalData.GetTagValue(TEXT("bFinal"), Value));
	TestEqual(TEXT("Final instance bFinal tag"), Value, FString(TEXT("True")));
	TestFalse(TEXT("A non-final child has no bFinal tag (absent means false)"), ChildData.GetTagValue(TEXT("bFinal"), Value));

	// Written whether true or false, so a missing tag means the asset predates it
	if (TestTrue(TEXT("A child without overrides has the HasStaticPermutationOverrides tag"), ChildData.GetTagValue(TEXT("HasStaticPermutationOverrides"), Value)))
	{
		TestEqual(TEXT("A child without overrides has no static permutation overrides"), Value, FString(TEXT("False")));
	}

	// Ignored under the final parent, the tag still reports the authored override
	Child->BasePropertyOverrides.bOverride_TwoSided = true;
	FAssetData const OverridingChildData(Child.Get());
	if (TestTrue(TEXT("An overriding child has the HasStaticPermutationOverrides tag"), OverridingChildData.GetTagValue(TEXT("HasStaticPermutationOverrides"), Value)))
	{
		TestEqual(TEXT("An ignored permuting override is reported"), Value, FString(TEXT("True")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalMICClearIgnoredOverridesTest,
	"Engine.Materials.Final.MICClearIgnoredOverrides",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalMICClearIgnoredOverridesTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	TStrongObjectPtr<UMaterialInstanceConstant> FinalParent = CreateInstance(Material.Get(), true);
	TStrongObjectPtr<UMaterialInstanceConstant> Child = CreateInstance(FinalParent.Get(), false);
	FinalParent->UpdateOverridableBaseProperties();

	Child->BasePropertyOverrides.bOverride_TwoSided = true;
	Child->BasePropertyOverrides.TwoSided = true;
	Child->BasePropertyOverrides.bOverride_BlendMode = true;
	Child->BasePropertyOverrides.BlendMode = BLEND_Translucent;
	Child->BasePropertyOverrides.bOverride_UsageFlags = (1u << MATUSAGE_StaticMesh);
	Child->BasePropertyOverrides.bOverride_MaxWorldPositionOffsetDisplacement = true;
	Child->BasePropertyOverrides.MaxWorldPositionOffsetDisplacement = 5.0f;
	Child->UpdateOverridableBaseProperties();

	if (!TestTrue(TEXT("The child starts with ignored overrides"), Child->HasIgnoredStaticPermutationOverrides()))
	{
		return false;
	}

	TestTrue(TEXT("Clearing reports that it cleared something"), Child->ClearIgnoredStaticPermutationOverrides());
	TestFalse(TEXT("Nothing is ignored after clearing"), Child->HasIgnoredStaticPermutationOverrides());
	TestFalse(TEXT("The two sided override is cleared"), static_cast<bool>(Child->BasePropertyOverrides.bOverride_TwoSided));
	TestFalse(TEXT("The blend mode override is cleared"), static_cast<bool>(Child->BasePropertyOverrides.bOverride_BlendMode));
	TestEqual(TEXT("The usage flag overrides are cleared"), Child->BasePropertyOverrides.bOverride_UsageFlags, 0u);
	TestTrue(TEXT("An override that does not change shader code is kept"), static_cast<bool>(Child->BasePropertyOverrides.bOverride_MaxWorldPositionOffsetDisplacement));
	TestEqual(TEXT("The kept override still applies"), Child->GetMaxWorldPositionOffsetDisplacement(), 5.0f);
	TestFalse(TEXT("A second clear has nothing to do"), Child->ClearIgnoredStaticPermutationOverrides());

	// Control: overrides that are not ignored are left alone
	TStrongObjectPtr<UMaterialInstanceConstant> Unrestricted = CreateInstance(Material.Get(), false);
	Unrestricted->BasePropertyOverrides.bOverride_TwoSided = true;
	TestFalse(TEXT("Without a final ancestor there is nothing to clear"), Unrestricted->ClearIgnoredStaticPermutationOverrides());
	TestTrue(TEXT("Without a final ancestor the override is kept"), static_cast<bool>(Unrestricted->BasePropertyOverrides.bOverride_TwoSided));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalMFIDescendantOverridesIgnoredTest,
	"Engine.Materials.Final.MFIDescendantOverridesIgnored",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalMFIDescendantOverridesIgnoredTest::RunTest(const FString& Parameters)
{
	FGuid SwitchGuid;
	TStrongObjectPtr<UMaterialFunctionMaterialLayer> Layer = CreateLayerWithStaticSwitch(SwitchGuid);
	TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> FinalInstance = CreateLayerInstance(Layer.Get(), TEXT("MLI_FinalTest_Final"), true);
	TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> Middle = CreateLayerInstance(FinalInstance.Get(), TEXT("MLI_FinalTest_Middle"), false);
	TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> Child = CreateLayerInstance(Middle.Get(), TEXT("MLI_FinalTest_Child"), false);

	TestTrue(TEXT("The final instance reports itself final"), FinalInstance->IsFinalOrHasFinalAncestor());
	TestTrue(TEXT("The final instance may override static parameters"), FinalInstance->IsStaticPermutationAllowed());
	TestFalse(TEXT("The direct child may not override static parameters"), Middle->IsStaticPermutationAllowed());
	TestFalse(TEXT("The grandchild may not override static parameters"), Child->IsStaticPermutationAllowed());
	TestTrue(TEXT("FindFinalAncestor returns the final instance"), Child->FindFinalAncestor() == FinalInstance.Get());

	{
		FDataValidationContext Context;
		TestNotEqual(TEXT("A descendant without static overrides is not invalid"), Child->IsDataValid(Context), EDataValidationResult::Invalid);
	}

	Child->StaticSwitchParameterValues.Emplace(FMaterialParameterInfo(TEXT("UseRed")), true, true, SwitchGuid);
	TestTrue(TEXT("The child has static overrides"), Child->HasStaticPermutationOverrides());
	{
		FMaterialParameterMetadata Meta;
		TestFalse(TEXT("The child's static override is ignored under a final ancestor"), Child->GetParameterOverrideValue(EMaterialParameterType::StaticSwitch, TEXT("UseRed"), Meta));
	}
	{
		FDataValidationContext Context;
		TestEqual(TEXT("A descendant with static overrides under a final instance is invalid"), Child->IsDataValid(Context), EDataValidationResult::Invalid);
		TestEqual(TEXT("A descendant with static overrides reports one error"), Context.GetNumErrors(), 1u);
	}

	// The final instance's own static state applies to its descendants
	FinalInstance->StaticSwitchParameterValues.Emplace(FMaterialParameterInfo(TEXT("UseRed")), false, true, SwitchGuid);
	{
		FMaterialParameterMetadata Meta;
		if (TestTrue(TEXT("The final ancestor's static override applies to the child"), Child->GetParameterOverrideValue(EMaterialParameterType::StaticSwitch, TEXT("UseRed"), Meta)))
		{
			TestFalse(TEXT("The child resolves the final ancestor's value"), Meta.Value.AsStaticSwitch());
		}
	}

	// Control: clearing final lifts the restriction
	FinalInstance->bFinal = false;
	TestTrue(TEXT("Without a final ancestor the child may override"), Child->IsStaticPermutationAllowed());
	{
		FMaterialParameterMetadata Meta;
		if (TestTrue(TEXT("Without a final ancestor the child's static override applies"), Child->GetParameterOverrideValue(EMaterialParameterType::StaticSwitch, TEXT("UseRed"), Meta)))
		{
			TestTrue(TEXT("The child resolves its own value"), Meta.Value.AsStaticSwitch());
		}
	}
	{
		FDataValidationContext Context;
		TestNotEqual(TEXT("Without a final ancestor the overrides are valid"), Child->IsDataValid(Context), EDataValidationResult::Invalid);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalMFINonOverrideEntriesAllowedTest,
	"Engine.Materials.Final.MFINonOverrideEntriesAllowed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalMFINonOverrideEntriesAllowedTest::RunTest(const FString& Parameters)
{
	FGuid SwitchGuid;
	TStrongObjectPtr<UMaterialFunctionMaterialLayer> Layer = CreateLayerWithStaticSwitch(SwitchGuid);
	TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> FinalInstance = CreateLayerInstance(Layer.Get(), TEXT("MLI_FinalNoOverride_Final"), true);
	TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> Child = CreateLayerInstance(FinalInstance.Get(), TEXT("MLI_FinalNoOverride_Child"), false);
	Child->StaticSwitchParameterValues.Emplace(FMaterialParameterInfo(TEXT("UseRed")), true, false, SwitchGuid);
	Child->StaticComponentMaskParameterValues.Emplace(FMaterialParameterInfo(TEXT("Mask")), true, false, false, false, false, FGuid::NewGuid());

	TestFalse(TEXT("Entries without bOverride are not static overrides"), Child->HasStaticPermutationOverrides());

	FDataValidationContext Context;
	TestNotEqual(TEXT("Entries without bOverride are valid under a final instance"), Child->IsDataValid(Context), EDataValidationResult::Invalid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalMFIRegistryTagsTest,
	"Engine.Materials.Final.MFIRegistryTags",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalMFIRegistryTagsTest::RunTest(const FString& Parameters)
{
	FGuid SwitchGuid;
	TStrongObjectPtr<UMaterialFunctionMaterialLayer> Layer = CreateLayerWithStaticSwitch(SwitchGuid);
	TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> FinalInstance = CreateLayerInstance(Layer.Get(), TEXT("MLI_FinalTags_Final"), true);
	TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> Child = CreateLayerInstance(FinalInstance.Get(), TEXT("MLI_FinalTags_Child"), false);

	FAssetData const FinalData(FinalInstance.Get());
	FAssetData const ChildData(Child.Get());

	FString Value;
	TestTrue(TEXT("Final instance has the bFinal tag"), FinalData.GetTagValue(TEXT("bFinal"), Value));
	TestEqual(TEXT("Final instance bFinal tag"), Value, FString(TEXT("True")));
	TestFalse(TEXT("A non-final child has no bFinal tag (absent means false)"), ChildData.GetTagValue(TEXT("bFinal"), Value));

	// Written whether true or false, so a missing tag means the asset predates it
	if (TestTrue(TEXT("A child without overrides has the HasStaticPermutationOverrides tag"), ChildData.GetTagValue(TEXT("HasStaticPermutationOverrides"), Value)))
	{
		TestEqual(TEXT("A child without overrides has no static permutation overrides"), Value, FString(TEXT("False")));
	}

	// Ignored under the final parent, the tag still reports the authored override
	Child->StaticSwitchParameterValues.Emplace(FMaterialParameterInfo(TEXT("UseRed")), true, true, SwitchGuid);
	FAssetData const OverridingChildData(Child.Get());
	if (TestTrue(TEXT("An overriding child has the HasStaticPermutationOverrides tag"), OverridingChildData.GetTagValue(TEXT("HasStaticPermutationOverrides"), Value)))
	{
		TestEqual(TEXT("An ignored static override is reported"), Value, FString(TEXT("True")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalMFIClearIgnoredOverridesTest,
	"Engine.Materials.Final.MFIClearIgnoredOverrides",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalMFIClearIgnoredOverridesTest::RunTest(const FString& Parameters)
{
	FGuid SwitchGuid;
	TStrongObjectPtr<UMaterialFunctionMaterialLayer> Layer = CreateLayerWithStaticSwitch(SwitchGuid);
	TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> FinalInstance = CreateLayerInstance(Layer.Get(), TEXT("MLI_FinalClear_Final"), true);
	TStrongObjectPtr<UMaterialFunctionMaterialLayerInstance> Child = CreateLayerInstance(FinalInstance.Get(), TEXT("MLI_FinalClear_Child"), false);
	FinalInstance->StaticSwitchParameterValues.Emplace(FMaterialParameterInfo(TEXT("UseRed")), false, true, SwitchGuid);
	Child->StaticSwitchParameterValues.Emplace(FMaterialParameterInfo(TEXT("UseRed")), true, true, SwitchGuid);
	Child->StaticComponentMaskParameterValues.Emplace(FMaterialParameterInfo(TEXT("Mask")), true, false, false, false, false, FGuid::NewGuid());

	if (!TestTrue(TEXT("The child starts with ignored overrides"), Child->HasIgnoredStaticPermutationOverrides()))
	{
		return false;
	}

	TestFalse(TEXT("The final instance has nothing ignored to clear"), FinalInstance->ClearIgnoredStaticPermutationOverrides());
	TestEqual(TEXT("The final instance keeps its own override"), FinalInstance->StaticSwitchParameterValues.Num(), 1);

	TestTrue(TEXT("Clearing reports that it cleared something"), Child->ClearIgnoredStaticPermutationOverrides());
	TestFalse(TEXT("Nothing is ignored after clearing"), Child->HasIgnoredStaticPermutationOverrides());
	TestEqual(TEXT("The overridden switch entry is removed"), Child->StaticSwitchParameterValues.Num(), 0);
	TestEqual(TEXT("An entry without bOverride is kept"), Child->StaticComponentMaskParameterValues.Num(), 1);
	TestFalse(TEXT("A second clear has nothing to do"), Child->ClearIgnoredStaticPermutationOverrides());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalUsageFlagGoesToFinalAncestorTest,
	"Engine.Materials.Final.UsageFlagGoesToFinalAncestor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalUsageFlagGoesToFinalAncestorTest::RunTest(const FString& Parameters)
{
	if (!CanAutoSetUsageFlags())
	{
		AddWarning(TEXT("Usage flags are only auto set in an editor that is not playing, skipping."));
		return true;
	}

	const EMaterialUsage Usage = MATUSAGE_SkeletalMesh;
	const uint32 UsageBit = 1u << Usage;

	TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	Material->MaterialDomain = MD_Surface;
	Material->bAutomaticallySetUsageInEditor = true;
	Material->SetUsageByFlag(Usage, false);
	TStrongObjectPtr<UMaterialInstanceConstant> FinalInstance = CreateInstance(Material.Get(), true);
	TStrongObjectPtr<UMaterialInstanceConstant> Child = CreateInstance(FinalInstance.Get(), false);
	FinalInstance->UpdateOverridableBaseProperties();
	Child->UpdateOverridableBaseProperties();
	Child->ValidateStaticPermutationAllowed();

	if (!TestFalse(TEXT("The child starts without the usage flag"), Child->GetUsageByFlag(Usage)))
	{
		return false;
	}
	TestTrue(TEXT("The child is disallowed from permuting before the call"), Child->bDisallowStaticParameterPermutations);

	FWarningCapture Capture;
	TestTrue(TEXT("SetMaterialUsage succeeds"), Child->SetMaterialUsage(Usage));

	TestTrue(TEXT("The final instance overrides the usage flag"), (FinalInstance->BasePropertyOverrides.bOverride_UsageFlags & UsageBit) != 0);
	TestTrue(TEXT("The final instance has the usage flag"), FinalInstance->GetUsageByFlag(Usage));
	TestFalse(TEXT("The child does not override the usage flag"), (Child->BasePropertyOverrides.bOverride_UsageFlags & UsageBit) != 0);
	TestTrue(TEXT("The child inherits the usage flag"), Child->GetUsageByFlag(Usage));

	Child->ValidateStaticPermutationAllowed();
	TestTrue(TEXT("The child is still disallowed from permuting"), Child->bDisallowStaticParameterPermutations);
	TestFalse(TEXT("No permutation warning"), Capture.AnyContainsBoth(FinalPermutationWarning, *Child->GetPathName()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialFinalUsageFlagWithoutFinalUnchangedTest,
	"Engine.Materials.Final.UsageFlagWithoutFinalUnchanged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialFinalUsageFlagWithoutFinalUnchangedTest::RunTest(const FString& Parameters)
{
	if (!CanAutoSetUsageFlags())
	{
		AddWarning(TEXT("Usage flags are only auto set in an editor that is not playing, skipping."));
		return true;
	}

	const EMaterialUsage Usage = MATUSAGE_SkeletalMesh;
	const uint32 UsageBit = 1u << Usage;

	TStrongObjectPtr<UMaterial> Material = CreateMaterial();
	Material->MaterialDomain = MD_Surface;
	Material->bAutomaticallySetUsageInEditor = true;
	Material->SetUsageByFlag(Usage, false);
	TStrongObjectPtr<UMaterialInstanceConstant> Instance = CreateInstance(Material.Get(), false);
	Instance->UpdateOverridableBaseProperties();

	if (!TestFalse(TEXT("The instance starts without the usage flag"), Instance->GetUsageByFlag(Usage)))
	{
		return false;
	}

	TestTrue(TEXT("SetMaterialUsage succeeds"), Instance->SetMaterialUsage(Usage));
	TestTrue(TEXT("The instance overrides the usage flag"), (Instance->BasePropertyOverrides.bOverride_UsageFlags & UsageBit) != 0);
	TestTrue(TEXT("The instance has the usage flag"), Instance->GetUsageByFlag(Usage));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
