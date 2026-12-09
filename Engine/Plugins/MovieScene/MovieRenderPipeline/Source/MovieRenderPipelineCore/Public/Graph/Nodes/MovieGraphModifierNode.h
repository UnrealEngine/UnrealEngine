// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphNode.h"
#include "Graph/MovieGraphRenderLayerSubsystem.h"

#include "MovieGraphModifierNode.generated.h"

#define UE_API MOVIERENDERPIPELINECORE_API

/** A container which allows an array of modifiers to be merged correctly. */
UCLASS()
class UMovieGraphMergeableModifierContainer final : public UObject, public IMovieGraphTraversableObject
{
	GENERATED_BODY()

public:
	// IMovieGraphTraversableObject interface
	virtual void Merge(const IMovieGraphTraversableObject* InSourceObject) override;
	virtual TArray<TPair<FString, FString>> GetMergedProperties() const override;
	// ~IMovieGraphTraversableObject interface

private:
	friend class UMovieGraphModifierNode;

	/**
	 * Gets the modifier of the given class. If this container does not have one yet, a new one (with none of its properties marked as
	 * overridden) is added and returned. Used when merging into a flattened Modifier node, which only starts out with the default modifiers.
	 */
	UMovieGraphCollectionModifier* FindOrAddModifierForMerge(UClass* InModifierClass);

	/** Gets the modifier of the given class, or nullptr if this container does not have one. */
	UMovieGraphCollectionModifier* FindModifier(const UClass* InModifierClass) const;

	void MergeProperties(const TObjectPtr<UMovieGraphCollectionModifier>& InDestModifier, const TObjectPtr<UMovieGraphCollectionModifier>& InSourceModifier);

public:
	UPROPERTY()
	TArray<TObjectPtr<UMovieGraphCollectionModifier>> Modifiers;
};

UINTERFACE(MinimalAPI, NotBlueprintable)
class UMovieGraphModifierNodeInterface : public UInterface
{
	GENERATED_BODY()
};

/**
 * Provides the interface that nodes must implement if they want to provide modifier behavior.
 *
 * If a modifier node does not support collections, it must specify this explicitly via SupportsCollections(). If it does not support collections,
 * all collection-related methods can remain unimplemented.
 *
 * Note that some of these methods may not be called by MRG yet, but they may be called in the future (eg, in future UIs). To ensure modifier
 * functionality in the future, implement all methods that make sense for the modifier.
 */
class IMovieGraphModifierNodeInterface : public IInterface
{
	GENERATED_BODY()

public:
	/** Gets all modifiers that will be applied with this modifier node. */
	UFUNCTION(BlueprintCallable, Category = "Modifiers")
	virtual TArray<UMovieGraphModifierBase*> GetAllModifiers() const
	{
		return {};
	}

	/** Gets whether this modifier node supports/uses collections. */
	UFUNCTION(BlueprintCallable, Category = "Modifiers")
	virtual bool SupportsCollections() const
	{
		return true;
	}

	/** Gets the enable state (within this modifier) of the collection with the given name. */
	UFUNCTION(BlueprintCallable, Category = "Modifiers")
	virtual bool IsCollectionEnabled(const FName& InCollectionName) const
	{
		return true;
	}

	/**
	 * Sets the enable state (within this modifier) of the collection with the given name. Disabled collections will not be modified by this modifier
	 * node. Collections that are added to the modifier are enabled by default.
	 */
	UFUNCTION(BlueprintCallable, Category = "Modifiers")
	virtual void SetCollectionEnabled(const FName& InCollectionName, const bool bIsCollectionEnabled)
	{
		
	}

	/** Gets all collections that will be affected by the modifiers used by this node. */
	UFUNCTION(BlueprintCallable, Category = "Modifiers")
	virtual TArray<FName> GetAllCollections() const
	{
		return {};
	}

	/** Adds a collection identified by the given name which will be affected by the modifiers on this node. */
	UFUNCTION(BlueprintCallable, Category = "Modifiers")
	virtual void AddCollection(const FName& InCollectionName)
	{
		
	}

	/** Removes a collection identified by the given name. Returns true if the collection was found and removed successfully, else false. */
	UFUNCTION(BlueprintCallable, Category = "Modifiers")
	virtual bool RemoveCollection(const FName& InCollectionName)
	{
		return false;
	}
};

/** 
 * A modifier node which allows render properties and materials to be changed.
 */
UCLASS(MinimalAPI)
class UMovieGraphModifierNode : public UMovieGraphSettingNode, public IMovieGraphModifierNodeInterface
{
	GENERATED_BODY()

public:
	UE_API UMovieGraphModifierNode();

#if WITH_EDITOR
	//~ Begin UMovieGraphNode interface
	UE_API virtual FText GetNodeTitle(const bool bGetDescriptive = false) const override;
	UE_API virtual FText GetMenuCategory() const override;
	UE_API virtual FLinearColor GetNodeTitleColor() const override;
	UE_API virtual FSlateIcon GetIconAndTint(FLinearColor& OutColor) const override;
	//~ End UMovieGraphNode interface

	//~ Begin UObject interface
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~ End UObject interface
#endif

	//~ Begin UMovieGraphNode interface
	UE_API virtual TArray<FMovieGraphPropertyInfo> GetOverrideablePropertyInfo() const override;
	UE_API virtual bool GetCustomPromotionDefaultValue(const FMovieGraphPropertyInfo& InPropertyInfo, FString& OutSerializedValue) const override;
	//~ End UMovieGraphNode interface

	//~ Begin UMovieGraphSettingNode interface
	UE_API virtual FString GetNodeInstanceName() const override;
	UE_API virtual void UpdateTelemetry(FMoviePipelineShotRenderTelemetry* InTelemetry) const override;
	UE_API virtual void ApplyExposedSubObjectPropertiesForFlattening(UMovieGraphSettingNode* InFlattenedNode, const FMovieGraphEvaluationContext& InEvaluationContext) const override;
	//~ End UMovieGraphSettingNode interface

	//~ Begin IMovieGraphModifierNodeInterface
	UE_API virtual TArray<UMovieGraphModifierBase*> GetAllModifiers() const override;
	UE_API virtual void AddCollection(const FName& InCollectionName) override;
	UE_API virtual bool RemoveCollection(const FName& InCollectionName) override;
	UE_API virtual TArray<FName> GetAllCollections() const override;
	UE_API virtual bool SupportsCollections() const override;
	UE_API virtual void SetCollectionEnabled(const FName& InCollectionName, const bool bIsCollectionEnabled) override;
	UE_API virtual bool IsCollectionEnabled(const FName& InCollectionName) const override;
	//~ End IMovieGraphModifierNodeInterface

	/** Gets the modifier of the specified type, or nullptr if one does not exist on this node. */
	UFUNCTION(BlueprintCallable, Category = "Modifiers")
	UE_API UMovieGraphCollectionModifier* GetModifier(TSubclassOf<UMovieGraphCollectionModifier> ModifierType) const;

	/** Gets all modifiers currently added to the node. */
	UE_DEPRECATED(5.7, "Use GetAllModifiers() instead.")
	UFUNCTION(BlueprintCallable, Category = "Modifiers")
	UE_API const TArray<UMovieGraphCollectionModifier*>& GetModifiers() const;

	/**
	 * Adds a new modifier of the specified type. Returns a pointer to the new modifier, or nullptr if a modifier of the specified type already
	 * exists on this node (only one modifier of each type can be added to the node).
	 *
	 * Every new modifier node already has a Render Property modifier and a Material modifier, so adding either of those types returns
	 * nullptr; use GetModifier() to retrieve them.
	 *
	 * Like node properties, only the modifier's properties that have a bOverride_ counterpart are merged when the graph is evaluated; its
	 * other properties have the modifier class's default values in the evaluated graph.
	 */
	UFUNCTION(BlueprintCallable, Category = "Modifiers")
	UE_API UMovieGraphCollectionModifier* AddModifier(TSubclassOf<UMovieGraphCollectionModifier> ModifierType);

	/**
	 * Removes the modifier of the specified type. Returns true on success, or false if a modifier of the specified type does not exist on the node.
	 * Any of the modifier's properties that were promoted to pins are unpromoted (and their pins are disconnected).
	 */
	UFUNCTION(BlueprintCallable, Category = "Modifiers")
	UE_API bool RemoveModifier(TSubclassOf<UMovieGraphCollectionModifier> ModifierType);

	/**
	 * Gets the name used to promote/expose the given modifier property as a pin on a Modifier node (eg, with PromotePropertyToPin()). The name
	 * has the form "{ModifierClassName}_{PropertyName}" (eg, "MovieGraphRenderPropertyModifier_bIsHidden"). InPropertyName is the C++ property
	 * name (eg, "bIsHidden"). Promotable modifier properties are the ones that are editable and have a bOverride_ counterpart.
	 *
	 * Underscores in class and property names can make two modifier properties share a name (eg, class Foo with property Bar_Baz, and class
	 * Foo_Bar with property Baz). Only the first of those modifiers on a node can have the property promoted; a warning is logged for the other.
	 *
	 * Python scripting: if the property exists on the modifier class and is promotable, returns the pin name; otherwise, returns None.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Modifiers")
	static UE_API FName GetModifierPropertyPinName(TSubclassOf<UMovieGraphCollectionModifier> InModifierClass, const FName& InPropertyName);

	/**
	 * Gets the pin name for InProperty of InModifier (a modifier on this node), or NAME_None if the property can't be promoted on this node:
	 * if it is not a promotable modifier property, or if another modifier property on this node already uses the same pin name (see
	 * GetModifierPropertyPinName()).
	 */
	UE_API FName GetModifierPropertyPinNameOnNode(const UMovieGraphModifierBase* InModifier, const FProperty* InProperty) const;

	/** Gets all collections that will be affected by the modifiers on this node. */
	UE_DEPRECATED(5.7, "Use GetAllCollections() instead.")
	UFUNCTION(BlueprintCallable, Category = "Modifiers")
	UE_API const TArray<FName>& GetCollections() const;

public:
	UPROPERTY()
	uint8 bOverride_ModifierName : 1 = 1;	// Always merge the modifier name, no need for the user to do this explicitly

	/**
	 * The name of this modifier. Modifier nodes with the same name in a branch are merged together. If this property is promoted to a pin,
	 * the value supplied to the pin does not change which Modifier nodes are merged together.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Modifier")
	FString ModifierName;

private:
	/**
	 * Gets the pin name for InProperty on InModifierClass (see GetModifierPropertyPinName()), or NAME_None if the property is not a promotable
	 * modifier property. Unlike GetModifierPropertyPinName(), no error is reported.
	 */
	static FName GetModifierPropertyPinNameIfPromotable(UClass* InModifierClass, const FProperty* InProperty);

	/**
	 * Finds the modifier on this node, and the modifier's property, that InPinName refers to (see GetModifierPropertyPinName()). Returns
	 * false if InPinName does not refer to a promotable property of a modifier on this node.
	 */
	bool ParseModifierPropertyPinName(const FName& InPinName, UMovieGraphCollectionModifier*& OutModifier, const FProperty*& OutProperty) const;

	/**
	 * Calls InFunction with each promotable property of each modifier on this node, along with its pin name (see GetModifierPropertyPinName()),
	 * until InFunction returns false. If two properties have the same pin name, only the first one is visited (and a warning is logged).
	 */
	void ForEachPromotableModifierProperty(TFunctionRef<bool(UMovieGraphCollectionModifier* InModifier, const FProperty* InProperty, const FName InPinName)> InFunction) const;

	// These private override properties exist so that the associated non-override properties are merged properly
	// by UMovieGraphMergeableModifierContainer
	UPROPERTY()
	uint8 bOverride_Collections : 1 = 1;

	UPROPERTY()
	uint8 bOverride_ModifiersContainer : 1 = 1;

	UPROPERTY()
	uint8 bOverride_DisabledCollections : 1 = 1;
	
	/** The names of collections being modified. */
	UPROPERTY()
	TArray<FName> Collections;
	
	/** The modifiers this node should run. */
	UPROPERTY(meta=(DisplayName="Modifiers"))
	TObjectPtr<UMovieGraphMergeableModifierContainer> ModifiersContainer;

	/** The collections on this node that have been disabled. */
	UPROPERTY()
	TSet<FName> DisabledCollections;
};

#undef UE_API
