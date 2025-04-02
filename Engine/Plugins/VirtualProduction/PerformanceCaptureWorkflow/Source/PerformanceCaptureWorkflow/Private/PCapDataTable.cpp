// Copyright Epic Games, Inc. All Rights Reserved.


#include "PCapDataTable.h"

#include "PCapDatabase.h"

UPCapDataTable::UPCapDataTable()
{
	RowStruct = FPCapRecordBase::StaticStruct();
	bStripFromClientBuilds = true; //Prevent any Performance Capture data from cooking into client builds as this is editor-only tooling

	OnDataTableChanged().AddUObject(this, &UPCapDataTable::OnDataTableModified);
}

UPCapDataTable::~UPCapDataTable()
{
	
}

void UPCapDataTable::OnDataTableModified() const
{
	OnDatatableModified.Broadcast();
}
