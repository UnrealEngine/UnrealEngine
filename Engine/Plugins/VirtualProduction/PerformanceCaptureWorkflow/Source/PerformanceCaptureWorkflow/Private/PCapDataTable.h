// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "PCapDataTable.generated.h"

/**
 * 
 */
UCLASS()
class PERFORMANCECAPTUREWORKFLOW_API UPCapDataTable : public UDataTable
{
	GENERATED_BODY()
	
public:
	UPCapDataTable();
	virtual ~UPCapDataTable() override;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnDatatableModified);
	UPROPERTY(BlueprintAssignable, Category="Performance Capture|Database")
	FOnDatatableModified OnDatatableModified;

	/** Emit a callback each time the datatable is modified*/
	void OnDataTableModified() const;
};
