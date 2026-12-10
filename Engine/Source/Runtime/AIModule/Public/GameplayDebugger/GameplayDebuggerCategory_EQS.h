// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if WITH_GAMEPLAY_DEBUGGER_MENU
#include "GameplayDebuggerCategory.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "EnvironmentQuery/EnvQueryDebugHelpers.h"

class APlayerController;
class UPrimitiveComponent;

class FGameplayDebuggerCategory_EQS : public FGameplayDebuggerCategory
{
private:
	struct FRepeatableInputState
	{
	public:
		void OnInputPressed();
		void Update(bool bIsKeyCombinationPressed, TFunctionRef<void()> Imp);

	private:
		void OnInputReleased();
		bool ShouldRepeatNow() const;
		
	public:
		int32 InputHandlerId = INDEX_NONE;
		
	private:
		uint32 PressedFrameStamp = 0;
		bool bIsInputPressed = false;
	};
	
public:
	FGameplayDebuggerCategory_EQS();

	virtual void CollectData(APlayerController* OwnerPC, AActor* DebugActor) override;
	virtual void OnDataPackReplicated(int32 DataPackId) override;
	virtual void DrawData(APlayerController* OwnerPC, FGameplayDebuggerCanvasContext& CanvasContext) override;
	virtual FDebugRenderSceneProxy* CreateDebugSceneProxy(const UPrimitiveComponent* InComponent, FDebugDrawDelegateHelper*& OutDelegateHelper) override;

	AIMODULE_API static TSharedRef<FGameplayDebuggerCategory> MakeInstance();

protected:
#if USE_EQS_DEBUGGER
	struct FRepData
	{
		TArray<EQSDebug::FQueryData> QueryDebugData;
		
		void Serialize(FArchive& Ar);
	};
	FRepData DataPack;

	int32 DrawLookedAtItem(const EQSDebug::FQueryData& QueryData, APlayerController* OwnerPC, FGameplayDebuggerCanvasContext& CanvasContext) const;
	void DrawDetailedItemTable(const EQSDebug::FQueryData& QueryData, FGameplayDebuggerCanvasContext& CanvasContext, int32 LookedAtItemRawId) const;
	UE_DEPRECATED(5.9, "Use the DrawDetailedItemTable overload taking a RawId; the int32 param is now a stable RawId, not an item index.")
	void DrawDetailedItemTable(const EQSDebug::FQueryData& QueryData, int32 LookedAtItemIndex, FGameplayDebuggerCanvasContext& CanvasContext) const;
	void DrawDetailedItemRow(const EQSDebug::FItemData& ItemData, const TArray<uint8>& TestRelevancy, float MaxScore, FGameplayDebuggerCanvasContext& CanvasContext) const;
#endif

	void CycleShownQueries();
	void ToggleDetailView();
	void ScrollDownItemDetails();
	void ScrollUpItemDetails();
	void ShowMoreDetails();
	void ShowLessDetails();
	void UpdateShownQueryAndItems();
	void UpdateHeldInputs(APlayerController* OwnerPC);

	uint32 bDrawLabels : 1;
	uint32 bDrawFailedItems : 1;
	uint32 bShowDetails : 1;

	int32 MaxItemTableRows;
	int32 MaxQueries;
	int32 ShownQueryIndex;
	int32 ShownQueryId;
	FString ShownQueryName;
	int32 ItemTableRowStartingIndex;
	
	FRepeatableInputState CycleShownQueriesInputState;
    FRepeatableInputState ToggleDetailsInputState;
    FRepeatableInputState ScrollDetailsUpInputState;
    FRepeatableInputState ScrollDetailsDownInputState;
    FRepeatableInputState ShowMoreDetailsInputState;
    FRepeatableInputState ShowLessDetailsInputState;
};

#endif // WITH_GAMEPLAY_DEBUGGER_MENU
