// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DataHierarchyViewModelBase.h"
#include "Math/UnitConversion.h"
#include "StructUtils/PropertyBag.h"
#include "PropertyBagHierarchyViewModel.generated.h"

class UPropertyBagSchema;

/** This file defines hierarchy elements and the view model that controls the hierarchy.
 *  If you are looking to make use of them, simply subclass UPropertyBagSchema and override relevant functions.
 *  If you wish to add properties to your usecase for editor purposes, consider subclassing either property, section or category.
 *  If your property is generic and should be functioning for every property bag, consider adding them in the base classes here.
 */
UCLASS(MinimalAPI)
class UPropertyBagHierarchyRoot : public UHierarchyRoot
{
	GENERATED_BODY()
	
public:
	// Add generic future properties for the root here
};

UCLASS(MinimalAPI)
class UPropertyBagHierarchyCategory : public UHierarchyCategory
{
	GENERATED_BODY()
	
public:
	// Add generic future properties for the category here
};

UCLASS(MinimalAPI)
class UPropertyBagHierarchySection : public UHierarchySection
{
	GENERATED_BODY()
	
public:
	// Add generic future properties for the section here
};

UCLASS(MinimalAPI)
class UPropertyBagHierarchyProperty : public UHierarchyItem
{
	GENERATED_BODY()
	
public:
	virtual void Initialize(const FPropertyBagPropertyDesc& PropertyDesc);
	
	static FHierarchyElementIdentity ConstructIdentity(const FPropertyBagPropertyDesc& PropertyDesc);
	
	FGuid GetPropertyId() const;

	/** The tooltip for this property. */
	UPROPERTY(EditAnywhere, Category="Generic", meta=(MultiLine))
	FText Tooltip;
	
	/** Whether this property is advanced or not. If it's advanced, it will only display if the "Show Advanced" button is clicked. */
	UPROPERTY(EditAnywhere, Category="Generic")
	bool bAdvanced;
};

UCLASS(MinimalAPI)
class UPropertyBagHierarchyNumericProperty : public UPropertyBagHierarchyProperty
{
	GENERATED_BODY()
	
public:
	UPROPERTY()
	bool bUseClampMin = false;
	
	UPROPERTY(EditAnywhere, Category="Numeric", meta=(EditCondition="bUseClampMin"))
	float ClampMin = 0.f;

	UPROPERTY()
	bool bUseClampMax = false;
	
	UPROPERTY(EditAnywhere, Category="Numeric", meta=(EditCondition="bUseClampMax"))
	float ClampMax = 10.f;
	
	UPROPERTY()
	bool bUseUIMin = false;
	
	UPROPERTY(EditAnywhere, Category="Numeric", meta=(EditCondition="bUseUIMin"))
	float UIMin = 0.f;
	
	UPROPERTY()
	bool bUseUIMax = false;
	
	UPROPERTY(EditAnywhere, Category="Numeric", meta=(EditCondition="bUseUIMax"))
	float UIMax = 10.f;
	
	UPROPERTY()
	bool bUseUnit = false;
	
	UPROPERTY(EditAnywhere, Category="Numeric", meta=(EditCondition="bUseUnit"))
	EUnit Unit = EUnit::Unspecified;
};

struct FPropertyBagHierarchyPropertyViewModel : public FHierarchyItemViewModel
{
	FPropertyBagHierarchyPropertyViewModel(UPropertyBagHierarchyProperty* InProperty, TSharedRef<FHierarchyElementViewModel> InParent, TWeakObjectPtr<UDataHierarchyViewModelBase> InHierarchyViewModel);
	
	const FPropertyBagPropertyDesc* GetPropertyDesc() const;
	
	virtual void PostEditChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged) override;
	virtual bool RepresentsExternalData() const override { return true; }
	virtual bool DoesExternalDataStillExist(const UHierarchyDataRefreshContext* Context) const override;
	
	/** Users can't manually delete the properties. They can still be deleted if their parent gets deleted however.
	 *  We re-add the properties to the root in that case. */
	virtual bool CanDeleteInternal() override { return false; }
	
protected:
	virtual FString ToString() const override;
};

struct FPropertyBagHierarchyNumericPropertyViewModel : public FPropertyBagHierarchyPropertyViewModel
{
	FPropertyBagHierarchyNumericPropertyViewModel(UPropertyBagHierarchyNumericProperty* InProperty, TSharedRef<FHierarchyElementViewModel> InParent, TWeakObjectPtr<UDataHierarchyViewModelBase> InHierarchyViewModel);
	
	virtual void PostEditChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged) override;
};

/** The hierarchy view model for property bags. Defines core rules for how the hierarchy behaves. */
UCLASS()
class STRUCTUTILSEDITOR_API UPropertyBagHierarchyViewModel : public UDataHierarchyViewModelBase, public FTickableEditorObject
{
	GENERATED_BODY()
	
public:
	/**
	 * @param InOriginalPropertyBagHandle For initialization purposes only as it is expected to get invalidated. Internally we store another handle that we generate. 
	 * @param InPropertyUtilities Required to refresh the details panel that originally spawned this hierarchy editor
	 */
	void Initialize(TSharedRef<IPropertyHandle> InOriginalPropertyBagHandle, TSharedRef<IPropertyUtilities> InPropertyUtilities);
	
	void RegeneratePropertyBagHandle();
	
	void AddMissingPropertiesToRoot(bool bSendNotification = false);
	
	const FPropertyBagPropertyDesc* GetPropertyDescForProperty(FGuid PropertyId) const;
	TConstArrayView<FPropertyBagPropertyDesc> GetPropertyDescs() const;
	
	TSharedPtr<IPropertyHandle> GetPropertyBagHandle() const { return GeneratedPropertyBagHandle; }
	TSharedPtr<IPropertyUtilities> GetPropertyUtilities() const { return PropertyUtilities.IsValid() ? PropertyUtilities.Pin() : nullptr; }
	TSharedRef<FPropertyPath> GetCurrentPropertyPath() const { return PropertyPathToPropertyBag.ToSharedRef(); }
	
	void RebuildDetails() const;

protected:
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override;
	virtual TStatId GetStatId() const override;
	
	virtual UHierarchyRoot* GetHierarchyRoot() const override;
	virtual void OnHierarchyChanged(const TInstancedStruct<FHierarchyChangedPayload>& Payload) override;
	virtual TSubclassOf<UHierarchyCategory> GetCategoryDataClass() const override;
	virtual TSubclassOf<UHierarchySection> GetSectionDataClass() const override;
	virtual void PrepareSourceItems(UHierarchyRoot* SourceRoot, TSharedPtr<FHierarchyRootViewModel> SourceRootViewModel) override;
	virtual TSharedPtr<FHierarchyElementViewModel> CreateCustomViewModelForElement(UHierarchyElement* Element, TSharedPtr<FHierarchyElementViewModel> Parent) override;
	/** We auto-add elements to the hierarchy, so we don't need the source panel. */
	virtual bool SupportsSourcePanel() const override { return false; }
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override;
	
	const FInstancedPropertyBag* GetPropertyBag() const;

	static bool FindPropertyHandleRecursive(const TSharedPtr<IPropertyHandle>& PropertyHandle, TSharedRef<FPropertyPath> PropertyPath);
	static TSharedPtr<IDetailTreeNode> FindTreeNodeRecursive(const TSharedRef<IDetailTreeNode>& RootNode, TSharedRef<FPropertyPath> PropertyPath);
	static TSharedPtr<IDetailTreeNode> FindNode(const TArray<TSharedRef<IDetailTreeNode>>& RootNodes, TSharedRef<FPropertyPath> PropertyPath);
	
private:
	TWeakPtr<IPropertyUtilities> PropertyUtilities;
	TWeakObjectPtr<const UPropertyBagSchema> PropertyBagSchema;
	
	TSharedPtr<IPropertyRowGenerator> PropertyRowGenerator;
	TWeakObjectPtr<UHierarchyRoot> HierarchyRoot;
	TWeakObjectPtr<UObject> OwningObject;
	TSharedPtr<FPropertyPath> PropertyPathToPropertyBag;
	
	uint64 LastHash = 0;
	
	TSharedPtr<IPropertyHandle> GeneratedPropertyBagHandle;
};
