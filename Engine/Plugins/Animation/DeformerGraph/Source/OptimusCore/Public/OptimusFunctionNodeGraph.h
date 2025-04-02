// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "OptimusNode.h"
#include "OptimusNodeSubGraph.h"
#include "OptimusDeformer.h"

#include "OptimusFunctionNodeGraph.generated.h"


struct FOptimusFunctionNodeGraphHeaderWithGuid;

USTRUCT()
struct FOptimusFunctionGraphIdentifier
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UOptimusDeformer> Asset;

	UPROPERTY()
	FGuid Guid;

	UOptimusFunctionNodeGraph* Resolve();
	
	bool operator==(const FOptimusFunctionGraphIdentifier& InOtherFunctionGraph) const = default;
};


/**
 * 
 */
UCLASS()
class OPTIMUSCORE_API UOptimusFunctionNodeGraph :
	public UOptimusNodeSubGraph
{
	GENERATED_BODY()

public:
	static FName AccessSpecifierPublicName;
	static FName AccessSpecifierPrivateName;

	UOptimusFunctionNodeGraph();
	void PostLoad() override;
	
	/** The name to give the node based off of this graph */
	FString GetNodeName() const; 

	void Init();
	FOptimusFunctionGraphIdentifier GetGraphIdentifier() const;

	/** The category of the node based of of this graph for listing purposes */ 
	UPROPERTY(EditAnywhere, Category=Settings)
	FName Category = UOptimusNode::CategoryName::Deformers;

	UPROPERTY(EditAnywhere, Category=Settings, meta=(GetOptions="GetAccessSpecifierOptions"))
	FName AccessSpecifier = AccessSpecifierPrivateName;

	UFUNCTION()
	TArray<FName> GetAccessSpecifierOptions() const;

	FOptimusFunctionNodeGraphHeaderWithGuid GetHeaderWithGuid() const;
	FGuid GetGuid() const;

	// Used for PostLoad fixup to ensure function references hold on to the same Guid that the graph
	// would get when it calls PostLoad()
	static FGuid GetGuidForGraphWithoutGuid(TSoftObjectPtr<UOptimusFunctionNodeGraph> InGraph);
protected:
	
#if WITH_EDITOR
	// UObject override
	bool CanEditChange(const FProperty* InProperty) const override;
#endif

	UPROPERTY(VisibleAnywhere, Category=Debug, AdvancedDisplay)
	FGuid Guid;
};
