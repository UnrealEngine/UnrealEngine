// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Input/Reply.h"
#include "Widgets/SWindow.h"
#include "SPVExportSelectionDialog.generated.h"

class UPVOutputSettings;
class SScrollBox;
class UProceduralVegetationGraph;
class UPCGNode;
class SPrimaryButton;
UENUM()
enum class EPVExportType
{
	Selection	UMETA(DisplayName = "Selected output node"),
	BatchExport UMETA(DisplayName = "Batch export")
};

class SPVExportSelectionDialog : public SWindow
{
	SLATE_BEGIN_ARGS(SPVExportSelectionDialog)
	{}
	SLATE_ARGUMENT(FText, Title)
	SLATE_ARGUMENT(const UProceduralVegetationGraph*, Graph)
	SLATE_ARGUMENT(TArray<FText>, ExportItems)
	SLATE_ARGUMENT(UPCGNode*, SelectedNode)
	SLATE_END_ARGS()

public:
	void Construct(const FArguments& InArgs);

	/** Displays the dialog in a blocking fashion */
	EAppReturnType::Type ShowModal();

protected:
	FReply OnButtonClick(EAppReturnType::Type ButtonID);
	EAppReturnType::Type UserResponse = EAppReturnType::Type::Cancel;
	
private:
	TSharedPtr<SScrollBox> ScrollBox;
	TSharedPtr<SPrimaryButton> ExportButton;
	const UProceduralVegetationGraph* Graph = nullptr;
	const UPCGNode* SelectedNode = nullptr;

	TArray<TSharedPtr<FString>> ExportTypes;
	TSharedPtr<FString> CurrentExportType;

	EPVExportType GetExportType();
	
	void AddExportItems();
	void OnOutputSelectionChanged(const FString ItemName, ECheckBoxState NewState);

	void BuildExportTypeOptions();
	void OnExportTypeChanged(TSharedPtr<FString> Selection, ESelectInfo::Type SelectInfo);

	void UpdateExportButtonState();
};
