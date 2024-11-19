
// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dataflow/DataflowContent.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/ObjectPtr.h"

#include "DataflowInstance.generated.h"

namespace UE::Dataflow::Private
{
	class FVariablesDetails;
}

class UDataflow;

/**
* This structure is to be embedded in any asset that need generation from a dataflow
*/
USTRUCT()
struct FDataflowInstance
{
	GENERATED_USTRUCT_BODY();

	DATAFLOWENGINE_API FDataflowInstance(UObject* InOwner = nullptr);

public:
	DATAFLOWENGINE_API void SetDataflowAsset(UDataflow* DataflowAsset);

	DATAFLOWENGINE_API UDataflow* GetDataflowAsset() const;

	DATAFLOWENGINE_API void SetDataflowTerminal(FName TerminalNodeName);

	DATAFLOWENGINE_API FName GetDataflowTerminal() const;

	DATAFLOWENGINE_API const FInstancedPropertyBag& GetVariables() const;

	DATAFLOWENGINE_API const FInstancedPropertyBag& GetVariables();

	/** @return true if the property of specified ID is overridden. */
	DATAFLOWENGINE_API bool IsVariableOverridden(const FGuid PropertyID) const;

	/** Sets the override status of specified property by ID. */
	DATAFLOWENGINE_API void SetVariableOverridden(const FGuid PropertyID, const bool bIsOverridden);

	/** Get the variable member property name */
	DATAFLOWENGINE_API static FName GetVariablePropertyName();

	/** sync variables overriden in the asset with the one in the dataflow asset */
	DATAFLOWENGINE_API void SyncVariables();

private:
	/** Dataflow asset to use */
	UPROPERTY(EditAnywhere, Category = "Dataflow")
	TObjectPtr<UDataflow> DataflowAsset;

	/** name of the terminal node to use when generating the asset */
	UPROPERTY(EditAnywhere, Category = "Dataflow")
	FName DataflowTerminal;

	/** Variables to override */
	UPROPERTY(EditAnywhere, Category = "Dataflow", meta=(FixedLayout))
	FInstancedPropertyBag Variables;

	/** Array of overridden variable GUIDs. Non-overridden properties will inherit the values from the DataflowAsset default parameters. */
	UPROPERTY()
	TArray<FGuid> OverriddenVariables;

private:
	friend class UE::Dataflow::Private::FVariablesDetails;
	DATAFLOWENGINE_API FInstancedPropertyBag& GetMutableVariables();

	/** remove overriden variables that do not exist in the dataflow asset variables */
	void RemoveOverridenVariablesNotInDataflowAsset();

#if WITH_EDITOR
	void OnOwnerPostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent);
#endif

	// Owning Object
	TObjectPtr<UObject> Owner = nullptr;
};

UINTERFACE(MinimalAPI)
class UDataflowInstanceInterface : public UInterface
{
	GENERATED_BODY()
};

/**
* Interface to use on asset class that are generated using a data flow
*/
class IDataflowInstanceInterface
{
	GENERATED_BODY()

public:
	virtual const FDataflowInstance& GetDataflowInstance() const = 0;
};

namespace UE::Dataflow::InstanceUtils
{
	/** Weather or not a dataflow asset with a non empty terminal node name is assigned to an UObject */
	DATAFLOWENGINE_API bool HasValidDataflowAsset(UObject* Obj);

	/** Get the dataflow asset from a UObject if available */
	DATAFLOWENGINE_API UDataflow* GetDataflowAssetFromObject(UObject* Obj);

	/** Get the dataflow asset from a UObject if available (const version) */
	DATAFLOWENGINE_API const UDataflow* GetDataflowAssetFromObject(const UObject* Obj);

	/** Get the terminal node name from a UObject if available */
	DATAFLOWENGINE_API FName GetTerminalNodeNameFromObject(UObject* Obj);

	/** get the list of terminal node names for a specific data flow asset */
	DATAFLOWENGINE_API TArray<FName> GetTerminalNodeNames(const UDataflow* DataflowAsset);
}
