// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/AssetUserData.h"

#include "SelectionSets.generated.h"


class ISequencer;
class ULevelSequence;
class UControlRig;
class UAIESelectionSets;


//Type  of the selection set item
UENUM()
enum EAIESelectionSetItemType : int32
{
	/*Control Rig Type*/
	ControlRig = 0x0,
	/*Actor Type*/
	Actor = 0x1,
//causing mac issues not used yet so removing	Component = 0x2,
};
ENUM_CLASS_FLAGS(EAIESelectionSetItemType)

USTRUCT(BlueprintType)
struct FAIESelectionSetItemName
{
	GENERATED_BODY();

	/* The Name of the selection set item*, maybe an Actor Label or a ControlRig Control Name */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Data")
	FString Name;

	/* The Name of the selection set mirrored item for Control Rig Controls that have them */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Data")
	FString MirrorName;

	/* The EAIESelectionSetItemType, 0 is a Control Rig Control, 1 is an Actor */
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = "Data")
	int32 Type = 1;

	//currently not used but maybe in future
	UPROPERTY()
	int32 Duplicates = 0;

	/* The Name of the Owner Actor for Multi-Sets containing multiple rigs, may not be set*/
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Data")
	FString OwnerActorName;
};


USTRUCT(BlueprintType)
struct FAIESelectionSetItemViewData
{
	GENERATED_BODY();

	/* The Color of the Set*/
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Data")
	FLinearColor Color = FLinearColor::White;

	/* The logical row the set should be in, basically it's order. This is an internal order for just one set*/
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Data")
	int32 Row = 0;
	
	//currently not used but maybe in future
	UPROPERTY()
	int32 Column = 0;
};


USTRUCT(BlueprintType)
struct FAIESelectionSetItem
{
	GENERATED_BODY();

	//unique ID
	UPROPERTY()
	FGuid Guid;
	
	/* The Name of the Set*/
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Data")
	FText ItemName;

	/* The collection of set items that make up the set, basically an array of names with some metadata*/
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Data")
	TArray<FAIESelectionSetItemName> Names;

	/* Viewing Data for the set, like location and row color*/
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Data")
	FAIESelectionSetItemViewData ViewData;

	//currently not used but maybe in future
	UPROPERTY()
	FGuid Parent;
	//currently not used but maybe in future
	TArray<FGuid> Children;

	
	bool ContainsItem(const FString& Name) const;
	FAIESelectionSetItemName* GetItem(const FString& Name);
	bool RemoveItem(const FString& Name);

	void GetAllChildren(const UAIESelectionSets* SelectionSets, TArray<FGuid>& AllChildren) const;
	static FString GetMirror(const FString& InString);
};

struct FActorWithSelectionSet
{
	TSet<TWeakObjectPtr<UObject>> Actors; //actor or crs
	TSet<FGuid> SetsThatMatch;

	bool IsSelectedInViewport(bool bOnlyInViewport = false) const;
	bool IsControlRig() const;
	bool IsActive(bool bShowSelectedOnly) const;
	void ShowAll() const;
	//
	FText Name;
	FLinearColor Color;
	void SetSelected(bool bInSelected) { bIsSelected = bInSelected; }
	bool GetSelected() const {return bIsSelected;}

	//if the set contains owned actors but they came from a different control rig we mark that. This is done in SetUpFromSequencer
	void SetUpOwnedActors(const TWeakObjectPtr<AActor>& ActorOwner, TSharedPtr<ISequencer>& InSequencer, UAIESelectionSets* SelectionSets);
	TMap <FGuid,FString> OwnedActors;

	// it was previously selected but no more
	mutable bool bWasSelectedInViewport = false;
private:
	bool bIsSelected = false;
public:
	static AActor* GetControlRigActor(const UControlRig* InControlRig);

};

//set of control rigs and actors that may be pasted onto
struct FActorsWithSelectionSets
{
	TMap<TWeakObjectPtr<AActor>, FActorWithSelectionSet> ActorsWithSet;
	
	void SetUpFromSequencer(TSharedPtr<ISequencer>& InSequencer,  UAIESelectionSets* SelectionSets, const TSet<TWeakObjectPtr<UObject>>& MakeSelectedIfPresent);
};


/** Link To Set of Anim Sequences that we may be linked to.*/

UCLASS(BlueprintType, MinimalAPI)
class UAIESelectionSets : public UAssetUserData
{
	GENERATED_UCLASS_BODY()

public:

	virtual bool IsEditorOnly() const override { return true; }

	UPROPERTY(BlueprintReadWrite, Category = SelectionSet)
	TMap<FGuid, FAIESelectionSetItem> SelectionSets;
	
	UPROPERTY(BlueprintReadWrite, Category = SelectionSet)
	bool bShowSelectedOnly = true;

	FActorsWithSelectionSets  ActorsWithSelectionSets;

		
	//set of selection sets that are active
	TArray<FGuid> GetActiveSelectionSets();

	FGuid CreateSetItemFromSelection(TSharedPtr<ISequencer>& InSequencer);
	FGuid CreateMirror(TSharedPtr<ISequencer>& InSequencer, const FGuid& InGuid);
	bool LoadFromJsonFile(TSharedPtr<ISequencer>& InSequencer, const FFilePath& JsonFilePath);
	bool ExportAsJsonFile(const FFilePath& JsonFilePath)  const;
	bool LoadFromJsonString(TSharedPtr<ISequencer>& InSequencer, const FString& JsonString);
	bool ExportAsJsonString(FString& OutJsonString) const;

	void SequencerBindingsAdded(TSharedPtr<ISequencer>& InSequencer);
	bool AddSelectionToSetItem(const FGuid& InGuid, TSharedPtr<ISequencer>& InSequencer);
	bool RemoveSelectionFromSetItem(const FGuid& InGuid, TSharedPtr<ISequencer>& InSequencer);
	bool RenameSetItem(const FGuid& InGuid,const  FText& NewName);
	bool GetItemName(const FGuid& InGuid, FText& OutName) const;
	bool DeleteSetItem(const FGuid& InGuid, TSharedPtr<ISequencer>& InSequencer);
	bool GetItemColor(const FGuid& InGuid, FLinearColor& OutColor) const;
	bool SetItemColor(const FGuid& InGuid, const FLinearColor& InColor);

	bool SelectItem(const FGuid& InGuid, bool bDoMirror, bool bAdd, bool bToggle,bool bSelect = true) const;

	bool AddChildToItem(const FGuid& InParentGuid, const FGuid& InChildGuid);
	bool RemoveChildFromItem(const FGuid& InParentGuid, const FGuid& InChildGuid);

	bool ShowOrHideControls(const FGuid& InGuid, bool bShow, bool bDoMirror) const;
	bool IsolateControls(const FGuid& InGuid) const;
	bool ShowAllControls(const FGuid& InGuid) const;

	bool KeyAll(TSharedPtr<ISequencer>& InSequencer, const FGuid& InGuid) const;

	//Get updated visibility for the actor selections, using settings and properties
	bool IsVisible(const FActorWithSelectionSet& ActorWithSelectionSet) const;

	static UAIESelectionSets* GetSelectionSets(TSharedPtr<ISequencer>& InSequencer, bool bAddIfDoesNotExist = false);
	static UAIESelectionSets* GetSelectionSets(ULevelSequence* InLevelSequence, bool bAddIfDoesNotExist = false);
	static 	TSharedPtr<ISequencer> GetSequencerFromAsset();

	
public:
	DECLARE_EVENT_OneParam(UAIESelectionSets, FSelectionSetsChanged, UAIESelectionSets*);

	FSelectionSetsChanged& SelectionListChanged() { return OnSelectionSetsChanged; };


	void SelectionSetsChangedBroadcast();
	FSelectionSetsChanged OnSelectionSetsChanged;

	FLinearColor GetNextSelectionSetColor();
	FLinearColor GetNextActorColor();


	friend struct FActorsWithSelectionSets;

private:
	TArray<FGuid> SortSelectionSetsByRow(TArray<FGuid>& InSelectionSets);
private:
	//to handle selecting last selected object when none are selected
	mutable TSet<FGuid> LastActiveSelectionSetsSet;
};
