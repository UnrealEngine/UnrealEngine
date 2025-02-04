// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"
#include "ScopedTransaction.h"
#include "RigEditor/IKRigEditorController.h"

#include "IKRigDetailCustomizations.generated.h"

// a thin wrapper around UStruct data to display in a details panel
UCLASS(Blueprintable)
class UStructViewer : public UObject
{
	GENERATED_BODY()

public:
	
	/**
	 * Configures an instanced struct to display a child struct property in the details panel with undo/redo support.
	 * NOTE: we can't just pass in raw pointers to the struct memory because these can be destroyed after a transaction.
	 * So instead we pass in TFunction callbacks that get the latest memory locations when the details panel is refreshed.
	 *
	 * @param InInstancedStruct A pointer to the instanced struct that contains the struct to be displayed, this pointer survives undo/redo
	 * @param InScriptStruct The type that corresponds to the struct memory returned by the StructMemoryProvider
	 * @param InStructMemoryProvider A callback function that retrieves the memory location for the struct to be edited
	 * @param InStructOwner The UObject that owns the struct. This is what will be transacted when the property is edited.
	 */
	void SetStructToView(
		FInstancedStruct* InInstancedStruct,
		const UScriptStruct* InTypeToEdit,
		TFunction<uint8*(FInstancedStruct& InInstancedStruct)> InStructMemoryProvider,
		UObject* InStructOwner)
	{
		TopLevelInstancedStruct = InInstancedStruct;
		StructType = InTypeToEdit;
		StructMemoryProvider = MoveTemp(InStructMemoryProvider);
		StructOwner = InStructOwner;
	}

	bool IsValid() const
	{
		return TopLevelInstancedStruct->IsValid() && StructType && StructOwner.IsValid();
	}

	void Reset()
	{
		TopLevelInstancedStruct = nullptr;
		StructType = nullptr;
		StructMemoryProvider.Reset();
		StructOwner = nullptr;
	}

	TSharedPtr<FStructOnScope>& GetStructOnScope()
	{
		uint8* StructMemory = StructMemoryProvider(*TopLevelInstancedStruct);
		StructOnScope = MakeShared<FStructOnScope>(StructType, StructMemory);
		return StructOnScope;
	}

	FName GetStructName() const
	{
		return FName(*StructType->GetName());
	}

	UObject* GetStructOwner() const
	{
		return StructOwner.Get();
	};

private:
	
	// we need the type reflection data and the memory to build a StructOnScope to display in details panel
	FInstancedStruct* TopLevelInstancedStruct;
	// the type of struct we are editing
	const UScriptStruct* StructType;
	// provides the memory address of the struct to edit (refreshed after undo/redo)
	TFunction<uint8*(FInstancedStruct& InInstancedStruct)> StructMemoryProvider;
	
	// a wrapper of the struct sent to the details panel
	TSharedPtr<FStructOnScope> StructOnScope;

	// a UObject that owns the struct for Undo/Redo transactions (ie, the asset we are editing)
	TWeakObjectPtr<UObject> StructOwner = nullptr;
};

class FStructViewerCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	// IDetailCustomization interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	// END IDetailCustomization interface
};


class FIKRigGenericDetailCustomization : public IDetailCustomization
{
public:

	static TSharedRef<IDetailCustomization> MakeInstance()
	{
		return MakeShareable(new FIKRigGenericDetailCustomization);
	}

	/** IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

private:

	/** Labels and transform types used by the transform widget */
	static const TArray<FText>& GetButtonLabels();
	static const TArray<EIKRigTransformType::Type>& GetTransformTypes();

	/** Per class customization */
	template<typename ClassToCustomize>
	void CustomizeDetailsForClass(IDetailLayoutBuilder& DetailBuilder, const TArray<TWeakObjectPtr<UObject>>& ObjectsBeingCustomized) {}

	/** Template specializations */
	template<>
	void CustomizeDetailsForClass<UIKRigBoneDetails>(IDetailLayoutBuilder& DetailBuilder, const TArray<TWeakObjectPtr<UObject>>& ObjectsBeingCustomized);
	template<>
	void CustomizeDetailsForClass<UIKRigEffectorGoal>(IDetailLayoutBuilder& DetailBuilder, const TArray<TWeakObjectPtr<UObject>>& ObjectsBeingCustomized);

	/** Transaction to handle value changed. It's being effective once the value committed */
	TSharedPtr<FScopedTransaction> ValueChangedTransaction;
};