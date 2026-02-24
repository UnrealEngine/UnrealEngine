// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DataHierarchyViewModelBase.h"
#include "Math/UnitConversion.h"
#include "StructUtils/InstancedStructContainer.h"
#include "StructUtils/PropertyBag.h"
#include "PropertyBagHierarchyViewModel.generated.h"

struct FPropertyBagHierarchyPropertyViewModel;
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

USTRUCT()
struct FPropertyBagPropertyMetadata_Base
{
	GENERATED_BODY()
	
	virtual ~FPropertyBagPropertyMetadata_Base() = default;
	
	virtual void PostEditChange(const FPropertyChangedEvent& PropertyChangedEvent, TSharedPtr<FPropertyBagHierarchyPropertyViewModel> PropertyViewModel) {}
};

USTRUCT(DisplayName="Common")
struct FPropertyBagPropertyMetadata_Common : public FPropertyBagPropertyMetadata_Base
{
	GENERATED_BODY()
	
	/** The tooltip for this property. */
	UPROPERTY(EditAnywhere, Category="Generic", meta=(MultiLine))
	FText Tooltip;
	
	/** Whether this property is advanced or not. If it's advanced, it will only display if the "Show Advanced" button is clicked. */
	UPROPERTY(EditAnywhere, Category="Generic")
	bool bAdvanced = false;
	
	virtual void PostEditChange(const FPropertyChangedEvent& PropertyChangedEvent, TSharedPtr<FPropertyBagHierarchyPropertyViewModel> PropertyViewModel) override;
};

USTRUCT(DisplayName="Numeric")
struct FPropertyBagPropertyMetadata_Numeric : public FPropertyBagPropertyMetadata_Base
{
	GENERATED_BODY()
	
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
	
	virtual void PostEditChange(const FPropertyChangedEvent& PropertyChangedEvent, TSharedPtr<FPropertyBagHierarchyPropertyViewModel> PropertyViewModel) override;
};

UCLASS(MinimalAPI)
class UPropertyBagHierarchyProperty : public UHierarchyItem
{
	GENERATED_BODY()
	
public:
	void Initialize(const FPropertyBagPropertyDesc& PropertyDesc);
	
	static FHierarchyElementIdentity ConstructIdentity(const FPropertyBagPropertyDesc& PropertyDesc);
	
	FGuid GetPropertyId() const;

	FInstancedStruct* FindOrAddPropertyMetaData(UScriptStruct* InScriptStruct);
	
	bool ContainsPropertyMetaDataOfType(UScriptStruct* InScriptStruct);
	
	template<typename T>
	bool ContainsPropertyMetaDataOfType()
	{
		static_assert(TIsDerivedFrom<T, FPropertyBagPropertyMetadata_Base>::IsDerived, TEXT("MetaData must be of type FPropertyBagPropertyMetadata_Base!"));
		return ContainsPropertyMetaDataOfType(T::StaticStruct);
	}
	
	const FInstancedStruct* FindPropertyMetaDataOfType(UScriptStruct* InScriptStruct) const;
	
	FInstancedStruct* FindPropertyMetaDataOfTypeMutable(UScriptStruct* InScriptStruct);
	
	template<typename T>
	const T* FindPropertyMetaDataOfType() const
	{
		static_assert(TIsDerivedFrom<T, FPropertyBagPropertyMetadata_Base>::IsDerived, TEXT("MetaData must be of type FPropertyBagPropertyMetadata_Base!"));
		
		if (const FInstancedStruct* Result = FindPropertyMetaDataOfType(T::StaticStruct()))
		{
			return Result->GetPtr<T>();
		}
		
		return nullptr;
	}
	
	template<typename T>
	T* FindPropertyMetaDataOfTypeMutable()
	{
		static_assert(TIsDerivedFrom<T, FPropertyBagPropertyMetadata_Base>::IsDerived, TEXT("MetaData must be of type FPropertyBagPropertyMetadata_Base!"));
		
		if (FInstancedStruct* Result = FindPropertyMetaDataOfTypeMutable(T::StaticStruct()))
		{
			return Result->GetMutablePtr<T>();
		}
		
		return nullptr;
	}
	
	/** All metadata goes in here in form of FInstancedStruct. This is maintained by the API. */
	UPROPERTY(EditAnywhere, Category="NoCategory")
	FInstancedStructArray PropertyMetadata;
};

struct FPropertyBagHierarchyPropertyViewModel : public FHierarchyItemViewModel
{
	FPropertyBagHierarchyPropertyViewModel(UPropertyBagHierarchyProperty* InProperty, TSharedRef<FHierarchyElementViewModel> InParent, TWeakObjectPtr<UDataHierarchyViewModelBase> InHierarchyViewModel);
	
	void UpdateMetaData();
	
	const FPropertyBagPropertyDesc* GetPropertyDesc() const;
	
	virtual void PostEditChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged) override;
	virtual bool RepresentsExternalData() const override { return true; }
	virtual bool DoesExternalDataStillExist(const UHierarchyDataRefreshContext* Context) const override;
	virtual void SyncViewModelsToDataInternal() override;
	
	/** Users can't manually delete the properties. They can still be deleted if their parent gets deleted and fails to reparent however.
	 *  We re-add the properties to the root in that case. */
	virtual bool CanDeleteInternal() override { return false; }
	
protected:
	virtual FString ToString() const override;
};

struct FPropertyBagHierarchyCategoryViewModel : public FHierarchyCategoryViewModel
{
	FPropertyBagHierarchyCategoryViewModel(UPropertyBagHierarchyCategory* InCategory, TSharedRef<FHierarchyElementViewModel> InParent, TWeakObjectPtr<UDataHierarchyViewModelBase> InHierarchyViewModel);
	
	/** We attempt to reparent our children on deletion if possible to preserve metadata. */
	virtual bool ShouldReparentChildrenOnDelete() override { return true; }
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
	virtual void OnHierarchyEvent(const TInstancedStruct<FHierarchyEventPayload>& Payload) override;
	virtual TSubclassOf<UHierarchyCategory> GetCategoryDataClass() const override;
	virtual TSubclassOf<UHierarchySection> GetSectionDataClass() const override;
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
