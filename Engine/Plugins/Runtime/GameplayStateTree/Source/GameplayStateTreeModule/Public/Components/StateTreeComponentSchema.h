// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateTreeSchema.h"
#include "GameFramework/Actor.h"
#include "StateTreeExecutionTypes.h"
#include "StateTreeComponentSchema.generated.h"

class UBrainComponent;
class UStateTree;

struct FStateTreeExecutionContext;

UENUM()
enum class EStateTreeComponentSchemaScheduledTickPolicy : uint8
{
	Default,
	Allowed,
	Denied,
};

/**
 * StateTree for Actors with StateTree component. 
 */
UCLASS(BlueprintType, EditInlineNew, CollapseCategories, meta = (DisplayName = "StateTree Component", CommonSchema))
class GAMEPLAYSTATETREEMODULE_API UStateTreeComponentSchema : public UStateTreeSchema
{
	GENERATED_BODY()

public:
	UStateTreeComponentSchema();

	UClass* GetContextActorClass() const { return ContextActorClass; };
	
	static bool SetContextRequirements(UBrainComponent& BrainComponent, FStateTreeExecutionContext& Context, bool bLogErrors = false);
	static bool CollectExternalData(const FStateTreeExecutionContext& Context, const UStateTree* StateTree, TArrayView<const FStateTreeExternalDataDesc> Descs, TArrayView<FStateTreeDataView> OutDataViews);

protected:
	virtual bool IsStructAllowed(const UScriptStruct* InScriptStruct) const override;
	virtual bool IsClassAllowed(const UClass* InScriptStruct) const override;
	virtual bool IsExternalItemAllowed(const UStruct& InStruct) const override;
	virtual bool IsScheduledTickAllowed() const override;

	/** Helper class to set the context data on the ExecutionContext */
	struct FContextDataSetter
	{
	public:
		FContextDataSetter(gsl::not_null<const UBrainComponent*> BrainComponent, FStateTreeExecutionContext& Context);

		gsl::not_null<const UBrainComponent*> GetComponent() const
		{
			return BrainComponent;
		}
		gsl::not_null<const UStateTree*> GetStateTree() const;
		gsl::not_null<const UStateTreeComponentSchema*> GetSchema() const;

		bool SetContextDataByName(FName Name, FStateTreeDataView DataView);

	private:
		gsl::not_null<const UBrainComponent*> BrainComponent;
		FStateTreeExecutionContext& ExecutionContext;
	};
	virtual void SetContextData(FContextDataSetter& ContextDataSetter, bool bLogErrors) const;

	virtual TConstArrayView<FStateTreeExternalDataDesc> GetContextDataDescs() const override;


	virtual void PostLoad() override;

#if WITH_EDITOR
	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
#endif // WITH_EDITOR
	
	const FStateTreeExternalDataDesc& GetContextActorDataDesc() const { return ContextDataDescs[0]; }
	FStateTreeExternalDataDesc& GetContextActorDataDesc() { return ContextDataDescs[0]; }

	/** Actor class the StateTree is expected to run on. Allows to bind to specific Actor class' properties. */
	UPROPERTY(EditAnywhere, Category="Defaults", NoClear)
	TSubclassOf<AActor> ContextActorClass;

	/**
	 * Indicates if the execution can sleep and the tick delayed.
	 * The default value set by the cvar StateTree.Component.DefaultScheduledTickAllowed
	 */
	UPROPERTY(EditAnywhere, Category="Defaults")
	EStateTreeComponentSchemaScheduledTickPolicy ScheduledTickPolicy = EStateTreeComponentSchemaScheduledTickPolicy::Default;
	
#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(5.4, "ContextActorDataDesc is being replaced with ContextDataDescs. Call GetContextActorDataDesc to access the equivalent.")
	UPROPERTY()
	FStateTreeExternalDataDesc ContextActorDataDesc_DEPRECATED;
#endif

	UPROPERTY()
	TArray<FStateTreeExternalDataDesc> ContextDataDescs;
};
