// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AssetRegistry/AssetData.h"
#include "Curves/CurveFloat.h"
#include "Curves/CurveLinearColor.h"
#include "Curves/CurveVector.h"
#include "Misc/ScopeExit.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"
#include "UAFAnimNodeDescFactory.h"
#include "UAFAnimTreeValidationTestTypes.h"
#include "UObject/Package.h"

// A unity build merges this suite's test files into one translation unit, where an anonymous namespace
// does not keep names apart. This file's own namespace keeps its helpers apart from those of the sibling files.
namespace UE::UAF::AnimNode::Tests::DescFactory
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimNodeDescFactory_IsAssetAllowed, "Animation.UAF.AnimNode.DescFactory.IsAssetAllowed", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// An asset picker asks the factory which assets suit the slot it fills. A class registered with a filter must
	// hand the slot to that filter. A class registered with a fixed modifier type must stay out of a slot that
	// allows no modifier, and a class with no registration must never be offered.
	bool FAnimNodeDescFactory_IsAssetAllowed::RunTest(const FString& InParameters)
	{
		// Curve classes stand in for asset classes, because no UAF code registers them
		UCurveFloat* ChosenAsset = NewObject<UCurveFloat>(GetTransientPackage(), NAME_None, RF_Transient);
		UCurveVector* ModifierAsset = NewObject<UCurveVector>(GetTransientPackage(), NAME_None, RF_Transient);

		if (!TestFalse(TEXT("No UAF code registers the stand-in classes"),
			FUAFAnimNodeDataFactory::IsAssetRegistered(UCurveFloat::StaticClass()) || FUAFAnimNodeDataFactory::IsAssetRegistered(UCurveVector::StaticClass())))
		{
			return false;
		}

		TestFalse(TEXT("An unregistered class is never offered"),
			FUAFAnimNodeDataFactory::IsAssetAllowed(FAssetData(ChosenAsset), FUAFAnimNodeDataFactory::FAssetFilterContext()));

		// Records the slot the filter receives, and allows the asset only where modifiers are allowed, the way a Control
		// Rig filter refuses a modifier rig
		FUAFAnimNodeDataFactory::FAssetFilterContext ReceivedContext;
		ReceivedContext.bAllowModifiers = true;
		const FTopLevelAssetPath ChosenClassPath = FUAFAnimNodeDataFactory::RegisterAssetWithChosenDesc(
			FUAFAnimNodeDesc::StaticStruct(),
			UCurveFloat::StaticClass(),
			[](UObject* Object, const FUAFAnimNodeDataFactory::FAssetFilterContext& Context)
			{
				return TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(FUAFSequencePlayerNodeDesc());
			},
			[&ReceivedContext](const FAssetData& AssetData, const FUAFAnimNodeDataFactory::FAssetFilterContext& Context)
			{
				ReceivedContext = Context;
				return Context.bAllowModifiers;
			});

		const FTopLevelAssetPath ModifierClassPath = FUAFAnimNodeDataFactory::RegisterAsset<FUAFUpgradedTestNodeDesc, UCurveVector>(
			[](UCurveVector* Curve)
			{
				return FUAFUpgradedTestNodeDesc();
			});

		ON_SCOPE_EXIT
		{
			FUAFAnimNodeDataFactory::UnregisterAsset(ChosenClassPath);
			FUAFAnimNodeDataFactory::UnregisterAsset(ModifierClassPath);
		};

		FUAFAnimNodeDataFactory::FAssetFilterContext SlotWithoutModifiers;
		SlotWithoutModifiers.bAllowModifiers = false;

		TestFalse(TEXT("The filter refuses the asset where modifiers are not allowed"), FUAFAnimNodeDataFactory::IsAssetAllowed(FAssetData(ChosenAsset), SlotWithoutModifiers));
		TestFalse(TEXT("The filter receives whether the slot allows modifiers"), ReceivedContext.bAllowModifiers);

		TestTrue(TEXT("The filter allows the asset where modifiers are allowed"),
			FUAFAnimNodeDataFactory::IsAssetAllowed(FAssetData(ChosenAsset), FUAFAnimNodeDataFactory::FAssetFilterContext()));
		TestTrue(TEXT("A fixed modifier type is offered where modifiers are allowed"),
			FUAFAnimNodeDataFactory::IsAssetAllowed(FAssetData(ModifierAsset), FUAFAnimNodeDataFactory::FAssetFilterContext()));
		TestFalse(TEXT("A fixed modifier type is refused where modifiers are not allowed"),
			FUAFAnimNodeDataFactory::IsAssetAllowed(FAssetData(ModifierAsset), SlotWithoutModifiers));

		// The overload for a loaded asset skips the registry tags where it can, and must still give the same answers
		TestTrue(TEXT("The loaded overload asks the filter, which allows the asset where modifiers are allowed"),
			FUAFAnimNodeDataFactory::IsAssetAllowed(ChosenAsset, FUAFAnimNodeDataFactory::FAssetFilterContext()));
		TestFalse(TEXT("The loaded overload asks the filter, which refuses the asset where modifiers are not allowed"),
			FUAFAnimNodeDataFactory::IsAssetAllowed(ChosenAsset, SlotWithoutModifiers));
		TestTrue(TEXT("The loaded overload offers a fixed modifier type where modifiers are allowed"),
			FUAFAnimNodeDataFactory::IsAssetAllowed(ModifierAsset, FUAFAnimNodeDataFactory::FAssetFilterContext()));
		TestFalse(TEXT("The loaded overload refuses a fixed modifier type where modifiers are not allowed"),
			FUAFAnimNodeDataFactory::IsAssetAllowed(ModifierAsset, SlotWithoutModifiers));
		TestFalse(TEXT("The loaded overload refuses no asset"),
			FUAFAnimNodeDataFactory::IsAssetAllowed(static_cast<const UObject*>(nullptr), FUAFAnimNodeDataFactory::FAssetFilterContext()));

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimNodeDescFactory_CreateForSlot, "Animation.UAF.AnimNode.DescFactory.CreateForSlot", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// The asset registry data that a picker filters on can be out of date, so the creation of a descriptor checks
	// the slot again with the loaded asset. A refused asset gives an invalid struct, which leaves the slot as it was.
	bool FAnimNodeDescFactory_CreateForSlot::RunTest(const FString& InParameters)
	{
		UCurveFloat* ChosenAsset = NewObject<UCurveFloat>(GetTransientPackage(), NAME_None, RF_Transient);
		UCurveVector* ModifierAsset = NewObject<UCurveVector>(GetTransientPackage(), NAME_None, RF_Transient);

		if (!TestFalse(TEXT("No UAF code registers the stand-in classes"),
			FUAFAnimNodeDataFactory::IsAssetRegistered(UCurveFloat::StaticClass()) || FUAFAnimNodeDataFactory::IsAssetRegistered(UCurveVector::StaticClass())))
		{
			return false;
		}

		const FTopLevelAssetPath ChosenClassPath = FUAFAnimNodeDataFactory::RegisterAssetWithChosenDesc(
			FUAFAnimNodeDesc::StaticStruct(),
			UCurveFloat::StaticClass(),
			[](UObject* Object, const FUAFAnimNodeDataFactory::FAssetFilterContext& Context)
			{
				// Refuses a slot that allows no modifier. The stand-in makes a player, which the factory itself would
				// accept there, so only this initializer can refuse it
				if (!Context.bAllowModifiers)
				{
					return TInstancedStruct<FUAFAnimNodeDesc>();
				}

				return TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(FUAFSequencePlayerNodeDesc());
			});

		const FTopLevelAssetPath ModifierClassPath = FUAFAnimNodeDataFactory::RegisterAsset<FUAFUpgradedTestNodeDesc, UCurveVector>(
			[](UCurveVector* Curve)
			{
				return FUAFUpgradedTestNodeDesc();
			});

		ON_SCOPE_EXIT
		{
			FUAFAnimNodeDataFactory::UnregisterAsset(ChosenClassPath);
			FUAFAnimNodeDataFactory::UnregisterAsset(ModifierClassPath);
		};

		const TInstancedStruct<FUAFAnimNodeDesc> NoDesc;
		const TInstancedStruct<FUAFAnimNodeDesc> PlayerDesc = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(FUAFSequencePlayerNodeDesc());

		TestTrue(TEXT("A chosen type is created where modifiers are allowed"),
			FUAFAnimNodeDataFactory::CreateUAFAnimNodeDescFromObjectForSlot(ChosenAsset, PlayerDesc, /*bAllowModifiers*/ true).IsValid());
		TestFalse(TEXT("The initializer refuses a chosen type where modifiers are not allowed"),
			FUAFAnimNodeDataFactory::CreateUAFAnimNodeDescFromObjectForSlot(ChosenAsset, NoDesc, /*bAllowModifiers*/ false).IsValid());

		TestTrue(TEXT("A fixed modifier type is created where modifiers are allowed"),
			FUAFAnimNodeDataFactory::CreateUAFAnimNodeDescFromObjectForSlot(ModifierAsset, NoDesc, /*bAllowModifiers*/ true).IsValid());
		TestFalse(TEXT("A fixed modifier type is refused where modifiers are not allowed"),
			FUAFAnimNodeDataFactory::CreateUAFAnimNodeDescFromObjectForSlot(ModifierAsset, NoDesc, /*bAllowModifiers*/ false).IsValid());

		TestTrue(TEXT("The settings variant keeps allowing modifiers"),
			FUAFAnimNodeDataFactory::CreateUAFAnimNodeDescFromObjectWithSettings(ModifierAsset, PlayerDesc).IsValid());
		return true;
	}
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimNodeDescFactory_CreateForSlotChecksTheResult, "Animation.UAF.AnimNode.DescFactory.CreateForSlotChecksTheResult", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// The factory, not each initializer, keeps a modifier out of a slot that allows none. A chosen type whose
	// initializer ignores the slot must still be refused there.
	bool FAnimNodeDescFactory_CreateForSlotChecksTheResult::RunTest(const FString& InParameters)
	{
		UCurveLinearColor* ChosenAsset = NewObject<UCurveLinearColor>(GetTransientPackage(), NAME_None, RF_Transient);

		if (!TestFalse(TEXT("No UAF code registers the stand-in class"), FUAFAnimNodeDataFactory::IsAssetRegistered(UCurveLinearColor::StaticClass())))
		{
			return false;
		}

		const FTopLevelAssetPath ChosenClassPath = FUAFAnimNodeDataFactory::RegisterAssetWithChosenDesc(
			FUAFAnimNodeDesc::StaticStruct(),
			UCurveLinearColor::StaticClass(),
			[](UObject* Object, const FUAFAnimNodeDataFactory::FAssetFilterContext& Context)
			{
				return TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFUpgradedTestNodeDesc>(FUAFUpgradedTestNodeDesc());
			});

		ON_SCOPE_EXIT
		{
			FUAFAnimNodeDataFactory::UnregisterAsset(ChosenClassPath);
		};

		const TInstancedStruct<FUAFAnimNodeDesc> NoDesc;
		TestTrue(TEXT("A modifier from a chosen type is created where modifiers are allowed"),
			FUAFAnimNodeDataFactory::CreateUAFAnimNodeDescFromObjectForSlot(ChosenAsset, NoDesc, /*bAllowModifiers*/ true).IsValid());
		TestFalse(TEXT("A modifier from a chosen type is refused where modifiers are not allowed"),
			FUAFAnimNodeDataFactory::CreateUAFAnimNodeDescFromObjectForSlot(ChosenAsset, NoDesc, /*bAllowModifiers*/ false).IsValid());
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
