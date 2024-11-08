// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dataflow/DataflowContent.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "GroomAssetDataflow.generated.h"

class UGroomBindingAsset;
class UAnimationAsset;

/** 
 * Dataflow content owning dataflow and binding assets that will be used to evaluate the graph
 */
UCLASS()
class HAIRSTRANDSCORE_API  UDataflowGroomContent : public UDataflowSkeletalContent
{
	GENERATED_BODY()

public:
	UDataflowGroomContent();
	virtual ~UDataflowGroomContent() override {}
	
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif //if WITH_EDITOR

	/** Data flow binding asset accessors */
	void SetBindingAsset(const TObjectPtr<UGroomBindingAsset>& InBindingAsset);
	const TObjectPtr<UGroomBindingAsset>& GetBindingAsset() const { return BindingAsset; }

	//~ UObject interface
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	/** Set all the preview actor exposed properties */
	virtual void SetActorProperties(TObjectPtr<AActor>& PreviewActor) const override;

protected:

	/** Data flow skeletal mesh*/
	UPROPERTY(EditAnywhere, Category = "Preview", Transient, SkipSerialization)
	TObjectPtr<UGroomBindingAsset> BindingAsset = nullptr;
};

USTRUCT()
struct HAIRSTRANDSCORE_API FGroomDataflowSettings
{
	GENERATED_BODY()

	FGroomDataflowSettings();

	/** Return the Dataflow asset name. */
	static FName GetDataflowAssetMemberName();

	/** Return the Dataflow terminal name. */
	static FName GetDataflowTerminalMemberName();

	/** Return the Dataflow asset associated to this groom asset if any, const version. */
	UDataflow* GetDataflowAsset() const { return DataflowAsset; }
	
	/** Return the Dataflow terminal associated to this groom asset if any. */
	const FString& GetDataflowTerminal() const { return DataflowTerminal; }

	/** Return the skeletal mesh associated to this groom asset if any. */
	USkeletalMesh* GetSkeletalMesh() const { return SkeletalMesh; }
	
	/** Return the groom asset dataflow settings rest collection . */
	const FManagedArrayCollection* GetRestCollection() const { return RestCollection.Get(); }
	
	/** Set the Dataflow asset associated to this groom asset if any */
	void SetDataflowAsset(UDataflow* InDataflowAsset) { DataflowAsset = InDataflowAsset; }
	
	/** Set the Dataflow terminal associated to this groom asset if any. */
	void SetDataflowTerminal(const FString& InDataflowTerminal) { DataflowTerminal = InDataflowTerminal; }

	/** Set the skeletal mesh associated to this groom asset if any. */
	void SetSkeletalMesh(USkeletalMesh* InSkeletalMesh) { SkeletalMesh = InSkeletalMesh; }
	
	/** Set the rest collection onto the groom asset dataflow settings */
	void SetRestCollection(FManagedArrayCollection* InRestCollection) { RestCollection = TSharedPtr<FManagedArrayCollection, ESPMode::ThreadSafe>(InRestCollection); }

	/** Custom serialization function for the ManagedArrayCollection */
	bool Serialize(FArchive& Ar);
	
#if WITH_EDITORONLY_DATA

	/** Preview scene binding asset setter */
	void SetPreviewBindingAsset(UGroomBindingAsset* BindingAsset);

	/** Preview scene binding asset setter */
	UGroomBindingAsset* GetPreviewBindingAsset() const;

	/** Preview scene animation setter */
	void SetPreviewAnimationAsset(UAnimationAsset* AnimationAsset);

	/** Preview scene animation getter */
	UAnimationAsset* GetPreviewAnimationAsset() const;

#endif

private :

	/** Dataflow asset. */
    UPROPERTY(EditAnywhere, Category = "HairDataflow")
    TObjectPtr<UDataflow> DataflowAsset;

    /** Dataflow terminal. */
    UPROPERTY(EditAnywhere, Category = "HairDataflow")
    FString DataflowTerminal = "GroomAssetTerminal";

    /** Hair geometry that could describe external cards and meshes. */
    UPROPERTY()
    TObjectPtr<USkeletalMesh> SkeletalMesh;

#if WITH_EDITORONLY_DATA
	
	/** Optional binding asset used in the dataflow Editor preview scene */
	UPROPERTY(AssetRegistrySearchable)
	TSoftObjectPtr<UGroomBindingAsset> PreviewBindingAsset;

	/** Optional animation asset used in the dataflow Editor preview scene*/
	UPROPERTY(AssetRegistrySearchable)
	TSoftObjectPtr<UAnimationAsset> PreviewAnimationAsset;
	
#endif

	/** Rest collection used to store all the dataflow attributes */
	TSharedPtr<FManagedArrayCollection> RestCollection;
};

template<> struct TStructOpsTypeTraits<FGroomDataflowSettings> : public TStructOpsTypeTraitsBase2<FGroomDataflowSettings>
{
	enum
	{
		WithSerializer = true,
	};
};