// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PropertyEditorUtils.h"
#include "Passes/CompositePassBase.h"
#include "SCompositePassTree.h"
#include "UObject/Package.h"

/**
 * Generic ICompositePassListOwner for any layer type with a single public LayerPasses array.
 * Covers UCompositeLayerSceneCapture, UCompositeLayerPlanarReflection, UCompositeLayerMainRender, UCompositeLayerProcessing.
 * (UCompositeLayerPlate uses its own owner because it has multiple pass groups.)
 */
template<typename LayerClass>
class TCompositeLayerPassListOwner : public ICompositePassListOwner
{
public:
	TCompositeLayerPassListOwner(const TWeakObjectPtr<LayerClass>& InLayer)
		: Layer(InLayer)
	{ }

	virtual bool IsObjectValid() override { return Layer.IsValid(); }
	virtual TStrongObjectPtr<UObject> GetObject() override { return Layer.Pin(); }

	virtual bool IsPassListPropertyName(const FName& InPropertyName) override
	{
		return InPropertyName == GET_MEMBER_NAME_CHECKED(LayerClass, LayerPasses);
	}

	virtual bool IsValidPassIndex(int32 InGroupIndex, int32 InPassIndex) override
	{
		if (InGroupIndex != INDEX_NONE) { return false; }
		TStrongObjectPtr<LayerClass> Pinned = Layer.Pin();
		return Pinned.IsValid() && Pinned->LayerPasses.IsValidIndex(InPassIndex);
	}

	virtual UCompositePassBase* GetPass(int32 InGroupIndex, int32 InPassIndex) override
	{
		if (InGroupIndex != INDEX_NONE) { return nullptr; }
		TStrongObjectPtr<LayerClass> Pinned = Layer.Pin();
		if (!Pinned.IsValid() || !Pinned->LayerPasses.IsValidIndex(InPassIndex)) { return nullptr; }
		return Pinned->LayerPasses[InPassIndex];
	}

	virtual int32 GetNumGroups() const override { return INDEX_NONE; }

	virtual TArray<TObjectPtr<UCompositePassBase>>& GetPassesForGroup(int32 InGroupIndex) override
	{
		TStrongObjectPtr<LayerClass> Pinned = Layer.Pin();
		check(Pinned.IsValid());
		return Pinned->LayerPasses;
	}

	virtual FString GetGroupFilterString(int32 InGroupIndex) override { return TEXT(""); }
	virtual const FSlateBrush* GetGroupIcon(int32 InGroupIndex) override { return nullptr; }
	virtual FText GetGroupDisplayName(int32 InGroupIndex) override { return FText::GetEmpty(); }
	virtual FGroupFilterConfig GetGroupFilterConfig(int32 InGroupIndex) override { return FGroupFilterConfig(); }
	virtual int32 GetDefaultGroupForNewPass(const UClass* InPassClass) const override { return INDEX_NONE; }

	virtual bool CanAddPass(const UClass* InPassClass, int32 InGroupIndex, int32 InPassIndex) const override
	{
		if (InGroupIndex != INDEX_NONE) { return false; }
		TStrongObjectPtr<LayerClass> Pinned = Layer.Pin();
		if (!Pinned.IsValid()) { return false; }

		FProperty* Prop = FindFProperty<FProperty>(LayerClass::StaticClass(), GET_MEMBER_NAME_CHECKED(LayerClass, LayerPasses));
		TArray<const UClass*> Allowed, Disallowed;
		PropertyEditorUtils::GetAllowedAndDisallowedClasses({ Pinned.Get() }, *Prop, Allowed, Disallowed, false);
		return (Allowed.IsEmpty() || Allowed.Contains(InPassClass)) && !Disallowed.Contains(InPassClass);
	}

	virtual int32 AddPass(const UClass* InPassClass, int32 InGroupIndex, int32 InPassIndex) override
	{
		if (InGroupIndex != INDEX_NONE) { return INDEX_NONE; }
		TStrongObjectPtr<LayerClass> Pinned = Layer.Pin();
		if (!Pinned.IsValid()) { return INDEX_NONE; }

		const int32 ClampedIndex = FMath::Clamp(InPassIndex, 0, Pinned->LayerPasses.Num());

		Pinned->Modify();
		UCompositePassBase* NewPass = NewObject<UCompositePassBase>(Pinned.Get(), InPassClass, NAME_None, RF_Transactional);

		FProperty* Prop = GetPassListProperty();
		Pinned->PreEditChange(Prop);
		int32 NewIndex = Pinned->LayerPasses.Insert(NewPass, ClampedIndex);
		FPropertyChangedEvent Event(Prop, EPropertyChangeType::ArrayAdd);
		Pinned->PostEditChangeProperty(Event);
		return NewIndex;
	}

	virtual TArray<int32> CopyPasses(const TArray<UCompositePassBase*>& InPassesToCopy, int32 InGroupIndex, int32 InPassIndex) override
	{
		TArray<int32> Out;
		if (InGroupIndex != INDEX_NONE) { return Out; }
		TStrongObjectPtr<LayerClass> Pinned = Layer.Pin();
		if (!Pinned.IsValid()) { return Out; }

		Pinned->Modify();

		FProperty* Prop = GetPassListProperty();
		Pinned->PreEditChange(Prop);

		int32 Dest = FMath::Clamp(InPassIndex, 0, Pinned->LayerPasses.Num());
		for (UCompositePassBase* Pass : InPassesToCopy)
		{
			UCompositePassBase* Copy = DuplicateObject(Pass, Pinned.Get());
			Copy->SetFlags(RF_Transactional);
			Out.Add(Pinned->LayerPasses.Insert(Copy, Dest));
			++Dest;
		}

		FPropertyChangedEvent Event(Prop, EPropertyChangeType::ArrayAdd);
		Pinned->PostEditChangeProperty(Event);
		return Out;
	}

	virtual void MovePass(int32 InSourceGroupIndex, int32 InSourcePassIndex, int32 InDestGroupIndex, int32 InDestPassIndex) override
	{
		if (InSourceGroupIndex != INDEX_NONE || InDestGroupIndex != INDEX_NONE) { return; }
		TStrongObjectPtr<LayerClass> Pinned = Layer.Pin();
		if (!Pinned.IsValid()) { return; }
		if (!Pinned->LayerPasses.IsValidIndex(InSourcePassIndex)) { return; }

		Pinned->Modify();
		FProperty* Prop = GetPassListProperty();
		UCompositePassBase* Pass = Pinned->LayerPasses[InSourcePassIndex];

		// InDestPassIndex is a post-removal index: the caller (SCompositePassTree) adjusts for the shift caused by RemoveAt.
		Pinned->PreEditChange(Prop);
		Pinned->LayerPasses.RemoveAt(InSourcePassIndex);
		Pinned->LayerPasses.Insert(Pass, FMath::Clamp(InDestPassIndex, 0, Pinned->LayerPasses.Num()));

		FPropertyChangedEvent Event(Prop, EPropertyChangeType::ArrayMove);
		Pinned->PostEditChangeProperty(Event);
	}

	virtual void RemovePasses(int32 InGroupIndex, const TArray<int32>& InPassIndices) override
	{
		if (InGroupIndex != INDEX_NONE) { return; }
		TStrongObjectPtr<LayerClass> Pinned = Layer.Pin();
		if (!Pinned.IsValid()) { return; }

		Pinned->Modify();

		TArray<int32> Sorted = InPassIndices;
		Sorted.Sort();

		FProperty* Prop = GetPassListProperty();
		Pinned->PreEditChange(Prop);

		for (int32 i = Sorted.Num() - 1; i >= 0; --i)
		{
			if (!Pinned->LayerPasses.IsValidIndex(Sorted[i])) { continue; }
			TObjectPtr<UCompositePassBase>& PassToRemove = Pinned->LayerPasses[Sorted[i]];
			if (IsValid(PassToRemove))
			{
				PassToRemove->Modify();
				PassToRemove->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
			}
			Pinned->LayerPasses.RemoveAt(Sorted[i], EAllowShrinking::No);
		}

		Pinned->LayerPasses.Shrink();
		FPropertyChangedEvent Event(Prop, EPropertyChangeType::ArrayRemove);
		Pinned->PostEditChangeProperty(Event);
	}

private:
	FProperty* GetPassListProperty() const
	{
		return FindFProperty<FProperty>(LayerClass::StaticClass(), GET_MEMBER_NAME_CHECKED(LayerClass, LayerPasses));
	}

	TWeakObjectPtr<LayerClass> Layer;
};
