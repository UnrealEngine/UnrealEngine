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

	// assign a struct to view in the detail panel
	// InStructOwner is the owning UObject to use for Undo transactions when editing the struct properties
	void SetStructToView(const UScriptStruct* InStructType, uint8* InStructMemory, UObject* InStructOwner)
	{
		StructType = InStructType;
		StructMemory = InStructMemory;
		StructOwner = InStructOwner;
	}

	bool IsValid() const
	{
		return StructType && StructMemory;
	}

	void Reset()
	{
		StructType = nullptr;
		StructMemory = nullptr;
		StructOwner = nullptr;
	}

	TSharedPtr<FStructOnScope> GetStructOnScope()
	{
		return MakeShared<FStructOnScope>(StructType, StructMemory);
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
	const UScriptStruct* StructType = nullptr;
	uint8* StructMemory = nullptr;

	// object that owns the struct for Undo/Redo transactions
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