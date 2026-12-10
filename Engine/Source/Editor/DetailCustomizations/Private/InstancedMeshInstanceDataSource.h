// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IVirtualArrayDataSource.h"
#include "Math/Transform.h"
#include "Misc/Optional.h"
#include "UObject/WeakObjectPtr.h"

class UInstancedSkinnedMeshComponent;
class UInstancedStaticMeshComponent;

/**
 * Rows for the instance array of an instanced mesh component.
 *
 * Instances are shown with one column per transform axis and per custom data float, so copied rows are directly usable
 * as CSV. Custom data lives in a separate flat array, which is folded into the instance rows here. Derived classes only
 * say where the data lives and may add columns of their own.
 */
class FInstancedMeshInstanceDataSource : public IVirtualArrayDataSource
{
public:
	//~ Begin IVirtualArrayDataSource Interface
	virtual uint32 GetColumnsVersion() const override;
	virtual void GetColumns(TArray<FVirtualArrayColumn>& OutColumns) const override;
	virtual FText GetCellText(int32 RowIndex, FName ColumnId) const override;
	virtual FString GetCellCopyText(int32 RowIndex, FName ColumnId) const override;
	//~ End IVirtualArrayDataSource Interface

protected:
	virtual TOptional<FTransform> GetInstanceTransform(int32 InstanceIndex) const = 0;
	virtual int32 GetNumCustomDataFloats() const = 0;
	virtual TOptional<float> GetCustomDataValue(int32 InstanceIndex, int32 CustomDataIndex) const = 0;

	/** Columns of the derived component, shown between the transform and custom data columns. */
	virtual void GetComponentColumns(TArray<FVirtualArrayColumn>& OutColumns) const
	{
	}

	/** Text of a column added by GetComponentColumns, or an unset optional for any other column. */
	virtual TOptional<FString> GetComponentCellText(int32 InstanceIndex, FName ColumnId) const
	{
		return TOptional<FString>();
	}

private:
	FString GetInstanceCellText(int32 InstanceIndex, FName ColumnId) const;
};

class FInstancedStaticMeshInstanceDataSource final : public FInstancedMeshInstanceDataSource
{
public:
	explicit FInstancedStaticMeshInstanceDataSource(UInstancedStaticMeshComponent* InComponent);

	virtual int32 GetNumRows() const override;

protected:
	virtual TOptional<FTransform> GetInstanceTransform(int32 InstanceIndex) const override;
	virtual int32 GetNumCustomDataFloats() const override;
	virtual TOptional<float> GetCustomDataValue(int32 InstanceIndex, int32 CustomDataIndex) const override;

private:
	TWeakObjectPtr<UInstancedStaticMeshComponent> Component;
};

class FInstancedSkinnedMeshInstanceDataSource final : public FInstancedMeshInstanceDataSource
{
public:
	explicit FInstancedSkinnedMeshInstanceDataSource(UInstancedSkinnedMeshComponent* InComponent);

	virtual int32 GetNumRows() const override;

protected:
	virtual TOptional<FTransform> GetInstanceTransform(int32 InstanceIndex) const override;
	virtual int32 GetNumCustomDataFloats() const override;
	virtual TOptional<float> GetCustomDataValue(int32 InstanceIndex, int32 CustomDataIndex) const override;
	virtual void GetComponentColumns(TArray<FVirtualArrayColumn>& OutColumns) const override;
	virtual TOptional<FString> GetComponentCellText(int32 InstanceIndex, FName ColumnId) const override;

private:
	TWeakObjectPtr<UInstancedSkinnedMeshComponent> Component;
};
